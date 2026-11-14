# CloX

CloX is a C implementation of the Lox bytecode interpreter with adaptive VM
optimizations and an experimental LLVM-backed native JIT.

## Build

Install LLVM development files and tools:

```bash
sudo dnf install llvm llvm-devel clang
```

Then build:

```bash
make MODE=release
```

`llvm-config` supplies the include and library flags used by the Makefile.
LLVM is a system dependency; it is not vendored in this repository.

## Run a Lox program

```bash
./build/release/clox path/to/program.lox
```

## Current JIT support

CloX initially interprets all bytecode. It counts backward loop edges and,
after a loop becomes hot, asks LLVM ORC LLJIT to generate native machine code.
The current prototype compiles only a restricted numeric local-loop shape:

```lox
fun hotLoop() {
  var i = 0;
  var sum = 0;
  while (i < 20000000) {
    sum = sum + i;
    i = i + 1;
  }
  return sum;
}
```

Unsupported bytecode remains in the interpreter. The JIT does not yet cover
the whole language: strings, objects, closures, arbitrary calls, dynamic
property access, and general deoptimization are not compiled natively.

## Run the JIT benchmark

Build and run the interpreter-versus-native-loop comparison:

```bash
make MODE=release jit-bench
```

Or run the built benchmark directly:

```bash
./build/release/jit_bench --filter=JIT.*
```

The output contains three workloads:

- `JIT.Baseline`: caches, numeric specialization, and native JIT disabled
- `JIT.AdaptiveInterpreter`: existing runtime optimizations enabled, native JIT disabled
- `JIT.NativeLoop`: existing runtime optimizations and LLVM native compilation enabled

The benchmark compiles and warms the function before timed samples. The
workload then invokes the same hot loop repeatedly, so the reported native
result measures warmed execution rather than LLVM initialization and first
compilation. This is a comparison of the current prototype; it is not yet a
full-language or production-quality JIT benchmark.

The JIT now configures LLVM with the detected host target, CPU features, native
data layout, and an `O3` pass pipeline before handing modules to ORC. This keeps
bytecode recognition and VM fallback independent from target-specific code
generation, so later machine-dependent optimizations can be added at the LLVM
backend boundary. On the current benchmark, the prototype is still slower than
the adaptive interpreter; this is an investigation baseline, not a claimed
speedup.

## AVX benchmark

The vector benchmark compares no-AVX scalar code with an LLVM kernel compiled
for the host. On the AVX-512 machine used for testing, the memory-bound add
workload was slower with 512-bit vectors (45.5 ms versus 37.0 ms for the
scalar controls). The compute-bound FMA workload was faster: 51.5 ms with the
AVX-512 kernel versus 111.1 ms for LLVM scalar and 114.1 ms for scalar C.

Run it with:

```bash
make MODE=release jit-vector-bench
./build/release/jit_vector_bench --filter=FMA.*
```

## Tests

```bash
make MODE=debug test
make MODE=release build
```

## Matrix multiplication benchmark

The runtime JIT also includes a 128x128 matrix-multiplication benchmark. In
one run, the LLVM kernel took 147.730 us compared with 186.410 us for the
scalar C version, an improvement of about 20.8%.

```bash
./build/release/jit_vector_bench --filter=Matrix.*
```
