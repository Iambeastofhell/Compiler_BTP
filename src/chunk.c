#include "chunk.h"

#include <stdlib.h>
#include <string.h>

#include "gc.h"
#include "memory.h"

void initChunk(Chunk* chunk) {
  chunk->count = 0;
  chunk->capacity = 0;
  chunk->code = NULL;
  chunk->lines = NULL;
  chunk->executionCounts = NULL;
  chunk->hotLoopHeaders = NULL;
  chunk->jitLoops = NULL;
  chunk->propertyCaches = NULL;
  chunk->leftTypes = NULL;
  chunk->rightTypes = NULL;
  initValueArray(&chunk->constants);
}

void freeChunk(GC* gc, Chunk* chunk) {
  FREE_ARRAY(gc, uint8_t, chunk->code, chunk->capacity);
  FREE_ARRAY(gc, int, chunk->lines, chunk->capacity);
  FREE_ARRAY(gc, uint64_t, chunk->executionCounts, chunk->capacity);
  FREE_ARRAY(gc, uint8_t, chunk->hotLoopHeaders, chunk->capacity);
  for (int i = 0; i < chunk->capacity; i++) {
    free(chunk->jitLoops[i]);
  }
  FREE_ARRAY(gc, void*, chunk->jitLoops, chunk->capacity);
  FREE_ARRAY(gc, PropertyCache, chunk->propertyCaches, chunk->capacity);
  FREE_ARRAY(gc, TypeFeedback, chunk->leftTypes, chunk->capacity);
  FREE_ARRAY(gc, TypeFeedback, chunk->rightTypes, chunk->capacity);
  freeValueArray(gc, &chunk->constants);
  initChunk(chunk);
}

void writeChunk(GC* gc, Chunk* chunk, uint8_t byte, int line) {
  if (chunk->capacity < chunk->count + 1) {
    int oldCapacity = chunk->capacity;
    int newCapacity = GROW_CAPACITY(oldCapacity);
    chunk->code =
        GROW_ARRAY(gc, uint8_t, chunk->code, oldCapacity, newCapacity);
    chunk->lines =
        GROW_ARRAY(gc, int, chunk->lines, oldCapacity, newCapacity);
    chunk->executionCounts = GROW_ARRAY(gc, uint64_t,
        chunk->executionCounts, oldCapacity, newCapacity);
    chunk->hotLoopHeaders = GROW_ARRAY(gc, uint8_t,
        chunk->hotLoopHeaders, oldCapacity, newCapacity);
    chunk->jitLoops = GROW_ARRAY(gc, void*, chunk->jitLoops,
        oldCapacity, newCapacity);
    memset(chunk->executionCounts + oldCapacity, 0,
        (size_t)(newCapacity - oldCapacity) * sizeof(uint64_t));
    memset(chunk->hotLoopHeaders + oldCapacity, 0,
        (size_t)(newCapacity - oldCapacity) * sizeof(uint8_t));
    memset(chunk->jitLoops + oldCapacity, 0,
        (size_t)(newCapacity - oldCapacity) * sizeof(void*));
    chunk->propertyCaches = GROW_ARRAY(gc, PropertyCache,
        chunk->propertyCaches, oldCapacity, newCapacity);
    chunk->leftTypes = GROW_ARRAY(gc, TypeFeedback, chunk->leftTypes,
        oldCapacity, newCapacity);
    chunk->rightTypes = GROW_ARRAY(gc, TypeFeedback, chunk->rightTypes,
        oldCapacity, newCapacity);
    memset(chunk->propertyCaches + oldCapacity, 0,
        (size_t)(newCapacity - oldCapacity) * sizeof(PropertyCache));
    memset(chunk->leftTypes + oldCapacity, 0,
        (size_t)(newCapacity - oldCapacity) * sizeof(TypeFeedback));
    memset(chunk->rightTypes + oldCapacity, 0,
        (size_t)(newCapacity - oldCapacity) * sizeof(TypeFeedback));
    chunk->capacity = newCapacity;
  }

  chunk->code[chunk->count] = byte;
  chunk->lines[chunk->count] = line;
  chunk->count++;
}

int addConstant(GC* gc, Chunk* chunk, Value value) {
  pushTemp(gc, value);
  writeValueArray(gc, &chunk->constants, value);
  popTemp(gc);
  return chunk->constants.count - 1;
}

int findConstant(Chunk* chunk, Value value) {
  return findInValueArray(&chunk->constants, value);
}
