#include "vm.h"

#include <assert.h>
#include <stdio.h>

#include "ubench.h"

static const char workload[] =
    "fun hotLoop() {"
    "  var i = 0;"
    "  var sum = 0;"
    "  while (i < 20000000) {"
    "    sum = sum + i;"
    "    i = i + 1;"
    "  }"
    "  return sum;"
    "}";

static void runBenchmark(struct ubench_run_state_s* state,
    bool enableCaches, bool enableTypes, bool enableJit) {
  VM vm;
  initVM(&vm, stdout, stderr);
  vm.enableHotPropertyCache = enableCaches;
  vm.enableTypeSpecialization = enableTypes;
  vm.enableHotLoopDetection = enableJit;

  assert(interpret(&vm, workload) == INTERPRET_OK);
  ObjString* name = copyString(&vm.gc, &vm.strings, "hotLoop", 7);
  Value slot;
  assert(tableGet(&vm.globals, name, &slot));
  Value callable = vm.globalSlots.values[(int)AS_NUMBER(slot)];
  assert(IS_CLOSURE(callable) || IS_FUNCTION(callable));
  Obj* function = AS_OBJ(callable);
  push(&vm, callable);
  assert(interpretCall(&vm, function, 0) == INTERPRET_OK);

  while (ubench_do_benchmark(state) > 0) {
    push(&vm, callable);
    assert(interpretCall(&vm, function, 0) == INTERPRET_OK);
  }
  freeVM(&vm);
}

UBENCH_EX(JIT, Baseline) {
  runBenchmark(ubench_run_state, false, false, false);
}

UBENCH_EX(JIT, AdaptiveInterpreter) {
  runBenchmark(ubench_run_state, true, true, false);
}

UBENCH_EX(JIT, NativeLoop) {
  runBenchmark(ubench_run_state, true, true, true);
}

UBENCH_MAIN();
