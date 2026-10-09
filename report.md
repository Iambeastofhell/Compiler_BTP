---
title: "Making the CloX Virtual Machine Faster"
subtitle: "Progress Report: Runtime Optimizations and Plan for Compiler Optimizations"
author:
  - "Vishesh Srivastava (112301037)"
  - "Zeeshan Mohammed Rangrej (112301040)"
date: "October 2026"
geometry: margin=2.5cm
fontsize: 11pt
---

# 1. Introduction

This report explains what we have done so far in our project, and what we plan to do next.

Our project is about making an existing interpreter run faster. The interpreter is called **clox**. We did not write clox from scratch. We started with a working clox and added **optimizations** to it. An optimization is a change that makes a program run faster (or use less memory) without changing what the program does.

The most important rule of our project is this: **the optimized version must always give the same answer as the original version.** Being fast is not useful if the answer is wrong.

# 2. What is clox?

## 2.1 The Lox language

Lox is a small programming language built for educational purposes. It has:

- numbers, strings, booleans and `nil`
- variables, `if`, `while` and `for`
- functions and closures
- classes, methods and inheritance

Here is a small Lox program:

```lox
class Counter {
    init(){ 
        this.n = 0; 
    }
    inc(){ 
        this.n = this.n + 1; 
    }
    value(){ 
        return this.n; 
    }
}

    var c = Counter();

    for (var i = 0; i < 5; i = i + 1) {
        c.inc();
    }

    print c.value();   // prints 5
```

Lox is a **dynamic language**. This means the type of a value is only known when the program runs. The expression `a + b` could add two numbers, or join two strings, depending on what `a` and `b` are at that moment. This is flexible, but it makes things slow, because the interpreter must check types again and again. This is the main reason there is room to optimize.

## 2.2 How clox works

clox is a **bytecode virtual machine** (VM). It works in two steps:

1. **The compiler** reads the Lox source code and turns it into **bytecode**. Bytecode is a list of small, simple instructions like `OP_CONSTANT`, `OP_ADD` and `OP_GET_LOCAL`.
2. **The VM** runs the bytecode, one instruction at a time, in a loop. It is a **stack machine**: instructions take values from a stack and put results back on the stack.

For example, `2 + 3` becomes roughly:

```text
OP_CONSTANT 2    // push 2
OP_CONSTANT 3    // push 3
OP_ADD           // pop both, push 5
```

The part of the VM that picks the next instruction and runs it is called the **dispatch loop**. Everything the program does goes through this loop, so even a small saving inside it can matter a lot.

## 2.3 Why the original clox is slow in some places

The original interpreter does a lot of repeated work:

- To find a method like `value` on an object, it searches the class's method table **every time**.
- To add two numbers, it checks the types of both values **every time**, even if they were numbers the last million times.
- Every `counter.value()` call creates a temporary "bound method" object, which needs memory.
- Every instruction goes through the dispatch loop.

Our work removes some of this repeated work.

# 3. Basic terms used in this report

**Hot path.** A part of the code that runs many times. If we make a hot path a little faster, the whole program gets faster, because that small saving is repeated millions of times.

**Inline cache.** A small memory placed at one spot in the bytecode. It remembers the result of an expensive lookup, so next time we skip the lookup. For example, it can remember "for class `Counter`, the method `value` is *this function*". The cache does **not** store arguments or return values, because those can be different every time.

**Monomorphic and polymorphic cache.** A monomorphic cache remembers one answer. Think of one sticky note. A polymorphic cache remembers several answers, like a small notebook. Ours remembers up to 4.

**Memoization.** Saving the *return value* of a function for given arguments. We do **not** do this. It is unsafe in Lox because a function can print something, change a global variable, or change an object. Skipping the call would skip those effects.

**Constant folding.** Calculating things at compile time. `2 + 3 * 4` becomes just `14` before the program even runs.

**Type specialization.** If an `OP_ADD` has only seen numbers many times, we replace it with a faster `OP_ADD_NUMBER` that assumes numbers.

**Guard and fallback.** A specialized instruction keeps a quick check (the guard). If the assumption turns out wrong (for example, a string shows up), the VM goes back to the normal, slower, always-correct instruction (the fallback).

# 4. What we have done so far

We worked on six things. Most of them work at **runtime**. 

## 4.1 From one-entry cache to a four-entry cache

First, we added a **monomorphic cache** for property access like `obj.x`. It remembered one `(class, name)` answer. This was fast when the same kind of object was used again and again. But if the same line of code saw objects of two different classes, the cache kept being overwritten, and it helped much less.

So we upgraded it to a **polymorphic cache** with up to 4 entries. Each entry stores:

- the class
- the property or method name
- the answer that was found
- whether the entry is valid

How it works on every property access:

1. Look through the entries for a matching `(class, name)`.
2. If found (a **hit**), use the saved answer. No table search.
3. If not found (a **miss**), do the normal lookup and save the result.
4. If all 4 entries are full, replace one using round-robin (take turns).

We added tests for two cases: the same class with many objects, and different classes with the same property name.

## 4.2 Faster direct method calls

In Lox, there are two different things that look alike:

```lox
counter.value      // gets the method as a value
counter.value();   // calls the method right away
```

The first one must create a **bound method** object, so that this works later:

```lox
var f = counter.value;
f();
```

But the second one does not need that object at all. It only needs to find the method and call it. We made the VM handle direct calls separately. After a call site becomes hot, the VM:

- reuses the cached method (no search in the class table)
- does **not** allocate a bound method object

This saves both time (no lookup) and memory (no extra object).

## 4.3 Counting how often code runs, per bytecode site

To know what is "hot", the VM counts how many times each instruction runs.

At first, we kept **one global counter for each opcode type**. That was a problem: all `OP_INVOKE` instructions in the whole program added to the same counter. A call that ran once looked as hot as a call in a big loop.

We changed it. Now every function keeps a counter for **every bytecode offset**:

```text
function A, offset 12 -> 5000 times
function A, offset 25 -> 3 times
function B, offset 12 -> 800000 times
```

This matters a lot for specialization. One `OP_ADD` may always get numbers, while a different `OP_ADD` somewhere else always gets strings. They must not share their information.

## 4.4 Compile-time constant folding

The compiler now computes safe constant expressions itself. For example:

```lox
var x = 2 + 3 * 4;
```

used to produce several constant loads and arithmetic instructions. Now it produces one constant, `14`.

We fold number arithmetic and comparisons. We **do not** fold anything with variables, function calls, property access, assignment, or any other possible side effect.

This is different from type specialization. Folding happens **before** the program runs, using only what is written in the code. Specialization happens **while** the program runs, using what the VM has seen.

## 4.5 Runtime type feedback and numeric specialization

At every arithmetic or comparison instruction, the VM records whether its operands were numbers.

When an instruction becomes hot and has only ever seen numbers, we **quicken** it, that is, we rewrite it in place:

```text
OP_ADD  ->  OP_ADD_NUMBER
```

`OP_ADD_NUMBER` does the addition directly, without checking for strings and other types first. It still has a guard. If a non-number ever arrives, the VM puts the normal `OP_ADD` back and the program continues correctly.

This is called **speculative optimization**. The idea in four steps:

```text
watch what usually happens
guess it will keep happening
use a faster version for that case
go back to the safe version if the guess is wrong
```

## 4.6 Benchmark setup

To make sure our claims are real, we built a benchmark system. Each benchmark:

- runs the **same** Lox program with different optimizations switched on or off
- uses a **fresh VM** for each sample
- repeats many times and reports a mean and a confidence interval

One command, `make compare`, builds and runs four configurations:

| Configuration | Constant folding | Method cache | Numeric specialization |
|---|:---:|:---:|:---:|
| `off` | Off | Off | Off |
| `cache` | On | On | Off |
| `types` | On | Off | On |
| `all` | On | On | On |

# 5. Results

This is a typical result from our combined benchmark. The workload has a large numeric loop and some method calls.

| Configuration | Mean time | Speedup vs `off` |
|---|---:|---:|
| All optimizations off | 97.602 ms | 0.00% |
| Method cache only | 92.728 ms | 4.99% |
| Numeric specialization only | 86.244 ms | 11.64% |
| All optimizations on | 86.886 ms | 10.98% |

What we learn from this:

- Every optimization made the program faster, with about **11%** as the best result.
- Numeric specialization helped most. That is expected, because this benchmark spends most of its time doing arithmetic inside a loop.
- The method cache helps more in programs with many method calls. We plan to add benchmarks for that.
- For the repeated direct method call workload alone, we measured about a **7 to 11%** improvement, depending on the hotness threshold.

The exact numbers change a little from run to run, because they depend on the machine and what else it is doing. These results are for **our** benchmarks. They are not a promise of the same speedup for every Lox program.

All existing tests continue to pass after our changes.

# 6. Plan for the second half of our BTP 

Up to now, almost all of our work was in the **runtime** (the VM). In the next 6 weeks, we will work on the **compiler side**.

The idea is to add an **optimizer pass** that works on the bytecode produced by the compiler:

```text
source code -> compiler -> bytecode -> NEW OPTIMIZER -> better bytecode -> VM
```

We use a separate pass because the clox compiler works in a single pass and has no syntax tree. After the whole function is compiled, an optimizer pass can look at all of it and make better decisions. The compiler optimizer will be switchable with flags `-O0`, `-O1` and `-O2`, so we can always compare with the original behavior.

| Week | Work | What we can show |
|---|---|---|
| 1 | Optimizer framework, bytecode dump, and **peephole optimizations** (replace small instruction patterns with better ones, such as removing a constant that is pushed and then immediately popped) | Before/after bytecode |
| 2 | More **constant folding**, removing **dead code** (code that can never run), removing branches with constant conditions like `if (false)`, **jump threading**, and a **control flow graph** | Smaller bytecode |
| 3 | **Loop optimizations**: a better `for` loop layout, `while` loop rotation, loop detection, and moving unchanging values out of loops | Fewer jumps per iteration |
| 4 | Combine compiler and runtime optimizations, more benchmarks, correctness testing, report and demo | Final results table |

## 6.1 The main loop idea

Right now, clox compiles a `for` loop in an awkward way. This is because a single-pass compiler has to write the increment (the `i = i + 1` part) before the body. As a result, every loop iteration does **two backward jumps**. We will move the increment to after the body. Then each iteration needs only **one** jump. We will count the instructions to prove the saving.

## 6.2 How we will make sure it is correct

- Every optimization gets a test where it applies and a test where it must not apply.
- We run the whole test suite at every optimization level.
- We run every test program with and without the optimizer, and check the outputs match exactly.

## 6.3 Things we will not do

Some optimizations that work in static languages are **unsafe** in Lox. For example, changing `x * 2` into `x + x` is wrong if `x` is a string. `+` joins strings, but `*` on a string is an error. We keep such changes out of the compiler, or we only use them behind a type check at runtime.

We are also not building a native machine-code JIT in this project. It needs much more work, such as deoptimization and garbage collector support. We list it as future work.

# 7. Conclusion

We started with a normal bytecode interpreter that repeats the same work again and again. We added:

- a method cache with four entries
- a faster path for direct method calls
- per-site hotness counters
- compile-time constant folding
- runtime type feedback with guarded numeric specialization
- a benchmark system to measure it all

Together these give about an **11%** speedup on our numeric benchmark, and the VM keeps the same behavior as before. The general approach is the same one real dynamic language engines use: watch what the program does, make the common case fast, and keep a safe fallback.

In the next four weeks we will add a bytecode optimizer with loop optimizations, which works at compile time. Together, the compiler and the runtime work will give us a more complete optimizing VM.

# 8. Quick commands

```bash
make                       # build
make test                  # run all tests
make compare               # run the benchmark with all 4 configurations
make MODE=release          # release build
make checkformat           # check code format
./build/debug/clox file.lox
```

# Appendix: To generate the PDF with pandoc

```bash
pandoc report.md -o report.pdf --pdf-engine=xelatex
```

If you do not have LaTeX installed, you can make a Word file instead:

```bash
pandoc report.md -o report.docx
```
