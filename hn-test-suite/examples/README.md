# Handainan examples (syntax draft v2, C-style)

What runs today is marked in the Index; `reject/` holds what the checker must refuse

## Try it

```
using <std>

int main() {
    name = "handainan"
    print("hello world from {}\n", name)
    return 0
}
```

Or top-level (lines are `main`), unquoted:

```
using <std>

name = "handainan"
print(hello world from {name}\n)
```

```
hn run   [files]               build to a temp file and run
hn build [files]               build an executable named after the .hn (or first .c)
hn out   [files]               write generated C and compile command to build/hn/
hn direct [files] [command...] out, then run your command (none: CMake with hn's flags under the project's; build/hn/hn.cmake)
hn [-o out.c] file.hn          emit C only
hn help   (or hn ?)            list commands
```

`using <name>` reads `lib/name.hn`; `lib/` is built into `hn`, a disk `lib/` goes first (`HN_LIB`, beside `hn`, one folder up)

`files`: at most one `.hn` plus any `.c`/`.cpp` (`hn build main.hn legacy.c shim.cpp`); none = `main.hn` or the only `.hn`. `$CC` (default clang), `$CXX` (clang++). `--unchecked` drops slice bounds checks. `build`/`run`/`out` take C compiler options (`-I -D -l -L -std= -O3 -g -march=native ...`); `run` passes what follows `--`: `hn run -O3 main.hn -- input.txt`. C23 use gets `-std=gnu2x` automatically

### C files

A `.c` is **never translated**: compiled as written, read only for memory warnings (via the preprocessor if needed; unreadable = "not checked", built anyway). Both sides meet through a header, as in C:

```
// main.hn                        // legacy.c
#include "legacy.h"               #include "legacy.h"
total = legacy_sum(v, 3)          int legacy_sum(const int *v, int n) { ... }
```

### Memory warnings

Errors on slices, `owned<T>`, raw C pointers and threads sharing a written local; may miss. `.c` files only warn (`--strict` = errors). Compile time only. Runtime: `hn run main.hn -fsanitize=address` (clang; slow)

### C headers

`hn` reads what headers declare, so C values work like yours:

```
#include <stdlib.h>
#include <time.h>

q = div(17, 5)                 // div_t
print("{} {}\n", q.quot, q.rem)
when = localtime(&now)         // struct tm*
last = (size_t)-1
```

PERF: nothing in the exe; build reads headers once (tens of ms; hundreds with `<windows.h>`). A macro value is still inferred; `{}` on it costs one `snprintf`

### C++

Write C++ anywhere; the program is then compiled as C++:

```
using <std>
#include <string>
#include <vector>

std::vector<std::string> names = {"ana", "bo"}
names.push_back("cy")
for (n : names) print("{}\n", n)
```

`hn` does not parse C++: classes, templates, namespaces, lambdas and unreadable statements are copied as written (plain C++ inside: `;`, no `print` or hn additions). Everything else is hn. A struct with functions inside is a C++ struct

## Works today

- **C base:** functions, control flow, structs/unions/enums/typedefs, bit-fields, arrays, pointers, function pointers, variadics, `goto`, initializers, preprocessor, local headers, common GNU/C23 extensions. Not all C in a `.hn` (no macro expansion): rest goes in a `.c`
- **Added:** optional `;`, inference, slices, `print` (quoted/unquoted), `write`, `sort`/`sort_by`, top-level code, struct arguments without `{}`, `extern "C"`/`export "C"`, `using <std>`
- **From C2y:** `defer`, labeled `break`/`continue`, `if (init; cond)`
- **From C++:** `auto`, `nullptr`, `constexpr`, header-less `bool`, range-for, default args, struct methods (also `static`), local references
- **Memory:** `owned<T>` (also C pointer + release function) freed after last use, moves/borrows checked, leak/use-after-free warnings in C code

## Memory, in short

No annotations, nothing added: checks stop the build or warn; the exe has only `malloc`/`free`

```
struct Buf { int n; }

p = owned((Buf){ .n = 1 })   // heap, one owner
print("{}\n", p.n)           // last use: freed here
q = owned(2)
keep(q)                      // if keep stores/returns q, it takes it: later use is an error
```

C library pointer adopted with its release function:

```
c = owned(counter_new(), counter_free)   // counter_free(c) after last use, if not null
counter_hit(c.ptr())                     // raw pointer for C
```

Plain `malloc`/`free` behave as C; hn warns on leaks, double free, use after free, and says what to write

## From C++

```
struct Point {
    int x
    int y
    int sum() { return x + y }          // C function with `this`
}

int scale(int v, int by = 10) { return v * by }   // default written at the call

for (x : xs) x *= 2                     // element itself (slice or array)
for (auto x : xs) total += x            // copy
for (i : 0..n) sum += i                 // 0 to n-1; `0..=n` includes n; `size_t i : ...` sets the type
constexpr N = 8                         // array size or case label

struct Id { int n; static Id first() { return Id{1} } }   // Id.first()
Point &last = points[n - 1]             // alias, no copy
```

Struct arguments without `{}` (hn addition): a function whose only parameter is a struct (by value) takes its fields directly. `q.send(id, cost)` is `q.send((Job){id, cost})`, so the same C. One argument is passed as written

## Leaving blocks (C2y)

```
FILE* f = fopen("a.txt", "r")
if !f return 1                          // parens optional when the condition does not start with `(`
defer fclose(f)                         // at every exit of this block

rows:
for (i = 0; i < h; i++)
    for (j = 0; j < w; j++)
        if (grid[i * w + j] == 0) break rows    // or `continue rows`

if (n = count(); n > 0) print(n is {n}\n)
```

Parens are optional for `if`, `while`, `for`, `switch` when the head does not start with `(`: `for i = 0; i < n; i++ {`, `for x : xs {`, `switch k {`

PERF: `defer` copied to each exit; named `break` is a `goto`

## Sorting

```
using <std>

sort(nums)                                        // numbers or pointers, ascending
sort_by(people, (a, b) => a.age < b.age)          // any order
```

PERF: one function per type and order, comparator inlined, in place, no allocation. Unstable. Lambda can't use locals. `sh bench/sort.sh` vs `qsort`, `std::sort`

## Syntax rules (decided)

- **C behavior unchanged.** Valid C keeps its meaning (by-value params, `int xs[]` = pointer, `malloc`/`free`, UB where unchecked). New words (`mut`, `take`, `vec`, `owned`, `using`, `soa`...) are contextual: C using them as names still compiles
- **C syntax stays:** `struct`, `union`, `enum`, pointers, function pointers, `for(;;)`, `switch` with `break`
- **`;` optional at end of line.** Newline ends a statement; `;` for two on one line. A line continues the previous one when C reads it so: it starts with `(`, `[`, a binary operator, or a `++`/`--` with no operand after it. Otherwise it is a new statement. A line starting with `+ - * &` that goes on the one before gets an optional warning (purple on a terminal); valid C, nothing changes. PERF: zero, compile time
- **Imports:** `#include <x.h>`, or `include <stdio.h><stdlib.h> "mine.h"` (no `#`, several per line, one `#include` each); `using <std><string><data>` for hn packages. PERF: zero
  - **Each file imports what it calls.** For `<std>` a missing `using` only warns and is added (`lib/core/auto.hn`; `#pragma hn` names `print`, `write`, `sort`...). Your own name wins
  - Packages are hn source in `lib/` compiled with your program. PERF: only used parts copied, inlined like your code
  - Extension = language: `<stdio.h>` C, `<foo.hpp>` C++, `<std.hn>` hn. Without it, `using` = hn, `#include` = C/C++
  - Where an `#include` lands in the C: `"x"` (project file) stays where it is written, after the code above it; `<x>` (system header, declarations only) goes to the top, also from inside a function (`#include <stdio.h>` before a `printf` works). PERF: zero, compile time only
  - **Quotes = project file**, next to the caller: `using<std>"teste.hn"` (also `"teste"`, `"sub/teste.hn"`). Name one file to `hn`; each read once; mutual use allowed
  - One namespace except `static` functions/globals (file-private). Top-level code only in the built file. PERF: one C file, cross-file calls inline
- **Inference:** `x = 5` is exactly `int x = 5`; declares if new in any enclosing scope, else assigns. `x = "a"` later = error. `5` int, `2.5` double, `2.5f` float, `5LL` long long. Unused variable = warning. `const x = 5` immutable
- **Top-level code is `main`** (file with both refused). Runs in order; `return n` = exit code. `x = ...` is a `main` local, invisible to functions. Typed constant declarations (`int n = 0`, `const max = 8`) stay globals; `int y = f()` is a `main` local. PERF: zero
- **`fn` (return type inferred):** `fn twice(int x) { return x * 2 }` emits `int twice(int x)`; the first `return value` gives the type, none = `void`. Parameters keep their types. PERF: zero (plain C function)
- **Function without `()`:** `name {` at file level, `{` on the same line, is a function with no parameters: `main` returns `int`, others infer it like `fn` (first `return value`, none = `void`). `{` on the next line stays a plain block. PERF: zero (emits `int main(void)`)
- **Unquoted `print`:** contents are text: `print(hello, world\n)`. Variables in braces: `{x}`, `{p.age}`, `{a + b}` (`print(x)` prints "x"). Balanced `()` fine; `\)` `\{` `\}` for lone ones; `)` on the same line. Quoted form still works; an own `print` keeps C meaning. PERF: zero
- **Structs:** `struct Point {...}` is already the type `Point` (no `typedef`). `Point{1, 2}` = `(Point){1, 2}`; `p = {1, 2}` when `p`'s type is known
- **Short type names:** `i8 i16 i32 i64 u8 u16 u32 u64 f32 f64 usize isize` beside the C ones; still free as C variable names. PERF: zero (plain C types)

## Additions on top of C (draft)

`*` = built

```
* int[] xs       slice {ptr, len} (xs.len, xs.ptr); xs[i] bounds-checked (--unchecked removes); xs[lo:hi], xs[:hi], xs[lo:]. Arrays convert implicitly; {ptr, n} builds one. `int xs[]`/`int* xs` stay C pointers.
* print(...)     <std> formatted output; {} = next arg ({{ }} literal); no auto newline, no println. Unquoted = text.
                 PERF: 64 KiB buffer shared with printf (order kept). Flushed when full, at exit, on crash; on a terminal also before waits (scanf, fgets(stdin), getchar, sleep, system...) and stderr. Missed: waits in separate C, long computations (use write/fflush). Killed process loses the buffer.
* write("...")   same format, raw OS write, one syscall each. For progress.
* int (*f)(int)  function pointers as C; a function name is its pointer.
* int* xs        raw pointer as C; int xs[16] fixed array. extern/export "C" signatures: C types only (pass xs.ptr, xs.len).
* f(T a)         C types by value as C. Slices/owned<T> are lent; owned<T> taken if the body keeps it (inferred).
* f(mut T a)     callee changes caller's variable      * f(take T a)  move; callee frees
vec<T>  string   growable/text inline on data stack, freed at scope end
soa struct       parallel arrays      align(64)  type/variable alignment
pool<T> id<T>    non-nested lifetimes      arena  bulk free
* owned<T>       heap value freed at last use; owned(ptr, f) releases a C pointer with f
T?  null         optional; `if (!p) return` narrows p
enum with data   enum Pay { Cash, Card(int last4) }, switch binds fields
enum lines       line break separates items, comma optional: enum Cor { Red ⏎ Green ⏎ Blue }
chan<T>  spawn  scope { }  parfor  par.reduce  freeze(x)   share-nothing parallelism
vector for       must vectorize or build fails      checkfree  build fails if a bounds check remains
* extern "C"     import C symbol        * export "C"     C-ABI export
(a, b) => expr   compile-time function value, inlined (built only for sort_by)
* defer stmt     runs at every exit of the block
* T &r = x       alias for x inside a function
* for (x : xs)   iterate slice/array (x is the element; `auto x` copies)
* for (i : a..b) count a to b-1 (`a..=b` to b); end read once; type = written, else C type of a + b. PERF: the same C for loop
```

## Index

| File | Shows |
|---|---|
| `01_hello.hn` | basics, imports, `extern "C"` |
| `02_ownership.hn` | borrow/move, last-use free, in-place return |
| `03_inline_data.hn` | inline strings/vec, data enums, zero allocations |
| `04_sort_align.hn` | sort, comparator inlining, aligned memory |
| `05_soa_layout.hn` | `soa struct`, forced vectorization |
| `06_parfor_reduce.hn` | parallel loops, index race check |
| `07_threads_queues.hn` | threads, typed queues, `freeze` |
| `08_pools_arenas.hn` | non-nested lifetimes, 4-byte ids, bulk free |
| `10_c_interop.hn` | `extern "C"`/`export "C"`, function pointers |
| `11_cpp_interop.hn` | C++ library via `extern "C"` shim, deterministic cleanup |
| `12_calc_vm.hn` | lexer, parser, bytecode VM, fixed arrays (runs) |
| `13_estoque.hn` | warehouse sim: methods, hash index, `sort_by`, `owned`, `defer`, CSV (runs) |
| `reject/` | must-refuse programs with expected error (`checkfree_fail`: BCE as build guarantee) |
