#include "jit.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ubench.h"

#define ELEMENT_COUNT (1u << 24)
#define HOST_VECTOR_WIDTH UINT_MAX
#define FMA_REPETITIONS 8
#define MATRIX_DIMENSION 128

static double* destination;
static double* left;
static double* right;
static JitState* jit;
static JitVectorKernel* vectorKernel;
static volatile double checksum;
static bool reportedHost;

static void matrixMultiply(double* output, const double* left,
    const double* right, size_t dimension) {
  for (size_t i = 0; i < dimension; i++) {
    for (size_t k = 0; k < dimension; k++) {
      for (size_t j = 0; j < dimension; j++) {
        output[i * dimension + j] +=
            left[i * dimension + k] * right[k * dimension + j];
      }
    }
  }
}

static double* allocateAligned(size_t count) {
  void* memory = NULL;
  assert(posix_memalign(&memory, 64, count * sizeof(double)) == 0);
  return memory;
}

__attribute__((noinline, optimize("no-tree-vectorize"),
    target("no-avx,no-avx2,no-avx512f,no-avx512dq,no-avx512cd,no-avx512bw,"
           "no-avx512vl,no-fma"))) static void
scalarAdd(double* output, const double* a, const double* b,
    size_t count) {
  for (size_t i = 0; i < count; i++) {
    output[i] = a[i] + b[i];
  }
}

__attribute__((noinline, optimize("no-tree-vectorize"),
    target("no-avx,no-avx2,no-avx512f,no-avx512dq,no-avx512cd,no-avx512bw,"
           "no-avx512vl,no-fma"))) static void
scalarFma(double* output, const double* a, const double* b,
    size_t count) {
  for (size_t i = 0; i < count; i++) {
    double value = output[i];
    for (unsigned repetition = 0; repetition < FMA_REPETITIONS;
        repetition++) {
      value = value * a[i] + b[i];
    }
    output[i] = value;
  }
}

static void setup(unsigned vectorWidth, bool noAvx) {
  destination = allocateAligned(ELEMENT_COUNT);
  left = allocateAligned(ELEMENT_COUNT);
  right = allocateAligned(ELEMENT_COUNT);
  for (size_t i = 0; i < ELEMENT_COUNT; i++) {
    destination[i] = 1.0;
    left[i] = (double)(i % 1000) * 0.25;
    right[i] = (double)(i % 701) * 0.5;
  }

  if (vectorWidth != 0) {
    jit = noAvx ? jitCreateNoAvx() : jitCreate();
    assert(jit != NULL);
    if (vectorWidth == HOST_VECTOR_WIDTH) {
      vectorWidth = jitHasHostFeature(jit, "avx512f") ? 8 : 4;
    }
    vectorKernel = jitCompileVectorAddWidth(jit, vectorWidth);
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
      fprintf(stdout, "LLVM host-vector width: %u doubles (%u bits)\n",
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
  setup(0, true);
  while (ubench_do_benchmark(ubench_run_state) > 0) {
    scalarAdd(destination, left, right, ELEMENT_COUNT);
    checksum += destination[ELEMENT_COUNT / 2];
  }
  teardown();
}

UBENCH_EX(Vector, LLVMScalar) {
  setup(1, true);
  while (ubench_do_benchmark(ubench_run_state) > 0) {
    vectorKernel->entry(destination, left, right, ELEMENT_COUNT);
    checksum += destination[ELEMENT_COUNT / 2];
  }
  teardown();
}

UBENCH_EX(Vector, LLVMHostVector) {
  setup(HOST_VECTOR_WIDTH, false);
  while (ubench_do_benchmark(ubench_run_state) > 0) {
    vectorKernel->entry(destination, left, right, ELEMENT_COUNT);
    checksum += destination[ELEMENT_COUNT / 2];
  }
  teardown();
}

UBENCH_EX(FMA, ScalarC) {
  setup(0, true);
  while (ubench_do_benchmark(ubench_run_state) > 0) {
    scalarFma(destination, left, right, ELEMENT_COUNT);
    checksum += destination[ELEMENT_COUNT / 2];
  }
  teardown();
}

UBENCH_EX(FMA, LLVMScalar) {
  setup(1, true);
  vectorKernel = jitCompileVectorFmaWidth(jit, 1);
  assert(vectorKernel != NULL);
  while (ubench_do_benchmark(ubench_run_state) > 0) {
    vectorKernel->entry(destination, left, right, ELEMENT_COUNT);
    checksum += destination[ELEMENT_COUNT / 2];
  }
  teardown();
}

UBENCH_EX(FMA, LLVMHostVector) {
  setup(HOST_VECTOR_WIDTH, false);
  free(vectorKernel);
  vectorKernel = jitCompileVectorFmaWidth(jit,
      jitHasHostFeature(jit, "avx512f") ? 8 : 4);
  assert(vectorKernel != NULL);
  while (ubench_do_benchmark(ubench_run_state) > 0) {
    vectorKernel->entry(destination, left, right, ELEMENT_COUNT);
    checksum += destination[ELEMENT_COUNT / 2];
  }
  teardown();
}

UBENCH_EX(Matrix, ScalarC) {
  size_t elements = MATRIX_DIMENSION * MATRIX_DIMENSION;
  double* output = allocateAligned(elements);
  double* leftMatrix = allocateAligned(elements);
  double* rightMatrix = allocateAligned(elements);
  for (size_t i = 0; i < elements; i++) {
    output[i] = 0.0;
    leftMatrix[i] = (double)(i % 17) * 0.03125;
    rightMatrix[i] = (double)(i % 23) * 0.015625;
  }
  while (ubench_do_benchmark(ubench_run_state) > 0) {
    memset(output, 0, elements * sizeof(double));
    matrixMultiply(output, leftMatrix, rightMatrix, MATRIX_DIMENSION);
    checksum += output[MATRIX_DIMENSION + 3];
  }
  free(output);
  free(leftMatrix);
  free(rightMatrix);
}

UBENCH_EX(Matrix, LLVMJIT) {
  size_t elements = MATRIX_DIMENSION * MATRIX_DIMENSION;
  double* output = allocateAligned(elements);
  double* leftMatrix = allocateAligned(elements);
  double* rightMatrix = allocateAligned(elements);
  double* expected = allocateAligned(elements);
  for (size_t i = 0; i < elements; i++) {
    output[i] = 0.0;
    expected[i] = 0.0;
    leftMatrix[i] = (double)(i % 17) * 0.03125;
    rightMatrix[i] = (double)(i % 23) * 0.015625;
  }
  JitState* matrixJit = jitCreate();
  assert(matrixJit != NULL);
  JitMatrixKernel* matrixKernel =
      jitCompileMatrixMultiply(matrixJit);
  assert(matrixKernel != NULL);
  matrixMultiply(expected, leftMatrix, rightMatrix, MATRIX_DIMENSION);
  matrixKernel->entry(output, leftMatrix, rightMatrix, MATRIX_DIMENSION);
  for (size_t i = 0; i < elements; i++) {
    assert(fabs(output[i] - expected[i]) < 1e-12);
  }
  memset(output, 0, elements * sizeof(double));
  while (ubench_do_benchmark(ubench_run_state) > 0) {
    memset(output, 0, elements * sizeof(double));
    matrixKernel->entry(output, leftMatrix, rightMatrix, MATRIX_DIMENSION);
    checksum += output[MATRIX_DIMENSION + 3];
  }
  free(matrixKernel);
  jitFree(matrixJit);
  free(output);
  free(leftMatrix);
  free(rightMatrix);
  free(expected);
}

UBENCH_MAIN();
