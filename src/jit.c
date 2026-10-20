#include "jit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <llvm-c/Core.h>
#include <llvm-c/ExecutionEngine.h>
#include <llvm-c/LLJIT.h>
#include <llvm-c/Orc.h>
#include <llvm-c/Target.h>
#include <llvm-c/TargetMachine.h>
#include <llvm-c/Transforms/PassBuilder.h>

#include "common.h"

struct JitState {
  LLVMOrcLLJITRef lljit;
  LLVMTargetMachineRef targetMachine;
  unsigned nextId;
};

static void reportError(LLVMErrorRef error) {
  if (error == NULL) {
    return;
  }
  char* message = LLVMGetErrorMessage(error);
  fprintf(stderr, "JIT error: %s\n", message);
  LLVMDisposeErrorMessage(message);
}

static bool recognizeLoop(Chunk* chunk, size_t header, size_t backEdge,
    unsigned* iSlot, unsigned* sumSlot, double* limit,
    double* increment, size_t* exit) {
#if NAN_BOXING != 1
  (void)chunk;
  (void)header;
  (void)backEdge;
  (void)iSlot;
  (void)sumSlot;
  (void)limit;
  (void)increment;
  (void)exit;
  return false;
#else
  if (header + 8 > backEdge || chunk->code[header] != OP_GET_LOCAL ||
      chunk->code[header + 2] != OP_LESS_C ||
      chunk->code[header + 5] != OP_PJMP_IF_FALSE) {
    return false;
  }

  *iSlot = chunk->code[header + 1];
  int limitConstant =
      (chunk->code[header + 3] << 8) | chunk->code[header + 4];
  Value limitValue = chunk->constants.values[limitConstant];
  if (!IS_NUMBER(limitValue)) {
    return false;
  }
  *limit = AS_NUMBER(limitValue);
  *exit = header + 8 +
      ((chunk->code[header + 6] << 8) | chunk->code[header + 7]);

  size_t p = header + 8;
  if (p + 9 > backEdge || chunk->code[p] != OP_GET_LOCAL ||
      chunk->code[p + 2] != OP_GET_LOCAL ||
      chunk->code[p + 4] != OP_ADD ||
      chunk->code[p + 5] != OP_SET_LOCAL ||
      chunk->code[p + 7] != OP_POP) {
    return false;
  }
  *sumSlot = chunk->code[p + 1];
  if (chunk->code[p + 3] != *iSlot || chunk->code[p + 6] != *sumSlot) {
    return false;
  }
  p += 8;

  if (p + 8 != backEdge || chunk->code[p] != OP_GET_LOCAL ||
      chunk->code[p + 2] != OP_ADD_C ||
      chunk->code[p + 5] != OP_SET_LOCAL ||
      chunk->code[p + 7] != OP_POP || chunk->code[p + 1] != *iSlot ||
      chunk->code[p + 6] != *iSlot) {
    return false;
  }
  int incrementConstant =
      (chunk->code[p + 3] << 8) | chunk->code[p + 4];
  Value incrementValue = chunk->constants.values[incrementConstant];
  if (!IS_NUMBER(incrementValue)) {
    return false;
  }
  *increment = AS_NUMBER(incrementValue);
  return true;
#endif
}

JitState* jitCreate(void) {
  if (LLVMInitializeNativeTarget() != 0 ||
      LLVMInitializeNativeAsmPrinter() != 0) {
    return NULL;
  }

  JitState* jit = calloc(1, sizeof(*jit));
  if (jit == NULL) {
    return NULL;
  }
  char* triple = LLVMGetDefaultTargetTriple();
  char* cpu = LLVMGetHostCPUName();
  char* features = LLVMGetHostCPUFeatures();
  LLVMTargetRef target;
  char* targetError = NULL;
  if (LLVMGetTargetFromTriple(triple, &target, &targetError) != 0) {
    fprintf(stderr, "JIT target error: %s\n", targetError);
    LLVMDisposeMessage(targetError);
    LLVMDisposeMessage(triple);
    LLVMDisposeMessage(cpu);
    LLVMDisposeMessage(features);
    free(jit);
    return NULL;
  }
  jit->targetMachine = LLVMCreateTargetMachine(target, triple, cpu,
      features, LLVMCodeGenLevelAggressive, LLVMRelocDefault,
      LLVMCodeModelDefault);
  LLVMDisposeMessage(triple);
  LLVMDisposeMessage(cpu);
  LLVMDisposeMessage(features);
  if (jit->targetMachine == NULL) {
    free(jit);
    return NULL;
  }

  LLVMOrcJITTargetMachineBuilderRef targetBuilder;
  LLVMErrorRef error =
      LLVMOrcJITTargetMachineBuilderDetectHost(&targetBuilder);
  if (error != NULL) {
    reportError(error);
    LLVMDisposeTargetMachine(jit->targetMachine);
    free(jit);
    return NULL;
  }
  LLVMOrcLLJITBuilderRef builder = LLVMOrcCreateLLJITBuilder();
  LLVMOrcLLJITBuilderSetJITTargetMachineBuilder(builder, targetBuilder);
  error = LLVMOrcCreateLLJIT(&jit->lljit, builder);
  if (error != NULL) {
    reportError(error);
    LLVMDisposeTargetMachine(jit->targetMachine);
    free(jit);
    return NULL;
  }
  return jit;
}

void jitFree(JitState* jit) {
  if (jit == NULL) {
    return;
  }
  reportError(LLVMOrcDisposeLLJIT(jit->lljit));
  LLVMDisposeTargetMachine(jit->targetMachine);
  free(jit);
}

JitLoop* jitCompileLoop(JitState* jit, Chunk* chunk, size_t header,
    size_t backEdge) {
  unsigned iSlot, sumSlot;
  double limit, increment;
  size_t exit;
  if (jit == NULL ||
      !recognizeLoop(chunk, header, backEdge, &iSlot, &sumSlot, &limit,
          &increment, &exit)) {
    return NULL;
  }

  char name[32];
  snprintf(name, sizeof(name), "clox_loop_%u", jit->nextId++);
  LLVMContextRef context = LLVMContextCreate();
  LLVMOrcThreadSafeContextRef threadSafeContext =
      LLVMOrcCreateNewThreadSafeContextFromLLVMContext(context);
  LLVMModuleRef module =
      LLVMModuleCreateWithNameInContext(name, context);
  char* triple = LLVMGetDefaultTargetTriple();
  LLVMSetTarget(module, triple);
  LLVMDisposeMessage(triple);
  LLVMSetModuleDataLayout(module,
      LLVMCreateTargetDataLayout(jit->targetMachine));
  LLVMTypeRef i64 = LLVMInt64TypeInContext(context);
  LLVMTypeRef slotsType = LLVMPointerType(i64, 0);
  LLVMTypeRef functionType =
      LLVMFunctionType(i64, &slotsType, 1, false);
  LLVMValueRef function = LLVMAddFunction(module, name, functionType);
  LLVMBuilderRef builder = LLVMCreateBuilderInContext(context);
  LLVMBasicBlockRef entryBlock =
      LLVMAppendBasicBlockInContext(context, function, "entry");
  LLVMBasicBlockRef fallbackBlock =
      LLVMAppendBasicBlockInContext(context, function, "fallback");
  LLVMBasicBlockRef loopBlock =
      LLVMAppendBasicBlockInContext(context, function, "loop");
  LLVMBasicBlockRef bodyBlock =
      LLVMAppendBasicBlockInContext(context, function, "body");
  LLVMBasicBlockRef exitBlock =
      LLVMAppendBasicBlockInContext(context, function, "exit");
  LLVMPositionBuilderAtEnd(builder, entryBlock);
  LLVMValueRef slots = LLVMGetParam(function, 0);
  LLVMValueRef iBitsAddress = LLVMBuildGEP2(builder, slotsType, slots,
      &(LLVMValueRef){ LLVMConstInt(i64, iSlot, false) }, 1, "i_slot");
  LLVMValueRef sumBitsAddress = LLVMBuildGEP2(builder, slotsType, slots,
      &(LLVMValueRef){ LLVMConstInt(i64, sumSlot, false) }, 1,
      "sum_slot");
  LLVMValueRef initialIBits =
      LLVMBuildLoad2(builder, i64, iBitsAddress, "initial_i_bits");
  LLVMValueRef initialSumBits =
      LLVMBuildLoad2(builder, i64, sumBitsAddress, "sum_bits");
  LLVMValueRef qnan =
      LLVMConstInt(i64, UINT64_C(0x7ffc000000000000), false);
  LLVMValueRef iIsNumber = LLVMBuildICmp(builder, LLVMIntNE,
      LLVMBuildAnd(builder, initialIBits, qnan, "i_tag"), qnan,
      "i_number");
  LLVMValueRef sumIsNumber = LLVMBuildICmp(builder, LLVMIntNE,
      LLVMBuildAnd(builder, initialSumBits, qnan, "sum_tag"), qnan,
      "sum_number");
  LLVMBuildCondBr(builder,
      LLVMBuildAnd(builder, iIsNumber, sumIsNumber, "valid"), loopBlock,
      fallbackBlock);

  LLVMPositionBuilderAtEnd(builder, loopBlock);
  LLVMValueRef initialI = LLVMBuildBitCast(builder, initialIBits,
      LLVMDoubleTypeInContext(context), "initial_i");
  LLVMValueRef initialSum = LLVMBuildBitCast(builder, initialSumBits,
      LLVMDoubleTypeInContext(context), "initial_sum");
  LLVMValueRef i =
      LLVMBuildPhi(builder, LLVMDoubleTypeInContext(context), "i");
  LLVMValueRef sum =
      LLVMBuildPhi(builder, LLVMDoubleTypeInContext(context), "sum");
  LLVMAddIncoming(i, &initialI, &entryBlock, 1);
  LLVMAddIncoming(sum, &initialSum, &entryBlock, 1);
  LLVMValueRef condition = LLVMBuildFCmp(builder, LLVMRealULT, i,
      LLVMConstReal(LLVMDoubleTypeInContext(context), limit),
      "condition");
  LLVMBuildCondBr(builder, condition, bodyBlock, exitBlock);

  LLVMPositionBuilderAtEnd(builder, bodyBlock);
  LLVMValueRef nextSum = LLVMBuildFAdd(builder, sum, i, "sum");
  LLVMValueRef nextI = LLVMBuildFAdd(builder, i,
      LLVMConstReal(LLVMDoubleTypeInContext(context), increment),
      "next_i");
  LLVMBuildBr(builder, loopBlock);
  LLVMAddIncoming(i, &nextI, &bodyBlock, 1);
  LLVMAddIncoming(sum, &nextSum, &bodyBlock, 1);

  LLVMPositionBuilderAtEnd(builder, exitBlock);
  LLVMValueRef finalIBits =
      LLVMBuildBitCast(builder, i, i64, "final_i_bits");
  LLVMValueRef finalSumBits =
      LLVMBuildBitCast(builder, sum, i64, "final_sum_bits");
  LLVMValueRef iAddress = LLVMBuildGEP2(builder, slotsType, slots,
      &(LLVMValueRef){ LLVMConstInt(i64, iSlot, false) }, 1, "i_slot");
  LLVMValueRef sumAddress = LLVMBuildGEP2(builder, slotsType, slots,
      &(LLVMValueRef){ LLVMConstInt(i64, sumSlot, false) }, 1,
      "sum_slot");
  LLVMBuildStore(builder, finalIBits, iAddress);
  LLVMBuildStore(builder, finalSumBits, sumAddress);
  LLVMBuildRet(builder, LLVMConstInt(i64, 1, false));
  LLVMPositionBuilderAtEnd(builder, fallbackBlock);
  LLVMBuildRet(builder, LLVMConstInt(i64, 0, false));
  LLVMDisposeBuilder(builder);

  LLVMPassBuilderOptionsRef passOptions =
      LLVMCreatePassBuilderOptions();
  LLVMErrorRef passError = LLVMRunPasses(module, "default<O3>",
      jit->targetMachine, passOptions);
  LLVMDisposePassBuilderOptions(passOptions);
  if (passError != NULL) {
    reportError(passError);
    return NULL;
  }

  LLVMOrcThreadSafeModuleRef threadSafeModule =
      LLVMOrcCreateNewThreadSafeModule(module, threadSafeContext);
  LLVMOrcJITDylibRef dylib = LLVMOrcLLJITGetMainJITDylib(jit->lljit);
  LLVMErrorRef error =
      LLVMOrcLLJITAddLLVMIRModule(jit->lljit, dylib, threadSafeModule);
  if (error != NULL) {
    reportError(error);
    return NULL;
  }
  LLVMOrcExecutorAddress address;
  error = LLVMOrcLLJITLookup(jit->lljit, &address, name);
  if (error != NULL) {
    reportError(error);
    return NULL;
  }

  JitLoop* loop = calloc(1, sizeof(*loop));
  if (loop == NULL) {
    return NULL;
  }
  loop->entry = (uint64_t (*)(uint64_t*))((uintptr_t)address);
  loop->exit = exit;
  return loop;
}
