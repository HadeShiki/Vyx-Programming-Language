# Vyx Language Specification

**Status:** Active implementation (reflects current implementation state).  
**Audience:** Language architect, compiler engineers, test authors.  
**Relationship to implementation:** The current implementation (`sema/`, `vm/`, `ir/`, `llvm/`) covers the items marked "Implemented"; gaps are noted per section.

---

## 1. Types and Type Semantics

### 1.1 Primitive types

| Type | Literal form | Semantics |
|------|--------------|-----------|
| `nil` | `nil` | Distinct absent value; not `0`, not `false`, not `""` |
| `bool` | `true`, `false` | Boolean truth values |
| `int` | `42`, `-7` | Signed integer; overflow wraps (two's complement) |
| `float` | `3.14`, `-1.5` | IEEE-754 double |
| `string` | `"text"` | Immutable UTF-8 |

### 1.2 Composite types

| Type | Form | Semantics | Implemented |
|------|------|-----------|-------------|
| Array | `[a, b, c]` | Homogeneous, bounds-checked, growable | Implemented (surface syntax + IR/VM opcodes) |
| Struct | `struct Name { field: T, ... }` | Named record with fields; optional generic parameters `struct Name<T> { ... }` | Implemented (surface syntax + sema + IR/VM GetField/SetField) |
| Enum | `enum Name { V1, V2, ... }` | Named integer constants; variants accessed as `Name.Variant`; optional generic parameters `enum Name<T> { ... }` | Implemented (surface syntax + sema + IR Constant lowering) |
| Function | `(T1, T2) -> R` | First-class, closures capture enclosing scope by reference | Implemented (surface syntax + sema + IR/VM Closure/CallClosure) |
| Optional | `T?` | `T` or `nil`; assigning `T?` to `T` requires a nil check or branch | Implemented (surface syntax + sema; runtime nil checks on use) |

### 1.3 Type compatibility

- No implicit narrowing conversions (`int` → `float` allowed where lossless, explicit otherwise).
- `nil` and `T` are assignable to `T?`; `T?` is not implicitly assignable to `T`.
- Array element access is bounds-checked at runtime; out-of-bounds is a runtime error.
- Struct field access is type-checked at compile time; field access `obj.field` and assignment `obj.field = v` are supported.
- `&&` and `||` short-circuit: the right operand is evaluated only when the left operand does not decide the result. This applies to the VM, LLVM/native, and selfhost compilers.

### 1.4 Type inference

- `let x = 42;` infers `int`; `let x = "hi";` infers `string`; `let x = nil;` infers `nil`.
- Function parameter and return types require annotations where inference is ambiguous.
- Gradual: annotations optional where inference is sound, required where the implementation cannot verify safety.

### 1.5 Generic functions

- Generic functions use `fn name<T, U>(param: T, ...): U { ... }`.
- Type parameters can appear in parameter annotations, return annotations, and local annotations inside the function body.
- Calls do not pass explicit type arguments. The analyzer infers each type parameter from the argument types at the call site.
- Each distinct set of inferred types creates one specialized function before bytecode and LLVM lowering. VM and LLVM/native run the same specialized code.
- A call is a compile error when a type parameter cannot be inferred, arguments for the same type parameter have incompatible types, or the specialized body does not match its substituted types.
- Generic structs (`struct Box<T> { value: T }`) and generic enums (`enum Maybe<T> { None, Some }`) are implemented with nested type arguments (`Box<Pair<int, string>>`) and explicit variant access (`Maybe<int>.Some`). Union types, explicit function type arguments, and trait bounds are not implemented.

---

## 2. Scope Rules

### 2.1 Scopes

- Block scope: `{ ... }` introduces a new scope.
- Function scope: function body is a block scope; parameters are in scope throughout the body.
- Module scope: top-level `let` and `fn` declarations are module-scoped.

### 2.2 Variable declaration

- `let name = expr;` declares a block-scoped variable, optionally annotated `let name: T = expr;`.
- Redeclaration in the same scope is a compile error.
- Shadowing in nested scopes is permitted with a warning.
- Assignment `name = expr;` requires the name to be declared in an enclosing scope; otherwise a compile error.

### 2.3 Name resolution

- Resolution searches innermost scope outward.
- Module-level functions are visible throughout the module.
- Imported names are resolved at module load time (current resolver links global function indices).

---

## 3. Variable Declaration Behavior

- `let` and `const` are the declaration keywords; `let` is mutable, `const` is immutable.
- Variables are mutable by default: `let x = 1; x = 2;` is valid.
- Redeclaration in the same scope is a compile error.
- Shadowing in nested scopes is permitted with a warning.
- Assignment `name = expr;` requires the name to be declared in an enclosing scope; otherwise a compile error. Reassignment of a `const` binding is a compile error.
- Uninitialized `let x;` (no initializer) defaults to `nil` in current lowering.

---

## 4. Function Behavior

### 4.1 Declaration

```
fn name(param: T, ...): R { body }
fn name<T, U>(param: T, ...): U { body }
```

- Parameters are typed; return type annotation required where inference is ambiguous.
- Generic functions infer type parameters from call arguments and are specialized per concrete type set.
- Functions are module-scoped and callable from anywhere in the module.
- Imported functions are resolved across modules by the module resolver.

### 4.2 First-class functions

- Function names resolve to callable values (current implementation tracks `resolvedFunction` on `CallExpr`).
- Closures capture variables from enclosing scopes by reference (captured variables share storage with enclosing scope).

### 4.3 Return

- `return expr;` returns a value; `return;` returns `nil`.
- A non-void function that falls off the end returns `nil`.
- `return` outside a function is a compile error.

---

## 5. Module System

### 5.1 Import

- `import "path.vyx";` imports a module by relative path.
- Imported modules are compiled and linked into a single bytecode bundle (current `ModuleResolver.loadProgram`).
- Import paths are normalized (`.` and `..`) before loading; circular imports are detected and reported as errors.

### 5.2 Module cache

- Compiled modules are cached as `.vxx` bundles; cache is invalidated when source is newer than cache (current implementation).

### 5.3 Stdlib

- `stdlib/core.vyx`: `max`, `min`, `abs`, `sign`, `clamp`, `isEven`, `isOdd`, `gcd`, `lcm`; `sum`, `contains`, `indexOf`, `reverse`, `sort`, `strRepeat`, `strJoin`
- `stdlib/dict.vyx`: `dictGetOr`, `dictIsEmpty`, `dictValues`, `dictMerge`
- `stdlib/fs.vyx`: `exists`, `list_dir`, `read_file`, `write_file`, `remove`
- `stdlib/io.vyx`: `println`
- `stdlib/math.vyx`: `sqrt`, `sin`, `cos`, `pow`, `floor`, `ceil`, `fabs`, `round`, `fmin`, `fmax`, `square`, `pi`, `euler` (native `math_*` wrappers)
- `stdlib/memory.vyx`: `version` string
- `stdlib/random.vyx`: `seed`, `rnd_int`, `rnd_double`, `rnd_bool`, `pick`, `shuffle` (native `random_*` wrappers)
- `stdlib/string.vyx`: `upper`, `lower`, `trim`, `strTrimLeft`, `strTrimRight`, `replace`, `strStartsWith`, `strEndsWith`, `strSplit`, `strIsEmpty`, `strReverse`, `strCount`, `strPadLeft`, `strPadRight`, `strCapitalize`
- `stdlib/collections.vyx`: `push`, `pop`, `dropLast`, `clone`, `find`, `count`, `filter`, `slice`, `concat`, `first`, `last`, `take`, `drop`, `range`, `unique`, `map`, `reduce`, `join`, `every`, `some`
- `stdlib/time.vyx`: `now`, `sleep_ms` (native `time_*` wrappers)
- `stdlib/gfx.vyx`: 3D graphics API (`gfxCreate`, `gfxBeginFrame`, `gfxClear`, `gfxEndFrame`, camera, mesh, material, draw, input; native `gfx_*` wrappers)
- Stdlib directory is on the import search path (current `driver.cpp`).

---

## 6. Object and Collection Semantics

### 6.1 Arrays

- Arrays are ordered, homogeneous, bounds-checked collections.
- Elements default to `nil` on creation.
- Element access `arr[i]` and assignment `arr[i] = v` are runtime-checked.
- `len(arr)` equivalent is `ArrayLen` opcode.

### 6.2 Strings

- Immutable UTF-8; concatenation via `+`.
- String comparison is by value.

### 6.3 Structs

- Structs are nominal record types with named fields: `struct Name { field: T, ... }`.
- Field access `obj.field` and field assignment `obj.field = v` are supported.
- Field access is type-checked at compile time; runtime uses `GetField`/`SetField` opcodes with bounds checking.

### 6.4 Enums

- Enums are nominal integer constant types: `enum Name { V1, V2, ... }`.
- Variants are accessed as `Name.Variant` and resolve to integer tags (0, 1, 2, ...).
- Enum variant access is type-checked at compile time; unknown variants are compile errors.
- At runtime, enum values are plain integers; no runtime tag representation beyond the integer value.
- Enums can be compared with `==`/`!=` and assigned to variables of the same enum type.

---

## 7. Memory Management Rules

### 7.1 Current implementation

- Mark-and-sweep garbage collector in `src/runtime/src/gc.c` against C ABI in `src/runtime/include/vyx/gc.h`.
- Handles are 32-bit (22-bit slot index + 10-bit generation), no ABA problem.
- Slot table and payload storage separate; growing slot table never moves payloads.
- Size-classed allocator (16–4096 B) with per-class free lists; >4 KiB uses `malloc`.
- Mark bits live in slot table; sweep clears marks, rebuilds free list, trims tail.
- Roots: all constants in live frames plus each `Proto::constants` array.
- Finalizers per type tag; VM uses to run `ir::Constant` destructor on heap payloads.

### 7.2 GC modes

Two collector modes are supported, selectable at GC/VM creation time:

| Mode | C API | Semantics | Best for |
|------|-------|-----------|----------|
| `VYX_GC_MODE_TRACING` | `vyx_gc_create()` / `vyx_gc_create_with_mode(VYX_GC_MODE_TRACING)` | Mark-and-sweep collector runs automatically when allocation crosses a threshold. Objects are reclaimed when unreachable. | General-purpose scripts; cycles handled automatically. |
| `VYX_GC_MODE_MANUAL` | `vyx_gc_create_with_mode(VYX_GC_MODE_MANUAL)` | No collector cycle runs. Objects are reclaimed only via explicit `vyx_gc_release()` / `vyx_gc_free()` (deterministic, like C `free` / C++ `delete` / Rust `drop`). `vyx_gc_collect()` is a no-op. | Embedding hosts that want full ownership control; deterministic teardown; no GC pauses. |

### 7.3 Allocation primitives

| Primitive | Meaning |
|-----------|---------|
| `vyx_gc_alloc(gc, type, byte_size)` | Allocate a GC-tracked object; returns a 32-bit handle (slot + generation). Works in both modes. |
| `vyx_gc_release(gc, handle)` / `vyx_gc_free(gc, handle)` | Immediately free the object, run its finalizer, and invalidate the handle (and all copies). In manual mode this is the *only* reclamation path. Safe on null/stale handles. |
| `vyx_gc_alloc_raw(gc, byte_size)` / `vyx_gc_free_raw(gc, ptr)` | Allocate/free raw untracked memory not scanned by the collector. Fully manual; the caller owns the pointer. |
| `vyx_gc_collect(gc)` | Run a mark-and-sweep cycle. No-op when GC is unlocked or in manual mode. |
| `vyx_gc_unlock(gc)` / `vyx_gc_lock(gc)` | Temporarily disable/enable automatic collection (tracing mode only). |

### 7.4 Ownership model

- RAII-style deterministic cleanup where possible; `vyx_gc_free` provides explicit teardown in manual mode.
- Optional tracing garbage collector for cyclic structures (tracing mode).
- No manual memory management exposed to Vyx programs by default; the embedding host chooses the mode via `vyx_state_create_with_mode` / `Vm(VyxGCMode)`.
- Native resources (file handles, etc.) require explicit lifetime management by the embedding host.

---

## 8. Error Handling

### 8.1 Compile-time errors

- Lexer errors: unexpected characters, unterminated strings/comments (located).
- Parser errors: unexpected tokens, missing delimiters (located, with synchronization).
- Semantic errors: undefined variables, type mismatches, duplicate functions, arity mismatches, `return` outside function (located).
- All diagnostics carry source location (line/column) and message.

### 8.2 Runtime errors

- Division by zero, array index out of bounds, nil dereference, type mismatch in arithmetic, invalid negation.
- All runtime errors carry function name and bytecode instruction pointer.

### 8.3 Error propagation

- Compile errors → non-zero exit + located diagnostic to stderr.
- Runtime errors → non-zero exit + runtime error message to stderr.
- No exceptions propagate across the C embedding boundary; errors are reported via `std::string& error` out-parameters.

### 8.4 Module attributes

Module attributes appear only at the top of a source file, before any other code. They are stacked (`![...]` on one or more lines) and apply to the whole module. Each attribute has the form `![name(arg1, arg2, ...)]` where arguments are identifiers or string literals.

| Attribute | Arguments | Meaning |
|-----------|-----------|---------|
| `![gc(tracing)]` | `tracing` \| `manual` | GC mode: `tracing` = automatic mark-and-sweep (default); `manual` = deterministic `vyx_gc_free()`/`vyx_gc_release()` only, no collector cycle. |
| `![optimize(speed)]` | `speed` \| `size` \| `off` \| `0` \| `1` \| `2` | Optimisation level for the IR optimiser. |
| `![debug(trace)]` | `trace` \| `off` \| `on` | Debug/tracing verbosity. |
| `![allow(unsafe)]` | any identifiers | Permission allow-list; currently informational, reserved for future capability checks. |
| `![native(cdecl)]` | `cdecl` \| `stdcall` | Native calling convention for FFI. |

Attributes are validated by sema: unknown attribute names, wrong argument counts, or invalid argument values produce a located compile error. The `![gc(...)]` attribute selects the GC mode passed to `Vm` / `vyx_state_create_with_mode`, so both GC-backed and No-GC execution are chosen entirely from source.

---

## 9. Execution Behavior

### 9.1 Evaluation order

- Statements execute in source order within a block.
- Function arguments are evaluated left-to-right before the call (current emitter pushes args sequentially).
- Binary operator operands evaluated left-to-right.

### 9.2 Truthiness

- `false` and `nil` are falsy; all other values are truthy (integers, floats, strings, arrays, structs, closures).

### 9.3 Backend consistency

- VM and LLVM backends must produce identical observable output for the same program.

---

## 10. Gaps vs. Specification (implementation status)

| Spec item | Implementation status |
|-----------|----------------------|
| Primitive types (nil/bool/int/float/string) | Implemented |
| Arrays | Implemented (surface syntax `[a, b, c]` + IR/VM opcodes) |
| Structs/enums | Implemented |
| Generic functions (`fn id<T>(x: T): T`) | Implemented (sema inference, monomorphization, VM and LLVM/native) |
| Generic structs/enums (`struct Box<T>`, `enum Maybe<T>`) | Implemented (sema templates, nested type arguments, selfhost parity) |
| Union types | Not implemented |
| Optionals (`T?`) | Implemented (parser, sema, VM and LLVM backends) |
| Type inference | Partially (let initializers) |
| Scope rules / symbol table | Implemented |
| Module system / `.vxx` cache | Implemented |
| Memory management | Mark-sweep GC + manual mode (`![gc(manual)]`) |
| Module attributes | Implemented (`![gc]`, `![optimize]`, `![debug]`, `![allow]`, `![native]`) |
| Error handling (located diagnostics) | Implemented |
| Backend consistency | Partial (LLVM backend subset) |
| Closures | Implemented (surface syntax + sema + IR/VM opcodes) |
| Loops (while/do-while/for/break/continue) | Implemented |
| Bytecode validation | Implemented |
| Bytecode versioning | Implemented (`.vxx` header version 2; mismatched versions rejected) |
| Formatter | Implemented (`vyx fmt`) |
| REPL | Implemented (`vyx repl`) |
