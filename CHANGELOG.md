# CHANGELOG

## Week 2 - Simple Monomorphic Cache

### What did we build?

We added a **monomorphic cache** to our little language interpreter (called "clox"). Think of it like a sticky note on your desk!

### Imagine it like this...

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
|------|-----|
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
