# LLVM Backend

**Status:** Working text emitter with verified semantic parity for scalar programs.  
**Audience:** Compiler engineers, LLVM backend owners.

---

## 1. Current State (verified)

### 1.1 Implementation

`llvm/src/llvm_emitter.cpp` provides `emitLlvmIr(const ir::Module&)` → `std::string`. It emits
**LLVM IR text**, not objects, and does not link against LLVM libraries.

There are no LLVM development libraries on the build host, so the backend is a pure text
generator. The output is valid IR that `clang` accepts and links:

```
vyx --emit-llvm examples/stdlib_demo.vyx -o demo.ll
clang -Wno-override-module -Wno-main-return-type demo.ll runtime/os.c -o demo.exe
```

Every example in `examples/` compiles, links and runs this way with output identical to the VM.

### 1.2 Type model

| Vyx type | LLVM type | Notes |
|----------|-----------|-------|
| `i8`–`i64`, `u*` | `i64` | One machine width; no width semantics yet |
| `f64`, `f32` | `double` | Every float is `double` |
| `bool` | `i1` | Comparisons produce `i1` directly; no widen/narrow round-trip |
| `string` | `ptr` | Pointer to a global literal or heap string |
| `array`, `struct` | `ptr` | Not lowered yet; degrade to `null` |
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
current block. A function without a synthetic `main` falls through to a terminator block.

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
```

Doubles print with `%g` on both backends, which is what keeps the outputs identical.

### 1.7 A trap worth documenting

LLVM IR spells floating-point constants as the **raw IEEE-754 bit pattern**, not as C99
hex floats:

```llvm
%x = fadd double 0x1.c000000000000p+1, 0.000000e+00   ; clang rejects this
%x = fadd double 0x400C000000000000,    0.000000e+00   ; correct (3.5)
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
| Closures | Yes | Skeleton only — opcodes emitted, but `vyxrt_closure_*` runtime stubs return NULL |
| Conditionals | Yes | Yes |
| Loops | Yes | Yes |
| Arrays | Yes | No — emits a comment and `null` |
| Structs | Yes | No — emits a comment and `null` |
| `print` | Yes | Yes (`vyxrt_print_*`) |

### 1.9 Known limitations

1. **Arrays and structs are not lowered.** The opcode sites emit
   `; unsupported in the LLVM backend: <opcode>` and produce `null`, so programs using them
   compile but do not behave correctly.
2. **Every float is `double`.** `f32` has no distinct representation.
3. **Integers are always `i64`.** There is no width or signedness lowering yet.
4. **Strings are never freed.** `vyxrt_concat`/`vyxrt_int_to_str` return caller-owned buffers
   that the emitted code leaks, matching the VM's model of strings without explicit lifetime.
5. **No optimisation pipeline.** The module is emitted as-is; `clang` can optimise it.
6. **No object emission.** Integration is through IR text plus an external `clang`.

---

## 2. Next Steps

| Goal | Approach |
|------|----------|
| Arrays | Allocate `{ i64 length, ptr data }` descriptors; `ArrayGet`/`ArraySet` on `vyxrt` helpers |
| Structs | Give each struct a concrete LLVM struct type, or reuse the array descriptor with a field table |
| Widths | Carry Vyx integer widths into the type table instead of collapsing to `i64` |
| Ownership | Hand string buffers to the GC (see `RUNTIME_ARCHITECTURE.md`) instead of leaking them |
| Native linking | Emit `.o` via `clang -c`, link with the runtime through a single driver command |

### 2.1 Verification strategy

The tests in `tests/llvm_test.cpp` do not shell out to `clang`. They assert three things instead:

1. The expected instruction for an opcode appears (`fadd double`, `icmp sgt i64`, `br i1`).
2. Doubles use the bit-pattern form, not hex floats.
3. **Every SSA name in every `define` block is assigned exactly once** — the invariant that
   keeps `clang` from rejecting the output.

End-to-end parity is checked separately by compiling each example to a native binary and
comparing its output with the VM's.
