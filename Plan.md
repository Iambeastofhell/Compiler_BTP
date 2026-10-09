# 4 Week Plan - CloX Compiler Optimizations

## The big idea

So far we made the **runtime** faster (caches, specialized opcodes). For the next 4 weeks we will work on the **compiler side**. We will add a proper **optimizer** that takes the bytecode the compiler produces and makes it smaller and faster *before* the program even runs.

This is how real compilers work, so it is a good story for the presentation:

```text
source code
   -> compiler (single pass, already exists)
   -> bytecode
   -> NEW: optimizer (several passes)
   -> better bytecode
   -> VM (with our runtime caches and specialization)
```

The runtime work we already did and this new compiler work add up. One makes the code the VM gets better. The other makes the VM run that code better.

### Why a separate optimizer pass?

clox compiles in a single pass. It has no syntax tree, so it cannot look ahead or look back at the code easily. If we add a pass that works on the finished bytecode, we can look at the whole function and make good decisions. This is a design decision we can explain to the professor.

### What we will be able to show

1. **Before / after bytecode dump** of the same Lox program (shorter, fewer jumps).
2. **Numbers**: how many instructions were removed, how many bytes saved, how many jumps removed per loop iteration.
3. **Benchmarks** with each optimization level (`-O0`, `-O1`, `-O2`).
4. **Proof it is correct**: the full test suite passes at every optimization level, and a script checks that output is identical with and without the optimizer.

---

## Week 1 - Build the optimizer framework + peephole optimizations (Oct 12 - Oct 18)

**Goal:** Have a working optimizer pass with the first real optimizations.

### 1. The framework (days 1-3)

Add `src/optimizer.c` and `src/optimizer.h`.

The hard part of optimizing bytecode is that jumps use byte offsets. If you delete one instruction, every jump over it breaks. So the framework does this:

1. **Decode** the chunk into a list of instructions. Jump targets become *labels* instead of raw offsets.
2. Run the passes on this list.
3. **Re-encode** back into a normal chunk. Jump offsets are recalculated.
4. Rebuild the line-number table so error messages still show the right line. Also resize the per-offset counters we added for hotness profiling.

Also add:

- A command line flag: `-O0` (no optimizer), `-O1` (basic), `-O2` (everything).
- A `--dump-bytecode` flag that prints the code after the optimizer. This is our main demo tool.
- An optimizer stats struct (instructions before/after, bytes before/after, per-pass counts).

### 2. Peephole optimizations (days 4-7)

A peephole pass looks at a small window of 2-3 instructions and replaces patterns with something better. Examples:

| Pattern | Replace with | Why it is safe |
|---|---|---|
| `OP_CONSTANT` then `OP_POP` | nothing | value is thrown away |
| `OP_NIL` / `OP_TRUE` / `OP_FALSE` then `OP_POP` | nothing | same reason |
| `OP_NOT` `OP_NOT` | nothing only when value is already a bool (e.g. after a comparison) | `!!x` on non-bool gives a bool, so we must be careful |
| `OP_NOT` then `OP_EQUAL` | `OP_NOT_EQUAL` (new opcode) | fewer instructions |
| `OP_LESS` then `OP_NOT` | `OP_GREATER_EQUAL` (new opcode) only for numbers, so we leave NaN rules alone | needs a note on NaN |
| `OP_GET_LOCAL x` then `OP_SET_LOCAL x` | handled with care | skip if unsure |

We only add a pattern if we can explain why it never changes program behavior.

### Done when

- Unoptimized and optimized bytecode both run all existing tests
- `--dump-bytecode` shows the removed instructions
- At least 5 peephole patterns work, each with its own test

---

## Week 2 - Constant folding++, dead code elimination, jump threading (Oct 19 - Oct 25)

**Goal:** Use the framework to do the classic "cleanup" optimizations.

### 1. Extend constant folding (we already fold numbers)

Add:

- Unary minus: `-5` becomes one constant
- Boolean logic with constants: `!true`, `true and false`, `nil or 3`
- Comparisons and equality between constants: `3 == 3`
- String concatenation of two literals: `"ab" + "cd"` becomes `"abcd"`
- Short-circuit with constants: `false and f()` never calls `f()`

### 2. Constant-condition branches

```lox
if (true)  { a(); } else { b(); }   // keep only a()
if (false) { a(); } else { b(); }   // keep only b()
while (false) { ... }               // remove the whole loop
```

The compiler currently emits the condition, a jump and a pop for these. After folding, the optimizer sees the condition is a known constant and removes the branch that can never run.

### 3. Dead code elimination

Remove code that can never execute:

- anything after a `return` in the same block
- the bodies of removed branches (from step 2)
- jumps that go to the very next instruction

This needs a small **control flow graph (CFG)**: split the function into *basic blocks* (straight-line pieces) and connect them with edges. Then mark which blocks are reachable from the start and delete the rest. The CFG is also needed for Week 3, so building it here is not wasted effort.

### 4. Jump threading

If a jump goes to another jump, go straight to the final target:

```text
OP_JUMP  L1        becomes     OP_JUMP  L2
...
L1: OP_JUMP L2
```

This often happens with nested `if` / `and` / `or` and loops with `break`-like patterns.

### Done when

- We can show a Lox file with obvious dead code and the bytecode dump has none of it
- CFG can be printed (`--dump-cfg`) as a simple text list of blocks, which is nice for the slides
- All tests pass at `-O1` and `-O2`

---

## Week 3 - Loop optimizations (Oct 26 - Nov 1)

**Goal:** This is the main feature for the professor. Loops are where programs spend most of their time, so loop work gives the biggest and most visible gains.

### 1. For-loop layout optimization (the best one for the demo)

Right now clox compiles `for (init; cond; incr) body` in a strange way, because the compiler is single-pass and has to emit the increment *before* the body in the bytecode. The result, on each iteration:

```text
cond -> jump over increment -> body -> LOOP back to increment
     -> increment -> LOOP back to cond
```

That is **two backward jumps** every iteration. We change the layout so the increment is placed right after the body:

```text
cond -> body -> increment -> LOOP back to cond
```

Now it is **one jump** per iteration, and the extra forward jump is gone. We will count instructions executed per iteration before and after, and put this in a small table in the report.

### 2. While-loop rotation (loop inversion)

Turn:

```text
top: cond; JUMP_IF_FALSE exit; POP; body; LOOP top
```

into a guarded "do-while" shape where the condition check is at the bottom, so the loop needs only one conditional jump per iteration instead of a conditional jump plus an unconditional jump back.

### 3. Loop detection with the CFG

Using the CFG from Week 2, find loops by looking for **back edges** (every `OP_LOOP` is one). For each loop we compute:

- which blocks are inside it
- which local variables are written inside it
- whether it contains any call (calls can change anything)

This information is used by the next two optimizations, and we can print it with `--dump-loops` for the demo.

### 4. Loop-invariant constant hoisting

If a value is calculated inside a loop but never changes (for example, a constant expression or a global/native function lookup that cannot change in the loop), calculate it once before the loop.

We must be careful here. In a dynamic language, `a + b` can throw an error if `a` is a string and `b` is a number. If we hoist it out of a loop that runs zero times, we create an error that would never have happened. So we **only hoist things that cannot fail and cannot change** (constants, and local reads of variables that are not written in the loop and not captured by a closure). This is a nice point to explain to the professor, because it shows we understand *why* optimizing a dynamic language is harder than C.

### 5. Small loop unrolling (stretch goal)

For loops with a constant small count, like:

```lox
for (var i = 0; i < 4; i = i + 1) { sum = sum + i; }
```

copy the body 4 times and remove the loop check. Only do this when the bound is a literal and the body is small. This one is optional. If Week 3 goes well, we do it. If not, we mention it as future work.

### Done when

- Dumps show for-loops and while-loops with fewer jumps
- A benchmark with nested loops shows a measurable gain
- Tests with `break`-like control flow, nested loops, closures capturing the loop variable, and zero-iteration loops all give the same output as `-O0`

> The closure case is important. In Lox, a `for` loop variable captured by a closure has special behavior. We have a test for it, and we must make sure the layout change does not break it.

---

## Week 4 - Combine, measure, and present (Nov 2 - Nov 8)

**Goal:** Prove it works, show how much it helps, and write everything up.

### 1. Combine compiler and runtime optimizations

Add the optimizer level to our existing `make compare` so it runs these configurations:

| Name | Compiler optimizer | Method cache | Numeric specialization |
|---|---|---|---|
| `baseline` | -O0 | off | off |
| `runtime` | -O0 | on | on |
| `compiler` | -O2 | off | off |
| `full` | -O2 | on | on |

This gives a clean story: *compiler only*, *runtime only*, *both together*.

### 2. Benchmark programs (5 or 6 small ones)

- Nested numeric loops (shows loop layout work)
- A `while` loop with a counter
- Code with lots of constants and dead branches (shows folding + DCE)
- Method calls in a loop (shows runtime cache)
- Fibonacci (calls and recursion, probably little change, which is an honest result)
- A mixed workload

For each one we report: time, instructions executed, bytecode size.

### 3. Correctness checking

- Run the full test suite at `-O0`, `-O1`, `-O2`
- Write a small script that runs every `.lox` test file at `-O0` and `-O2` and compares the output. They must match exactly. This is called **differential testing**, and it is a strong thing to say in the presentation.

### 4. Documents

- Update `README.md`, changelog and presentation with the final results
- Write the 3-4 page report (`.md` first, then pandoc)
- Prepare 2 or 3 demo screens:
  1. a small Lox program
  2. its bytecode at `-O0`
  3. its bytecode at `-O2`, side by side

### Done when

- One command, `make compare`, reproduces the final table
- The differential test passes
- Report and demo are ready

---

## Summary table

| Week | Focus | What we can show |
|------|-------|------------------|
| 1 | Optimizer framework + peephole | `-O` flags, `--dump-bytecode`, first patterns removed |
| 2 | Folding, dead code, CFG, jump threading | Dead code gone, CFG print |
| 3 | Loop optimizations | Fewer jumps per loop iteration, loop info dump, benchmark gain |
| 4 | Combine, measure, write up | Final table, differential test, report, demo |

## If time gets short

Cut in this order (cut the first one first):

1. Loop unrolling (stretch goal)
2. Loop-invariant hoisting
3. Some of the peephole patterns

Keep the framework, constant folding, dead code removal, for-loop layout and the differential test. Together they already make a strong project.

## Things we are deliberately NOT doing (and why)

These are good to mention to the professor, since they show we thought about correctness.

- **Strength reduction like `x * 2` into `x + x`.** In Lox, `+` on strings joins them, while `*` on strings is an error. The two can behave differently, so it is only safe with a type guard. This belongs in the runtime specialization side, not the compiler.
- **Removing "useless" arithmetic like `x + 0`.** Same reason. If `x` is a string it must still raise an error.
- **Native JIT.** Too big for this time. It stays as future work.

## Rules for ourselves

- Every optimization gets at least one test where it applies, and one where it must *not* apply.
- Everything is switchable with `-O0` so we can always compare against the original behavior.
- No "faster" claims without a number.
- Commit after every finished task.
- Be honest in the report: results are for our benchmarks only.

## Files we will touch

- New: `src/optimizer.c`, `src/optimizer.h`, `src/cfg.c`, `src/cfg.h`, `tests/optimizer_test.c`, `scripts/difftest.sh`
- Changed: `src/compiler.c` (for-loop layout), `src/chunk.c`, `src/chunk.h` (new opcodes), `src/debug.c` (dump and disassembly), `src/main.c` (flags), `src/vm.c` (new opcodes), `Makefile`, `README.md`, `CHANGELOG`
