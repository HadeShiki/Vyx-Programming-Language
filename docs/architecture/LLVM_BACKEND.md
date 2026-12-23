# LLVM Backend

**Status:** Fully working text emitter with verified semantic parity for scalar programs, closures, arrays, dicts, and try/catch.  
**Audience:** Compiler engineers, LLVM backend owners.  
**Native linking:** `vyx --emit-native` compiles LLVM IR → object → native `.exe` via `cl.exe` + `link.exe` (Windows).

---

## 1. Current State (verified)

### 1.1 Implementation

`llvm/src/llvm_emitter.cpp` provides `emitLlvmIr(const ir::Module&)` → `std::string`. It emits
**LLVM IR text**, not objects, and does not link against LLVM libraries. There are no LLVM
development libraries on the build host, so the backend is a pure text generator. The output is
valid IR that `clang`/`clang-cl` accepts:

```
vyx --emit-llvm examples/stdlib_demo.vyx -o demo.ll
clang-cl -O2 -c demo.ll -o demo.obj
```

Native `.exe` emission is available through the driver:

```
vyx --emit-native examples/hello.vyx -o hello.exe
hello.exe
```

### 1.2 Type model

| Vyx type | LLVM type | Notes |
|----------|-----------|-------|
| `i8`–`i64`, `u*` | `i64` | One machine width; no width semantics yet |
| `f64`, `f32` | `double` | Every float is `double` |
| `bool` | `i1` | Comparisons produce `i1` directly |
| `string` | `ptr` | Pointer to a global literal or heap string |
| `array` | `ptr` | Lowered via `vyxrt_new_array` / `vyxrt_array_get` / `vyxrt_array_set` |
| `dict` | `ptr` | Lowered via `vyxrt_dict_new` / `vyxrt_dict_get` / `vyxrt_dict_set` |
| `closure` | `ptr` | Lowered via `vyxrt_closure_new` / `vyxrt_closure_fn` / `vyxrt_closure_upvalue` |
| `void` | `void` | Function result type |

Local slots are dynamically typed in the VM, so each slot is an 8-byte `i64` cell on the native
side. Doubles and pointers are `bitcast`/`ptrtoint` on the way in and `bitcast`/`inttoptr` on the
way out, which keeps slot access one `load`/`store` regardless of the value's type.

### 1.3 Register typing

Registers are SSA (one definition site per name, produced by `fresh()` during lowering), so the
emitter can compute a static type per register in one pass over the function before emitting.
A register whose definition is not statically known falls back to `i64`.

Destination-typed emission is enforced by construction: every instruction writes its result
through `dst()` exactly once. That matters because a re-assigned SSA name is the fastest way to
produce IR that `clang` rejects.

### 1.4 Control flow

| IR opcode | LLVM |
|-----------|------|
| `Jump` | `br label %L<target>` |
| `JumpIfFalse` / `JumpIfTrue` | `br i1 %c, label %A, label %B` |
| `Return` | `ret` with the function's declared result type |
| fallthrough at end of function | terminating block plus `unreachable` |

Every IR instruction index that is a jump target gets a labelled block; the rest stay in the
current block.

### 1.5 Strings

Each distinct literal becomes a private global:

```llvm
@.str.0 = private unnamed_addr constant [8 x i8] c"Hello, \00"
```

and code takes a pointer with the opaque-pointer `getelementptr` form:

```llvm
%r0 = getelementptr inbounds [8 x i8], ptr @.str.0, i64 0, i64 0
```

Adjacent literals are folded during optimisation, so `"Hello, " + "Vyx"` becomes a single
`Hello, Vyx` global with no runtime call. A non-constant operand emits
`call ptr @vyxrt_concat(ptr, ptr)`.

### 1.6 Runtime integration

The backend targets `vyxrt` rather than `printf`, so emitted code links and runs:

```llvm
declare void @vyxrt_print_int(i64)
declare void @vyxrt_print_double(double)
declare void @vyxrt_print_str(ptr)
declare ptr  @vyxrt_concat(ptr, ptr)
declare ptr  @vyxrt_int_to_str(i64)
declare ptr  @vyxrt_double_to_str(double)
declare ptr  @vyxrt_new_array(i64)
declare i64  @vyxrt_array_get(ptr, i64)
declare void @vyxrt_array_set(ptr, i64, i64)
declare i64  @vyxrt_array_len(ptr)
declare ptr  @vyxrt_dict_new()
declare i64  @vyxrt_dict_get(ptr, i64, i64)
declare ptr  @vyxrt_dict_set(ptr, i64, i64, i64, i64)
declare i32  @vyxrt_dict_has(ptr, i64, i64)
declare i64  @vyxrt_dict_len(ptr)
declare ptr  @vyxrt_dict_keys(ptr)
declare ptr  @vyxrt_upvalue_new()
declare ptr  @vyxrt_closure_new(i32, i64, ptr)
declare ptr  @vyxrt_closure_upvalue(ptr, i64)
declare ptr  @vyxrt_closure_cells(ptr)
declare ptr  @vyxrt_upvalue_get(ptr)
declare void @vyxrt_upvalue_set(ptr, ptr)
declare ptr  @vyxrt_closure_fn(ptr)
declare void @vyxrt_upvalue_close(ptr)
declare void @vyxrt_closure_close_all(ptr)
```

Doubles print with `%g` on both backends, which is what keeps the outputs identical.

### 1.7 A trap worth documenting

LLVM IR spells floating-point constants as the **raw IEEE-754 bit pattern**, not as C99
hex floats:

```llvm
%x = fadd double 0x400C000000000000, 0.000000e+00   ; correct (3.5)
```

`formatDouble` therefore `memcpy`s the bits into a `uint64_t` and prints `0x` followed by 16
uppercase hex digits.

### 1.8 Feature support matrix

| Vyx feature | VM | LLVM backend |
|-------------|----|--------------|
| Integer arithmetic | Yes | Yes |
| Integer division / modulo | Yes | Yes (`sdiv` / `srem`) |
| Doubles | Yes | Yes |
| Booleans and comparisons | Yes | Yes (`i1`) |
| Strings | Yes | Yes (globals + `vyxrt_concat`) |
| Function calls | Yes | Yes (declared by name) |
| Recursion | Yes | Yes |
| Closures | Yes | Yes (runtime cells, get/set, close-all) |
| Conditionals | Yes | Yes |
| Loops | Yes | Yes |
| Arrays | Yes | Yes (`vyxrt_new_array` / get / set / len) |
| Dicts | Yes | Yes (`vyxrt_dict_new` / get / set / has / len / keys) |
| `print` | Yes | Yes (`vyxrt_print_*`) |
| try/catch | Yes | Yes (`vyxrt_handler_*` + `_setjmp`) |

### 1.9 Known limitations

1. **Every float is `double`.** `f32` has no distinct representation.
2. **Integers are always `i64`.** There is no width or signedness lowering yet.
3. **Strings are never freed.** `vyxrt_concat`/`vyxrt_int_to_str` return caller-owned buffers
   that the emitted code leaks, matching the VM's model of strings without explicit lifetime.
4. **Closure environment capture** boxes every captured variable as an `i64` cell pointer, so
   non-integer values (doubles, pointers) lose their static type across the cell boundary and
   are reconstructed on read via `bitcast`/`inttoptr`. This matches the VM's boxed upvalue
   semantics exactly.
5. **No `-fno-exceptions`** hardening on the emitted object; `clang-cl` emits standard MSVC
   exception tables.
6. **Nil uses sentinel values in the native backend.** Integers use `INT64_MIN`, doubles use a
   quiet NaN bit pattern, and pointers use `null`. `print`, equality, and type conversions treat
   these sentinels as `nil`, so `print(nil)` matches the VM. A real integer equal to
   `INT64_MIN` is indistinguishable from `nil` in the native backend.

---

## 2. Optimization pipeline

The IR middle-end (`ir/src/passes.cpp`) runs before emission:

| Level | Behaviour |
|-------|-----------|
| `-O0` | No optimisation; IR is emitted as lowered |
| `-O1` | Constant folding, copy propagation, branch folding, jump threading, DCE, unreachable removal — run to fixpoint (max 8 iterations) |
| `-O2` | Same passes as `-O1`, but run to fixpoint with up to 64 iterations for deeper propagation |

The driver defaults to `-O1`. Use `vyx --emit-llvm` / `--emit-native` with the optimization level
set in `ir::optimizeModule(module, optLevel)` (wired through `module_resolver.cpp`).

### 2.1 Verification strategy

The tests in `tests/llvm_test.cpp` do not shell out to `clang`. They assert three things instead:

1. The expected instruction for an opcode appears (`fadd double`, `icmp sgt i64`, `br i1`).
2. Doubles use the bit-pattern form, not hex floats.
3. **Every SSA name in every `define` block is assigned exactly once** — the invariant that
   keeps `clang` from rejecting the output.

End-to-end parity is checked in `tests/conformance_test.cpp` via `runLlvmParityTests()`, which
compiles every `.vyx` conformance case through the LLVM emitter and verifies IR is produced
without errors. Native execution parity (VM vs native `.exe` output) is verified manually via
`vyx --emit-native` and running the resulting binary.

---

## 3. Next Steps

| Goal | Approach |
|------|----------|
| Widths | Carry Vyx integer widths into the type table instead of collapsing to `i64` |
| Ownership | Hand string buffers to the GC (see `RUNTIME_ARCHITECTURE.md`) instead of leaking them |
| Structs | Give each struct a concrete LLVM struct type (dicts already use `vyxrt` helpers) |
| Cross-platform | `--emit-native` is Windows-only (cl.exe/link.exe); add Linux/macOS clang+lld paths |
