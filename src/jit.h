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

JitState* jitCreate(void);
void jitFree(JitState* jit);
JitLoop* jitCompileLoop(JitState* jit, Chunk* chunk, size_t header,
    size_t backEdge);

#endif
