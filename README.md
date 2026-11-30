# CloX

This project adds runtime and compile-time optimizations to CloX, a bytecode
interpreter for Lox. It also explores an LLVM-based JIT for hot numeric loops.

## Project overview

### What is CloX?

CloX compiles Lox source code into bytecode, then runs that bytecode in a
virtual machine. Our work aims to make this process faster while keeping the
same program behavior.

For more detail, see the [project presentation](PRESENTATION.md).

## Project work

This diagram shows the main steps in the project:

```mermaid
flowchart LR
    A[Monomorphic property cache] --> B[Four-entry polymorphic cache]
    B --> C[Fast direct method calls]
    C --> D[Per-bytecode-site profiling]
    D --> E[Compile-time constant folding]
    E --> F[Guarded numeric specialization]
    F --> G[Hot loop detection]
    G --> H[LLVM ORC native JIT]
    H --> I[Host-specific code generation]
    I --> J[AVX and FMA kernels]
    J --> K[Matrix multiplication JIT]
```

### Runtime and compile-time optimizations

- The property cache grew from one entry to four entries. It can remember
  property results for more than one class.
- Hot direct method calls reuse a cached method and avoid creating a temporary
  bound method.
- The VM counts executions for each bytecode location. This helps it find hot
  code.
- The compiler folds safe constant expressions before the program runs.
- The VM uses guarded numeric instructions for code that usually works with
  numbers. It returns to the normal instruction if a guard fails.

The VM keeps a safe interpreter path. If an optimization cannot handle the
code or its assumptions are wrong, execution continues in the interpreter.

### LLVM native JIT

The VM counts backward loop edges. When a loop becomes hot, the JIT tries to
compile a restricted numeric loop with LLVM. LLVM ORC LLJIT generates the
machine code for supported loops. Other code stays in the interpreter.

The current JIT does not compile the whole language. Strings, objects,
closures, arbitrary calls, and dynamic property access still use the
interpreter.

The JIT uses the host target, CPU features, and data layout when it builds
machine code. It also runs LLVM's `O3` optimization pipeline.

## Benchmark results

### VM optimization benchmark

The benchmark runs the same workload with different settings. Each sample
uses a fresh VM. Times are from one run and may change with the machine and
system load.

| Configuration | Constant folding | Method cache | Numeric specialization |
| --- | --- | --- | --- |
| `off` | Off | Off | Off |
| `cache` | On | On | Off |
| `types` | On | Off | On |
| `all` | On | On | On |

| Configuration | Mean time | Speedup against all off |
| --- | ---: | ---: |
| All optimizations off | 97.602 ms | 0.00% |
| Method cache only | 92.728 ms | 4.99% |
| Numeric specialization only | 86.244 ms | 11.64% |
| All optimizations on | 86.886 ms | 10.98% |

The best result in this workload was about 11% faster than the version with
all optimizations off. Numeric specialization helped most because the
workload has a large numeric loop.

### Native JIT benchmark

Build and run the warmed JIT benchmark:

```bash
make MODE=release jit-bench
./build/release/jit_bench --filter=JIT.*
```

| Configuration | Mean time |
| --- | ---: |
| `JIT.Baseline` | 516.535 ms |
| `JIT.AdaptiveInterpreter` | 476.587 ms |
| `JIT.NativeLoop` | 554.588 ms |

The adaptive interpreter was about 7.7% faster than the baseline in this run.
The early native loop was slower than both. This is a baseline for more work,
not a speedup claim.

### Vector and matrix benchmarks

The vector benchmark compares scalar code with LLVM code that uses the host
vector features. These results came from a machine with AVX-512.

| Vector addition kernel | Mean time |
| --- | ---: |
| `Vector.ScalarC` | 36.482 ms |
| `Vector.LLVMScalar` | 36.938 ms |
| `Vector.LLVMHostVector` | 45.467 ms |

The vector kernel was slower for vector addition. This workload moves a lot
of data and does little work for each value.

| FMA kernel | Mean time |
| --- | ---: |
| `FMA.ScalarC` | 111.144 ms |
| `FMA.LLVMScalar` | 114.105 ms |
| `FMA.LLVMHostVector` | 51.511 ms |

The AVX-512 kernel was about 54% faster for this compute-heavy FMA workload.
The result shows that vector code can help some workloads, but not all.

The matrix benchmark checks every output before timing a 128x128 matrix:

| Matrix kernel | Mean time |
| --- | ---: |
| `Matrix.ScalarC` | 186.410 us |
| `Matrix.LLVMJIT` | 147.730 us |

The LLVM JIT kernel was about 20.8% faster than scalar C in this run.

## Build and run

### Build

Install LLVM development files and tools:

```bash
sudo dnf install llvm llvm-devel clang
```

Build CloX:

```bash
make MODE=release
```

`llvm-config` supplies the include and library flags used by the Makefile.
LLVM is a system dependency. It is not included in this repository.

### Run a Lox program

```bash
./build/release/clox path/to/program.lox
```

### Run vector and matrix benchmarks

```bash
make MODE=release jit-vector-bench
./build/release/jit_vector_bench --filter=FMA.*
./build/release/jit_vector_bench --filter=Matrix.*
```

## Tests

```bash
make MODE=debug test
make MODE=release build
```
