# Runtime Optimization of the CloX Virtual Machine

## 1. Project overview

CloX is a bytecode-based virtual machine for the Lox programming language.
The compiler translates source code into bytecode, and a stack-based
interpreter executes that bytecode.

The original interpreter performed dynamic work repeatedly:

- Global names were looked up through a hash table.
- Object methods were searched in class method tables.
- Arithmetic instructions checked operand types every time.
- Every instruction passed through the interpreter dispatch loop.

The goal of this work is to identify frequently executed operations and
specialize them while preserving the normal generic behavior when assumptions
are no longer valid.

## 2. Optimization terminology

### Hot path

A hot path is a bytecode instruction or region that executes many times. It is
worth optimizing because a small saving repeated thousands or millions of times
can produce a measurable speedup.

### Inline cache

An inline cache remembers the result of a dynamic lookup at a particular
bytecode site.

For a method call:

```lox
counter.value();
```

the lookup is conceptually:

```text
receiver class + method name -> method function
```

The cache does not store arguments or return values. Arguments may change on
every call, and the return value may depend on mutable program state. The
current receiver and arguments remain on the VM stack and are passed to the
cached method normally.

### Polymorphic cache

A polymorphic cache stores several class-to-method mappings for one lookup
site:

```text
CounterA + "value" -> CounterA.value
CounterB + "value" -> CounterB.value
CounterC + "value" -> CounterC.value
```

The current cache supports up to four entries. This avoids repeating the class
method-table search when a call site sees a small number of different classes.

This is different from memoization. Memoization stores:

```text
function arguments -> previous return value
```

Memoization is unsafe for arbitrary Lox functions because functions may mutate
globals, modify objects, print, allocate, or depend on external state.

## 3. Work completed

### 3.1 Monomorphic to polymorphic method caching

The original cache remembered one lookup. It was extended to hold multiple
entries, allowing the same property or method site to handle several receiver
classes.

The cache stores:

```text
class
property/method name
resolved method
validity state
```

Cache entries are marked during garbage collection because they contain
references to VM objects.

### 3.2 Hot direct method invocation

There are two different Lox expressions:

```lox
counter.value
counter.value();
```

The first extracts a method as a value. The VM creates a bound-method object
containing the receiver and method so that this remains valid:

```lox
var f = counter.value;
f();
```

The second directly invokes the method. It does not need a temporary
bound-method object. The hot invocation path reuses the cached method and calls
it directly.

This removes repeated class method-table lookup and avoids bound-method
allocation for direct calls.

### 3.3 Per-function and per-bytecode-site profiling

The first hotness implementation counted by opcode type globally. Therefore,
all `OP_INVOKE` instructions contributed to one counter.

The VM now stores execution counters beside each bytecode offset in each
function's `Chunk`:

```text
function A, offset 12 -> execution count
function A, offset 25 -> execution count
function B, offset 12 -> execution count
```

This is required for reliable specialization. One `OP_ADD` may always receive
numbers while another `OP_ADD` may receive strings; they must not share runtime
feedback.

### 3.4 Compile-time constant folding

The compiler evaluates safe numeric literal expressions before runtime:

```lox
2 + 3 * 4
```

can be emitted as one constant rather than several constant loads and
arithmetic instructions.

Numeric arithmetic and comparisons are folded. Expressions involving variables,
function calls, property accesses, assignments, or other side effects are not
folded.

This is compile-time optimization. It is different from runtime type
specialization, which uses behavior observed while the program executes.

### 3.5 Runtime type feedback and numeric specialization

At each arithmetic/comparison bytecode site, the VM records whether the left and right
operands are numbers.

When a site becomes hot and consistently observes numeric operands, the
instruction is quickened:

```text
OP_ADD -> OP_ADD_NUMBER
```

Specialized handlers such as `OP_ADD_NUMBER`, `OP_SUBTRACT_NUMBER`,
`OP_MULTIPLY_NUMBER`, `OP_DIVIDE_NUMBER`, and numeric comparison handlers
perform the operation directly. Each still has a guard. If a later execution
receives a non-number, the VM restores the corresponding generic operation
instead of producing an incorrect result.

This is speculative optimization:

```text
observe a stable pattern
assume the pattern is common
use a faster implementation
fall back if the assumption fails
```

### 3.6 Benchmarking infrastructure

Benchmarks compare identical workloads with optimizations enabled and disabled.
Each sample uses a fresh VM and the benchmark framework reports repeated
samples and confidence intervals.

The `make compare` target builds and runs four configurations:

| Configuration | Constant folding | Method cache | Numeric specialization |
|---|---:|---:|---:|
| `off` | Off | Off | Off |
| `cache` | On | On | Off |
| `types` | On | Off | On |
| `all` | On | On | On |

Run it with:

```bash
make compare
```

## 4. Current performance result

Representative result from the combined workload:

| Configuration | Mean time | Speedup versus `off` |
|---|---:|---:|
| All optimizations off | 97.602 ms | 0.00% |
| Method cache only | 92.728 ms | 4.99% |
| Numeric specialization only | 86.244 ms | 11.64% |
| All optimizations on | 86.886 ms | 10.98% |

The exact values vary with processor load, compiler settings, and system
environment. The comparison is useful because every configuration executes the
same source workload.

The results show that the current numeric workload benefits more from numeric
specialization than from method caching. This is expected: the workload
performs a large numeric loop, so arithmetic operations dominate execution.
Method-cache benefits become more visible in method-heavy workloads.

The measurements should not be interpreted as universal VM speedups. They are
workload-specific results, and larger benchmark coverage is still needed.

## 5. Current limitations

1. The method cache has a small fixed capacity and uses simple replacement.
2. Cache invalidation currently clears more metadata than necessary when class
   methods or inheritance change.
3. Runtime statistics do not yet report cache hits, misses, or specialization
   fallbacks separately.
4. Only `OP_ADD` currently has a numeric specialized opcode.
5. The interpreter still performs stack operations and dispatches bytecode.
6. Constant propagation through mutable locals, globals, objects, and calls is
   not implemented.
7. There is no native machine-code JIT yet.
8. A complete JIT would require deoptimization and garbage-collector
   safepoints.

## 6. Recommended future work

### Immediate work

1. Add benchmark counters for:
   - Generic lookups.
   - Inline-cache hits.
   - Inline-cache misses.
   - Numeric specialization activations.
   - Numeric fallback/de-specialization events.
2. Add specialized numeric operations:
   - `OP_SUBTRACT_NUMBER`
   - `OP_MULTIPLY_NUMBER`
   - `OP_DIVIDE_NUMBER`
   - Numeric comparison operations.
3. Add tests where a hot operation changes from numbers to strings or invalid
   operands.
4. Update compiler bytecode snapshot tests to explicitly document folded
   bytecode.

### Interpreter-level optimization

1. Improve cache invalidation so only affected sites are invalidated.
2. Add monomorphic, polymorphic, and megamorphic cache states.
3. Add superinstructions for common sequences such as:

   ```text
   GET_LOCAL + GET_LOCAL + ADD
   GET_PROPERTY + CALL
   ```

4. Cache direct native-function calls.
5. Inline small, non-recursive functions.

### Hot bytecode generation

After profiling and type feedback are reliable, compile hot basic blocks into
specialized bytecode copies. Begin with straight-line code and simple numeric
loops. Avoid complex control flow, closures, and calls in the first version.

Possible optimizations include:

- Loop-invariant code motion.
- Constant propagation for proven immutable values.
- Branch-path specialization.
- Strength reduction.
- Direct-call specialization.

### Native JIT

A later native JIT could compile hot bytecode to machine code. It would require:

1. Native code generation using a custom emitter, LLVM, Cranelift, or another
   backend.
2. Guards for receiver classes and operand types.
3. Deoptimization when a guard fails.
4. Code invalidation when classes, methods, or globals change.
5. Unboxed numeric values and register allocation.
6. Garbage-collector safepoints and maps for object references.
7. On-stack replacement for entering optimized code from an already-running
   interpreter loop.

## 7. Conclusion

The project has progressed from a generic bytecode interpreter toward a
profile-guided optimizing VM:

```text
generic bytecode
    -> profiling per function and bytecode site
    -> polymorphic method caching
    -> compile-time constant folding
    -> runtime type feedback
    -> guarded numeric bytecode specialization
```

The current implementation demonstrates the main foundation of a dynamic
language optimizer: observe runtime behavior, specialize common cases, and
retain a correct generic fallback. The next major step is to improve feedback
quality and measurement before moving from specialized interpreter bytecode to
hot-region generation and eventually native machine code.
