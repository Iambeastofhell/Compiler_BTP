# CHANGELOG

## 2026-10-20 - First LLVM native JIT prototype

CloX now contains a working, deliberately restricted native JIT prototype
using LLVM ORC LLJIT. The VM starts by interpreting bytecode, counts backward
loop edges, and attempts native compilation when a loop reaches
`HOT_THRESHOLD`.

The current JIT recognizes compiler-generated numeric local loops of the form:

```lox
while (i < limit) {
  sum = sum + i;
  i = i + increment;
}
```

LLVM generates machine code in executable memory for the loop. The generated
code reads and updates NaN-boxed numeric local slots directly. Initial numeric
guards protect entry to native code; unsupported loop shapes and failed guards
remain on the normal interpreter path.

The JIT now detects the host target, CPU features, and data layout, configures
LLVM's target machine and ORC builder accordingly, and runs an `O3` pass
pipeline before materialization. The target-dependent configuration is isolated
from bytecode recognition and interpreter fallback. The current warmed
benchmark remains slower than the adaptive interpreter, so this is a correctness
and backend-readiness milestone rather than a performance claim.

This is not yet a full-language JIT. Objects, strings, closures, arbitrary
calls, dynamic property access, and general deoptimization are still handled
by the interpreter.

### Build and benchmark

LLVM development packages and `llvm-config` are required:

```bash
sudo dnf install llvm llvm-devel clang
make MODE=release jit-bench
```

The benchmark compares three configurations of the same numeric workload:

```bash
./build/release/jit_bench --filter JIT
```

`Baseline` disables the existing adaptive caches and specialization.
`AdaptiveInterpreter` enables those runtime optimizations but keeps native JIT
disabled. `NativeLoop` enables both adaptive optimizations and LLVM native
compilation after the loop becomes hot. The function is warmed before timed
samples, so LLVM initialization and first compilation are not included in the
reported steady-state samples.

Latest warmed benchmark results:

| Configuration | Mean |
| --- | ---: |
| `JIT.NativeLoop` | 554.588 ms |
| `JIT.AdaptiveInterpreter` | 476.587 ms |
| `JIT.Baseline` | 516.535 ms |

The native loop is currently slower than the adaptive interpreter, so these
results establish the prototype's performance baseline rather than a speedup.

Added a separate LLVM vector-kernel benchmark for contiguous `double` arrays.
The generated kernel processes eight values per batch and handles the scalar
remainder. It reports whether the host exposes AVX-512F and compares the
runtime-generated vector kernel with a scalar C loop. This is intentionally a
backend benchmark: dynamic CloX lists are boxed values and are not yet safe for
direct AVX-512 processing.

## Week 3 - Polymorphic Caching

### What did we build?

We upgraded our **monomorphic cache** to a **polymorphic cache**! Think of it like upgrading from a single sticky note to a small notebook with 4 pages.

### Imagine it like this

You have a toy box. Every time you want a toy, you have to dig through the whole box to find it. That takes time!

A **monomorphic cache** was like a sticky note that could remember ONE toy's location. If you wanted a different toy, you had to dig again.

A **polymorphic cache** is like a small notebook with 4 pages. Each page remembers a different toy's location. Next time you want any of those toys, you just flip to the right page and grab it — no digging needed!

In our code, when accessing a property like `obj.x`, the VM now remembers answers for **up to 4 different (class, property name) pairs**. If you access `.x` on an `instance of A` and then on an `instance of B`, both are cached and served from memory — no expensive table lookup needed.

### What files did we touch?

- **`src/vm.h`** - Replaced `MonomorphicCache` with `PolymorphicCache`:
  - `CacheEntry` struct: holds `klass`, `name`, `value`, `valid`
  - `PolymorphicCache` struct: array of 4 `CacheEntry` + `count`
  - `#define POLYMORPHIC_CACHE_SIZE 4`

- **`src/vm.c`** - Added cache helpers and updated property opcodes:
  - `propertyCacheFind()`: searches all cache entries for a matching (klass, name)
  - `propertyCacheUpdate()`: updates existing entry or adds new one (round-robin)
  - Updated `OP_GET_PROPERTY` and `OP_SET_PROPERTY` to use the multi-entry cache

- **`src/vm_test.c`** - Added 2 test cases:
  - `PolyCache/0`: Same class, multiple instances
  - `PolyCache/1`: Different classes, same property name

### Test results

- All **726+ tests** pass
- Polymorphic cache correctly handles multiple class types
- Cache hits work for both same-class and different-class property accesses

### What did we build?

We added a **monomorphic cache** to our little language interpreter (called "clox"). Think of it like a sticky note on your desk!

### Imagine it like this

You have a toy box. Every time you want a toy, you have to dig through the whole box to find it. That takes time!

A monomorphic cache is like putting a sticky note on the toy box that says:
> "The red car is RIGHT HERE!"

Next time you want the red car, you don't dig through the box. You just look at the sticky note and grab it. **Fast!**

In our code, instead of looking up properties (like `f.x`) in a big table every time, we remember the answer. Next time we ask for the same thing from the same class, we just use our memory instead of searching again.

### What files did we touch?

- **`src/vm.h`** - We added a new `MonomorphicCache` "sticker" that remembers:
  - Which class it's for (`klass`)
  - Which property name it remembers (`name`)
  - What the answer was (`value`)
  - Whether it has a valid answer (`valid`)

- **`src/vm.c`** - We told the interpreter:
  1. When you first look up a property, save the answer to your sticky note
  2. Next time someone asks for the same property from the same class, just read from your sticky note - don't search again!
  3. When someone changes a property value, update your sticky note

### What did we add?

| What | Why |
| ------ | ----- |
| `MonomorphicCache` struct | A container to hold our "sticky note" memory |
| Cache hit in `OP_GET_PROPERTY` | When the class and name match, skip the table lookup |
| Cache hit in `OP_SET_PROPERTY` | When the class and name match, update the cached value too |
| Cache population | After a regular lookup, save the result to the cache |

### How to run the code

```bash
# Build everything
make build

# Run all tests (all 247 tests should pass!)
make test

# Run the interpreter on a file
./build/debug/clox myscript.lox

# Create a test file
echo 'class Dog{} var d=Dog(); d.name="Buddy"; print d.name;' > myscript.lox
./build/debug/clox myscript.lox
```

### What worked before vs. now

Before: Every time you ask `f.x`, the interpreter digs through a big table to find the answer.

After: First time asks `f.x` --> digs through table, finds answer, writes it on a sticky note. Second time asks `f.x` --> looks at sticky note, gives answer immediately!

### Test results

- All 247 tests pass
- Cache works correctly with repeated property access
- Cache updates when property values change

# Polymorphic Caching in CloX VM

## Overview

Polymorphic caching is a VM optimization that makes repeated property lookups faster.

Previously, CloX used a **monomorphic cache**, which could store only one `(class, property)` lookup at a time. We replaced it with a **polymorphic cache** that stores up to 4 entries.

On each property access, the VM:

1. Checks the cache for a matching `(class, property)` pair.
2. Uses the cached value on a hit.
3. Performs a normal lookup and updates the cache on a miss.
4. Uses round-robin replacement when the cache is full.

This allows property access to remain fast even when the same code works with objects from different classes.

## Changes

- Replaced `MonomorphicCache` with `PolymorphicCache` in `vm.h`.
- Added `propertyCacheFind()` and `propertyCacheUpdate()` in `vm.c`.
- Updated `OP_GET_PROPERTY` and `OP_SET_PROPERTY` to use the new cache.
- Added tests for same-class and multi-class property access.

## Files Changed

| File            | Changes                        |
| --------------- | ------------------------------ |
| `src/vm.h`      | Added polymorphic cache        |
| `src/vm.c`      | Cache logic and opcode updates |
| `src/vm_test.c` | Added polymorphic cache tests  |

## Build & Test

```bash
make
make test
./build/debug/vm_test PolyCache
```

For a release build:

```bash
make MODE=release
```

Other useful commands:

```bash
make cleanall
make checkformat
./build/debug/clox < script.lox
```

## 2026-09-30 - Hot Path and Constant-Folding Work

This week we added compile-time folding for numeric literal expressions and
comparisons, so expressions such as `2 + 3 * 4` can be emitted as a single
constant instead of several arithmetic instructions.

The hot method path was also extended to direct calls such as
`counter.value()`. After a call site becomes hot, the VM reuses the cached
method instead of searching the class method table every time, without
allocating a temporary bound method for the direct call. A benchmark was added
to compare the enabled and disabled paths.

Hotness tracking was changed from one global counter per opcode to counters
stored per function and bytecode offset. This means unrelated call sites no
longer make each other appear hot, which is needed for future type
specialization. The current benchmark shows roughly a 7–11% improvement for
the repeated direct-method-call workload, depending on the threshold.

Next steps are per-site inline caches, numeric type-specialized opcodes, and
runtime guards with fallback to the generic interpreter.
