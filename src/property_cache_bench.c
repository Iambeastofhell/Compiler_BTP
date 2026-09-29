#include "vm.h"

#include <assert.h>
#include <stdio.h>

#include "ubench.h"

static const char propertyPath[] =
    "class Counter { value(){ return 1; } }"
    "var counter = Counter();"
    "var total = 0;"
    "for (var i = 0; i < 100000; i = i + 1) {"
    "  total = total + counter.value();"
    "}";

UBENCH_EX(PropertyCache, Disabled) {
  VM vm;
  InterpretResult ires;

  UBENCH_DO_BENCHMARK() {
    initVM(&vm, stdout, stderr);
    vm.enableHotPropertyCache = false;
    ires = interpret(&vm, propertyPath);
    freeVM(&vm);
  }
  assert(ires == INTERPRET_OK);
}

UBENCH_EX(PropertyCache, Enabled) {
  VM vm;
  InterpretResult ires;

  UBENCH_DO_BENCHMARK() {
    initVM(&vm, stdout, stderr);
    ires = interpret(&vm, propertyPath);
    freeVM(&vm);
  }
  assert(ires == INTERPRET_OK);
}

UBENCH_MAIN();
