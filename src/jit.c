#include "jit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <llvm-c/Core.h>
#include <llvm-c/Analysis.h>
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
  char* hostFeatures;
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

static JitState* jitCreateWithFeatures(const char* requestedFeatures) {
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
  char* hostFeatures = LLVMGetHostCPUFeatures();
  const char* features = requestedFeatures == NULL ?
      hostFeatures : requestedFeatures;
  LLVMTargetRef target;
  char* targetError = NULL;
  if (LLVMGetTargetFromTriple(triple, &target, &targetError) != 0) {
    fprintf(stderr, "JIT target error: %s\n", targetError);
    LLVMDisposeMessage(targetError);
    LLVMDisposeMessage(triple);
    LLVMDisposeMessage(cpu);
    LLVMDisposeMessage(hostFeatures);
    free(jit);
    return NULL;
  }
  jit->targetMachine = LLVMCreateTargetMachine(target, triple, cpu,
      features, LLVMCodeGenLevelAggressive, LLVMRelocDefault,
      LLVMCodeModelDefault);
  LLVMTargetMachineRef orcTargetMachine = LLVMCreateTargetMachine(target,
      triple, cpu, features, LLVMCodeGenLevelAggressive, LLVMRelocDefault,
      LLVMCodeModelDefault);
  LLVMDisposeMessage(triple);
  LLVMDisposeMessage(cpu);
  jit->hostFeatures = features == NULL ? strdup("") : strdup(features);
  LLVMDisposeMessage(hostFeatures);
  if (jit->targetMachine == NULL) {
    free(jit->hostFeatures);
    free(jit);
    return NULL;
  }
  if (orcTargetMachine == NULL) {
    LLVMDisposeTargetMachine(jit->targetMachine);
    free(jit->hostFeatures);
    free(jit);
    return NULL;
  }

  LLVMOrcJITTargetMachineBuilderRef targetBuilder =
      LLVMOrcJITTargetMachineBuilderCreateFromTargetMachine(
          orcTargetMachine);
  if (targetBuilder == NULL) {
    LLVMDisposeTargetMachine(jit->targetMachine);
    free(jit->hostFeatures);
    free(jit);
    return NULL;
  }
  LLVMOrcLLJITBuilderRef builder = LLVMOrcCreateLLJITBuilder();
  LLVMErrorRef error;
  LLVMOrcLLJITBuilderSetJITTargetMachineBuilder(builder, targetBuilder);
  error = LLVMOrcCreateLLJIT(&jit->lljit, builder);
  if (error != NULL) {
    reportError(error);
    LLVMDisposeTargetMachine(jit->targetMachine);
    free(jit->hostFeatures);
    free(jit);
    return NULL;
  }
  return jit;
}

JitState* jitCreate(void) {
  return jitCreateWithFeatures(NULL);
}

JitState* jitCreateNoAvx(void) {
  return jitCreateWithFeatures(
      "-avx,-avx2,-avx512f,-avx512dq,-avx512cd,-avx512bw,-avx512vl,-fma");
}

void jitFree(JitState* jit) {
  if (jit == NULL) {
    return;
  }
  reportError(LLVMOrcDisposeLLJIT(jit->lljit));
  LLVMDisposeTargetMachine(jit->targetMachine);
  free(jit->hostFeatures);
  free(jit);
}

bool jitHasHostFeature(const JitState* jit, const char* feature) {
  if (jit == NULL || jit->hostFeatures == NULL || feature == NULL) {
    return false;
  }
  size_t length = strlen(feature);
  const char* cursor = jit->hostFeatures;
  while ((cursor = strstr(cursor, feature)) != NULL) {
    bool startsFeature = cursor == jit->hostFeatures ||
        cursor[-1] == ',' || cursor[-1] == '+';
    bool endsFeature = cursor[length] == '\0' ||
        cursor[length] == ',' || cursor[length] == '-';
    if (startsFeature && endsFeature) {
      return cursor > jit->hostFeatures && cursor[-1] == '+';
    }
    cursor += length;
  }
  return false;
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
  LLVMTargetDataRef targetData =
      LLVMCreateTargetDataLayout(jit->targetMachine);
  LLVMSetModuleDataLayout(module, targetData);
  LLVMDisposeTargetData(targetData);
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

JitVectorKernel* jitCompileVectorAdd(JitState* jit) {
  unsigned vectorWidth = jitHasHostFeature(jit, "avx512f") ? 8 : 4;
  return jitCompileVectorAddWidth(jit, vectorWidth);
}

static JitVectorKernel* jitCompileVectorKernelWidth(JitState* jit,
    unsigned vectorWidth, bool fusedMultiplyAdd) {
  if (jit == NULL) {
    return NULL;
  }
  if (vectorWidth == 0 || vectorWidth > 8) {
    return NULL;
  }

  char name[32];
  snprintf(name, sizeof(name), "clox_vector_%s_%u",
      fusedMultiplyAdd ? "fma" : "add", jit->nextId++);
  LLVMContextRef context = LLVMContextCreate();
  LLVMOrcThreadSafeContextRef threadSafeContext =
      LLVMOrcCreateNewThreadSafeContextFromLLVMContext(context);
  LLVMModuleRef module =
      LLVMModuleCreateWithNameInContext(name, context);
  char* triple = LLVMGetDefaultTargetTriple();
  LLVMSetTarget(module, triple);
  LLVMDisposeMessage(triple);
  LLVMTargetDataRef targetData =
      LLVMCreateTargetDataLayout(jit->targetMachine);
  LLVMSetModuleDataLayout(module, targetData);
  LLVMDisposeTargetData(targetData);

  LLVMTypeRef i64 = LLVMInt64TypeInContext(context);
  LLVMTypeRef doubleType = LLVMDoubleTypeInContext(context);
  LLVMTypeRef doublePointer = LLVMPointerType(doubleType, 0);
  LLVMTypeRef vectorType = LLVMVectorType(doubleType, vectorWidth);
  LLVMTypeRef vectorPointer = LLVMPointerType(vectorType, 0);
  LLVMTypeRef parameters[] = { doublePointer, doublePointer,
    doublePointer, i64 };
  LLVMTypeRef functionType = LLVMFunctionType(
      LLVMVoidTypeInContext(context), parameters, 4, false);
  LLVMValueRef function = LLVMAddFunction(module, name, functionType);
  LLVMBuilderRef builder = LLVMCreateBuilderInContext(context);

  LLVMBasicBlockRef entry =
      LLVMAppendBasicBlockInContext(context, function, "entry");
  LLVMBasicBlockRef vectorCheck =
      LLVMAppendBasicBlockInContext(context, function, "vector_check");
  LLVMBasicBlockRef vectorLoop =
      LLVMAppendBasicBlockInContext(context, function, "vector_loop");
  LLVMBasicBlockRef scalarCheck =
      LLVMAppendBasicBlockInContext(context, function, "scalar_check");
  LLVMBasicBlockRef scalarLoop =
      LLVMAppendBasicBlockInContext(context, function, "scalar_loop");
  LLVMBasicBlockRef scalarBody =
      LLVMAppendBasicBlockInContext(context, function, "scalar_body");
  LLVMBasicBlockRef done =
      LLVMAppendBasicBlockInContext(context, function, "done");

  LLVMValueRef destination = LLVMGetParam(function, 0);
  LLVMValueRef left = LLVMGetParam(function, 1);
  LLVMValueRef right = LLVMGetParam(function, 2);
  LLVMValueRef count = LLVMGetParam(function, 3);
  LLVMValueRef zero = LLVMConstInt(i64, 0, false);
  LLVMValueRef width = LLVMConstInt(i64, vectorWidth, false);

  LLVMPositionBuilderAtEnd(builder, entry);
  LLVMBuildBr(builder, vectorCheck);

  LLVMPositionBuilderAtEnd(builder, vectorCheck);
  LLVMValueRef vectorIndex = LLVMBuildPhi(builder, i64, "vector_index");
  LLVMAddIncoming(vectorIndex, &zero, &entry, 1);
  LLVMValueRef enough = LLVMBuildICmp(builder, LLVMIntULE,
      LLVMBuildAdd(builder, vectorIndex, width, "vector_end"), count,
      "has_vector_batch");
  LLVMBuildCondBr(builder, enough, vectorLoop, scalarCheck);

  LLVMPositionBuilderAtEnd(builder, vectorLoop);
  LLVMValueRef vectorDestination = LLVMBuildBitCast(builder,
      destination, vectorPointer, "vector_dst");
  LLVMValueRef vectorLeft =
      LLVMBuildBitCast(builder, left, vectorPointer, "vector_left");
  LLVMValueRef vectorRight =
      LLVMBuildBitCast(builder, right, vectorPointer, "vector_right");
  LLVMValueRef vectorOffset =
      LLVMBuildUDiv(builder, vectorIndex, width, "vector_offset");
  LLVMValueRef destinationAddress = LLVMBuildGEP2(builder, vectorType,
      vectorDestination, &vectorOffset, 1, "vector_dst_address");
  LLVMValueRef leftAddress = LLVMBuildGEP2(builder, vectorType,
      vectorLeft, &vectorOffset, 1, "vector_left_address");
  LLVMValueRef rightAddress = LLVMBuildGEP2(builder, vectorType,
      vectorRight, &vectorOffset, 1, "vector_right_address");
  LLVMValueRef leftValues =
      LLVMBuildLoad2(builder, vectorType, leftAddress, "left_values");
  LLVMValueRef rightValues =
      LLVMBuildLoad2(builder, vectorType, rightAddress, "right_values");
  LLVMValueRef vectorSum;
  if (fusedMultiplyAdd) {
    LLVMValueRef destinationValues =
        LLVMBuildLoad2(builder, vectorType, destinationAddress,
            "destination_values");
    vectorSum = destinationValues;
    for (unsigned repetition = 0; repetition < 8; repetition++) {
      vectorSum = LLVMBuildFAdd(builder,
          LLVMBuildFMul(builder, vectorSum, leftValues,
              "vector_product"),
          rightValues, "vector_fma");
    }
  } else {
    vectorSum = LLVMBuildFAdd(builder, leftValues, rightValues,
        "vector_sum");
  }
  LLVMBuildStore(builder,
      vectorSum, destinationAddress);
  LLVMValueRef nextVectorIndex =
      LLVMBuildAdd(builder, vectorIndex, width, "next_vector_index");
  LLVMBuildBr(builder, vectorCheck);
  LLVMAddIncoming(vectorIndex, &nextVectorIndex, &vectorLoop, 1);

  LLVMPositionBuilderAtEnd(builder, scalarCheck);
  LLVMValueRef scalarIndex = LLVMBuildPhi(builder, i64, "scalar_index");
  LLVMAddIncoming(scalarIndex, &vectorIndex, &vectorCheck, 1);
  LLVMValueRef hasScalar = LLVMBuildICmp(builder, LLVMIntULT,
      scalarIndex, count, "has_scalar");
  LLVMBuildCondBr(builder, hasScalar, scalarLoop, done);

  LLVMPositionBuilderAtEnd(builder, scalarLoop);
  LLVMBuildBr(builder, scalarBody);

  LLVMPositionBuilderAtEnd(builder, scalarBody);
  LLVMValueRef scalarDestination = LLVMBuildGEP2(builder, doubleType,
      destination, &scalarIndex, 1, "scalar_dst_address");
  LLVMValueRef scalarLeft = LLVMBuildGEP2(builder, doubleType, left,
      &scalarIndex, 1, "scalar_left_address");
  LLVMValueRef scalarRight = LLVMBuildGEP2(builder, doubleType, right,
      &scalarIndex, 1, "scalar_right_address");
  LLVMValueRef leftValue =
      LLVMBuildLoad2(builder, doubleType, scalarLeft, "left_value");
  LLVMValueRef rightValue =
      LLVMBuildLoad2(builder, doubleType, scalarRight, "right_value");
  LLVMValueRef scalarSum;
  if (fusedMultiplyAdd) {
    LLVMValueRef destinationValue =
        LLVMBuildLoad2(builder, doubleType, scalarDestination,
            "destination_value");
    scalarSum = destinationValue;
    for (unsigned repetition = 0; repetition < 8; repetition++) {
      scalarSum = LLVMBuildFAdd(builder,
          LLVMBuildFMul(builder, scalarSum, leftValue,
              "scalar_product"),
          rightValue, "scalar_fma");
    }
  } else {
    scalarSum = LLVMBuildFAdd(builder, leftValue, rightValue,
        "scalar_sum");
  }
  LLVMBuildStore(builder,
      scalarSum, scalarDestination);
  LLVMValueRef nextScalarIndex = LLVMBuildAdd(builder, scalarIndex,
      LLVMConstInt(i64, 1, false), "next_scalar_index");
  LLVMBuildBr(builder, scalarCheck);
  LLVMAddIncoming(scalarIndex, &nextScalarIndex, &scalarBody, 1);

  LLVMPositionBuilderAtEnd(builder, done);
  LLVMBuildRetVoid(builder);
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

  JitVectorKernel* kernel = calloc(1, sizeof(*kernel));
  if (kernel == NULL) {
    return NULL;
  }
  kernel->entry = (void (*)(double*, const double*, const double*,
      uint64_t))(uintptr_t)address;
  kernel->vectorWidth = vectorWidth;
  return kernel;
}

JitVectorKernel* jitCompileVectorAddWidth(JitState* jit,
    unsigned vectorWidth) {
  return jitCompileVectorKernelWidth(jit, vectorWidth, false);
}

JitVectorKernel* jitCompileVectorFmaWidth(JitState* jit,
    unsigned vectorWidth) {
  return jitCompileVectorKernelWidth(jit, vectorWidth, true);
}

JitMatrixKernel* jitCompileMatrixMultiply(JitState* jit) {
  if (jit == NULL) {
    return NULL;
  }

  char name[32];
  snprintf(name, sizeof(name), "clox_matrix_multiply_%u", jit->nextId++);
  LLVMContextRef context = LLVMContextCreate();
  LLVMOrcThreadSafeContextRef threadSafeContext =
      LLVMOrcCreateNewThreadSafeContextFromLLVMContext(context);
  LLVMModuleRef module =
      LLVMModuleCreateWithNameInContext(name, context);
  char* triple = LLVMGetDefaultTargetTriple();
  LLVMSetTarget(module, triple);
  LLVMDisposeMessage(triple);
  LLVMTargetDataRef targetData =
      LLVMCreateTargetDataLayout(jit->targetMachine);
  LLVMSetModuleDataLayout(module, targetData);
  LLVMDisposeTargetData(targetData);

  LLVMTypeRef i64 = LLVMInt64TypeInContext(context);
  LLVMTypeRef doubleType = LLVMDoubleTypeInContext(context);
  LLVMTypeRef doublePointer = LLVMPointerType(doubleType, 0);
  LLVMTypeRef parameters[] = {doublePointer, doublePointer,
    doublePointer, i64};
  LLVMTypeRef functionType = LLVMFunctionType(
      LLVMVoidTypeInContext(context), parameters, 4, false);
  LLVMValueRef function = LLVMAddFunction(module, name, functionType);
  LLVMBuilderRef builder = LLVMCreateBuilderInContext(context);

  LLVMBasicBlockRef entry =
      LLVMAppendBasicBlockInContext(context, function, "entry");
  LLVMBasicBlockRef iCheck =
      LLVMAppendBasicBlockInContext(context, function, "i_check");
  LLVMBasicBlockRef iBody =
      LLVMAppendBasicBlockInContext(context, function, "i_body");
  LLVMBasicBlockRef kCheck =
      LLVMAppendBasicBlockInContext(context, function, "k_check");
  LLVMBasicBlockRef kBody =
      LLVMAppendBasicBlockInContext(context, function, "k_body");
  LLVMBasicBlockRef jCheck =
      LLVMAppendBasicBlockInContext(context, function, "j_check");
  LLVMBasicBlockRef jBody =
      LLVMAppendBasicBlockInContext(context, function, "j_body");
  LLVMBasicBlockRef done =
      LLVMAppendBasicBlockInContext(context, function, "done");

  LLVMValueRef destination = LLVMGetParam(function, 0);
  LLVMValueRef left = LLVMGetParam(function, 1);
  LLVMValueRef right = LLVMGetParam(function, 2);
  LLVMValueRef dimension = LLVMGetParam(function, 3);
  LLVMValueRef zero = LLVMConstInt(i64, 0, false);
  LLVMValueRef one = LLVMConstInt(i64, 1, false);

  LLVMPositionBuilderAtEnd(builder, entry);
  LLVMBuildBr(builder, iCheck);

  LLVMPositionBuilderAtEnd(builder, iCheck);
  LLVMValueRef i = LLVMBuildPhi(builder, i64, "i");
  LLVMAddIncoming(i, &zero, &entry, 1);
  LLVMValueRef hasI = LLVMBuildICmp(builder, LLVMIntULT, i, dimension,
      "has_i");
  LLVMBuildCondBr(builder, hasI, iBody, done);

  LLVMPositionBuilderAtEnd(builder, iBody);
  LLVMBuildBr(builder, kCheck);

  LLVMPositionBuilderAtEnd(builder, kCheck);
  LLVMValueRef k = LLVMBuildPhi(builder, i64, "k");
  LLVMAddIncoming(k, &zero, &iBody, 1);
  LLVMValueRef nextI = LLVMBuildAdd(builder, i, one, "next_i");
  LLVMValueRef hasK = LLVMBuildICmp(builder, LLVMIntULT, k, dimension,
      "has_k");
  LLVMBuildCondBr(builder, hasK, kBody, iCheck);

  LLVMPositionBuilderAtEnd(builder, kBody);
  LLVMBuildBr(builder, jCheck);

  LLVMPositionBuilderAtEnd(builder, jCheck);
  LLVMValueRef j = LLVMBuildPhi(builder, i64, "j");
  LLVMAddIncoming(j, &zero, &kBody, 1);
  LLVMValueRef nextK = LLVMBuildAdd(builder, k, one, "next_k");
  LLVMValueRef hasJ = LLVMBuildICmp(builder, LLVMIntULT, j, dimension,
      "has_j");
  LLVMBuildCondBr(builder, hasJ, jBody, kCheck);

  LLVMPositionBuilderAtEnd(builder, jBody);
  LLVMValueRef iTimesN = LLVMBuildMul(builder, i, dimension, "i_times_n");
  LLVMValueRef kTimesN = LLVMBuildMul(builder, k, dimension, "k_times_n");
  LLVMValueRef cIndex = LLVMBuildAdd(builder, iTimesN, j, "c_index");
  LLVMValueRef aIndex = LLVMBuildAdd(builder, iTimesN, k, "a_index");
  LLVMValueRef bIndex = LLVMBuildAdd(builder, kTimesN, j, "b_index");
  LLVMValueRef cAddress = LLVMBuildGEP2(builder, doubleType, destination,
      &cIndex, 1, "c_address");
  LLVMValueRef aAddress = LLVMBuildGEP2(builder, doubleType, left,
      &aIndex, 1, "a_address");
  LLVMValueRef bAddress = LLVMBuildGEP2(builder, doubleType, right,
      &bIndex, 1, "b_address");
  LLVMValueRef cValue =
      LLVMBuildLoad2(builder, doubleType, cAddress, "c_value");
  LLVMValueRef aValue =
      LLVMBuildLoad2(builder, doubleType, aAddress, "a_value");
  LLVMValueRef bValue =
      LLVMBuildLoad2(builder, doubleType, bAddress, "b_value");
  LLVMBuildStore(builder,
      LLVMBuildFAdd(builder, cValue,
          LLVMBuildFMul(builder, aValue, bValue, "product"), "sum"),
      cAddress);
  LLVMValueRef nextJ = LLVMBuildAdd(builder, j, one, "next_j");
  LLVMBuildBr(builder, jCheck);
  LLVMAddIncoming(j, &nextJ, &jBody, 1);

  LLVMAddIncoming(k, &nextK, &jCheck, 1);

  LLVMPositionBuilderAtEnd(builder, iCheck);
  LLVMAddIncoming(i, &nextI, &kCheck, 1);

  LLVMPositionBuilderAtEnd(builder, done);
  LLVMBuildRetVoid(builder);
  LLVMDisposeBuilder(builder);

  char* verificationError = NULL;
  if (LLVMVerifyModule(module, LLVMReturnStatusAction,
      &verificationError) != 0) {
    fprintf(stderr, "Matrix JIT verification error: %s\n",
        verificationError);
    LLVMDisposeMessage(verificationError);
    LLVMDisposeModule(module);
    LLVMOrcDisposeThreadSafeContext(threadSafeContext);
    return NULL;
  }
  LLVMDisposeMessage(verificationError);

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

  JitMatrixKernel* kernel = calloc(1, sizeof(*kernel));
  if (kernel == NULL) {
    return NULL;
  }
  kernel->entry = (void (*)(double*, const double*, const double*,
      uint64_t))(uintptr_t)address;
  return kernel;
}
