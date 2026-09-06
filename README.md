# Polymorphic Caching in CloX VM

**Authors:** Vishesh Srivastava 112301037, Zeeshan Mohammed Rangrej

## What is Polymorphic Caching?

Polymorphic caching is an optimization technique used in virtual machines and dynamic language runtimes to speed up method/property lookups. When a program accesses a property (e.g., `obj.x`), the VM normally has to walk the class's method table to find the property — a relatively expensive hash-table lookup.

A **monomorphic cache** stores the result of one such lookup (one class + one property name → value). If the next access is for the same class and same property, the cached result is returned immediately. However, if a second class appears, the cache misses and falls back to a table lookup.

**Polymorphic caching** extends this by caching **multiple** (class, property name) → value entries simultaneously. Instead of just one entry, the VM maintains a small cache (typically 4 entries). When accessing a property:

1. The VM checks all cache entries for a matching (class, name) pair — **cache hit** if found.
2. If no match is found, it does a full table lookup and adds the result to the cache.
3. If the cache is full, it replaces the oldest entry (round-robin replacement).

This means the VM can efficiently handle code that accesses the same property on instances of **multiple different classes**, without repeatedly doing expensive table lookups.

## What We Did

1. **Replaced the monomorphic cache with a polymorphic cache** in the VM. The original `MonomorphicCache` struct (single `klass`/`name`/`value`/`valid` entry) was replaced with a `PolymorphicCache` containing an array of 4 `CacheEntry` structs and a `count` field.

2. **Added helper functions** `propertyCacheFind()` and `propertyCacheUpdate()` in `vm.c` to manage the multi-entry cache:
   - `propertyCacheFind()`: Linear search through all valid cache entries for a matching (klass, name) pair.
   - `propertyCacheUpdate()`: Updates an existing entry or adds a new one (round-robin when full).

3. **Updated `OP_GET_PROPERTY` and `OP_SET_PROPERTY`** bytecode handlers to use the polymorphic cache instead of the single-entry monomorphic cache.

4. **Added test cases** in `vm_test.c` verifying:
   - **PolyCache/0**: Property access on multiple instances of the same class (cache hits).
   - **PolyCache/1**: Property access on instances of two different classes with the same property name (polymorphic cache handling).

## Files Changed

| File | Change |
|------|--------|
| `src/vm.h` | Replaced `MonomorphicCache` with `PolymorphicCache` (array of 4 `CacheEntry` + `count`) |
| `src/vm.c` | Added `propertyCacheFind()` and `propertyCacheUpdate()` helpers; updated `OP_GET_PROPERTY` and `OP_SET_PROPERTY` to use polymorphic cache; updated `initVM` initialization |
| `src/vm_test.c` | Added `PolyCache` test cases (2 test cases) |
| `README.md` | This file |

## How to Build and Test

### Build everything (debug mode):
```bash
make
```

### Run all tests:
```bash
make test
```

### Run just the VM tests:
```bash
./build/debug/vm_test
```

### Run a specific test (e.g., polymorphic cache tests):
```bash
./build/debug/vm_test PolyCache
```

### Build in release mode for performance:
```bash
make MODE=release
```

### Clean all build artifacts:
```bash
make cleanall
```

### Run the CloX interpreter:
```bash
./build/debug/clox < script.lox
```

### Check code formatting:
```bash
make checkformat
```
