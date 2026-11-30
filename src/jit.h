#pragma once
#ifndef clox_jit_h
#define clox_jit_h

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "chunk.h"

typedef struct JitState JitState;

typedef struct {
  uint64_t (*entry)(uint64_t* slots);
  size_t exit;
} JitLoop;

typedef struct {
  void (*entry)(double* destination, const double* left,
      const double* right, uint64_t count);
  unsigned vectorWidth;
} JitVectorKernel;

typedef struct {
  void (*entry)(double* destination, const double* left,
      const double* right, uint64_t dimension);
} JitMatrixKernel;

JitState* jitCreate(void);
JitState* jitCreateNoAvx(void);
void jitFree(JitState* jit);
bool jitHasHostFeature(const JitState* jit, const char* feature);
JitLoop* jitCompileLoop(JitState* jit, Chunk* chunk, size_t header,
    size_t backEdge);
JitVectorKernel* jitCompileVectorAddWidth(JitState* jit,
    unsigned vectorWidth);
JitVectorKernel* jitCompileVectorAdd(JitState* jit);
JitVectorKernel* jitCompileVectorFmaWidth(JitState* jit,
    unsigned vectorWidth);
JitMatrixKernel* jitCompileMatrixMultiply(JitState* jit);

#endif
