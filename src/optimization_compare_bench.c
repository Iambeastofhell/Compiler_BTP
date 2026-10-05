#include "vm.h"

#include <assert.h>
#include <stdio.h>

#include "ubench.h"

static const char workload[] =
    "class Counter { value(){ return 1; } }"
    "var counter = Counter();"
    "var total = 2 + 3 * 4;"
    "for (var i = 0; i < 2000000; i = i + 1) {"
    "  total = total + i + counter.value();"
    "}";

UBENCH_EX(OptimizationCompare, Workload) {
  VM vm;
  InterpretResult ires;
  const char* mode = "all";
#ifdef OPTIMIZATION_MODE
  mode = OPTIMIZATION_MODE;
#endif

  UBENCH_DO_BENCHMARK() {
    initVM(&vm, stdout, stderr);
    vm.enableHotPropertyCache =
        mode[0] == 'c' || mode[0] == 't' || mode[0] == 'a';
    vm.enableTypeSpecialization =
        mode[0] == 't' || mode[0] == 'a';
    ires = interpret(&vm, workload);
    freeVM(&vm);
  }
  assert(ires == INTERPRET_OK);
}

UBENCH_MAIN();
