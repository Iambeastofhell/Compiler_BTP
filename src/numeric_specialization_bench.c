#include "vm.h"

#include <assert.h>
#include <stdio.h>

#include "ubench.h"

static const char numericLoop[] =
    "var total = 0;"
    "for (var i = 0; i < 2000000; i = i + 1) {"
    "  total = total + i;"
    "  total = total - 1;"
    "  total = total * 1.000001;"
    "  total = total / 1.000001;"
    "  if (total > i) total = total + 0;"
    "}";

UBENCH_EX(NumericSpecialization, Disabled) {
  VM vm;
  InterpretResult ires;

  UBENCH_DO_BENCHMARK() {
    initVM(&vm, stdout, stderr);
    vm.enableHotPropertyCache = false;
    vm.enableTypeSpecialization = false;
    ires = interpret(&vm, numericLoop);
    freeVM(&vm);
  }
  assert(ires == INTERPRET_OK);
}

UBENCH_EX(NumericSpecialization, Enabled) {
  VM vm;
  InterpretResult ires;

  UBENCH_DO_BENCHMARK() {
    initVM(&vm, stdout, stderr);
    ires = interpret(&vm, numericLoop);
    freeVM(&vm);
  }
  assert(ires == INTERPRET_OK);
}

UBENCH_MAIN();
