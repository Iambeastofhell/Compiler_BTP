#include "jit.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "ubench.h"

#define ELEMENT_COUNT (1u << 24)

static double* destination;
static double* left;
static double* right;
static JitState* jit;
static JitVectorKernel* vectorKernel;
static volatile double checksum;
static bool reportedHost;

static double* allocateAligned(size_t count) {
  void* memory = NULL;
  assert(posix_memalign(&memory, 64, count * sizeof(double)) == 0);
  return memory;
}

static void scalarAdd(double* output, const double* a, const double* b,
    size_t count) {
  for (size_t i = 0; i < count; i++) {
    output[i] = a[i] + b[i];
  }
}

static void setup(bool compileKernel) {
  destination = allocateAligned(ELEMENT_COUNT);
  left = allocateAligned(ELEMENT_COUNT);
  right = allocateAligned(ELEMENT_COUNT);
  for (size_t i = 0; i < ELEMENT_COUNT; i++) {
    left[i] = (double)(i % 1000) * 0.25;
    right[i] = (double)(i % 701) * 0.5;
  }

  if (compileKernel) {
    jit = jitCreate();
    assert(jit != NULL);
    vectorKernel = jitCompileVectorAdd(jit);
    assert(vectorKernel != NULL);
    vectorKernel->entry(destination, left, right, ELEMENT_COUNT);
    assert(destination[0] == left[0] + right[0]);
    assert(destination[ELEMENT_COUNT - 1] ==
        left[ELEMENT_COUNT - 1] + right[ELEMENT_COUNT - 1]);
    vectorKernel->entry(destination, left, right, 19);
    assert(destination[18] == left[18] + right[18]);
    checksum = destination[ELEMENT_COUNT / 2];
    if (!reportedHost) {
      fprintf(stdout, "host AVX-512F: %s\n",
          jitHasHostFeature(jit, "avx512f") ? "yes" : "no");
      fprintf(stdout, "vector width: %u doubles (%u bits)\n",
          vectorKernel->vectorWidth, vectorKernel->vectorWidth * 64);
      reportedHost = true;
    }
  }
}

static void teardown(void) {
  if (vectorKernel != NULL) {
    free(vectorKernel);
    jitFree(jit);
    vectorKernel = NULL;
    jit = NULL;
  }
  free(destination);
  free(left);
  free(right);
}

UBENCH_EX(Vector, ScalarC) {
  setup(false);
  while (ubench_do_benchmark(ubench_run_state) > 0) {
    scalarAdd(destination, left, right, ELEMENT_COUNT);
    checksum += destination[ELEMENT_COUNT / 2];
  }
  teardown();
}

UBENCH_EX(Vector, LLVMNative) {
  setup(true);
  while (ubench_do_benchmark(ubench_run_state) > 0) {
    vectorKernel->entry(destination, left, right, ELEMENT_COUNT);
    checksum += destination[ELEMENT_COUNT / 2];
  }
  teardown();
}

UBENCH_MAIN();
