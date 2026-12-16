# Repository Audit — Vyx Compiler

**Status:** Verified against working tree (commit `e5d4343`). Build and `ctest` pass.
**Audience:** Language architect, compiler engineers.
**Purpose:** Establish the factual baseline before any design decisions or major rewrites.

---

## 1. Repository Layout

```
Vyx/
├── CMakeLists.txt               # root build; components support/frontend/sema/ir/vm/llvm/driver
├── CMakePresets.json            # x64-debug / x64-release / x64-release-vcpkg presets
├── .vcpkg.json                  # llvm-core, lld, tomlplusplus, tl-expected, doctest, tsl-robin-map
├── build/                       # build/release (Ninja, Release)
├── docs/                        # architecture/, language/, roadmap/ (10 design documents)
├── driver/                      # CLI: run, build, run-bundle, --ast/--ir/--tokens/--emit-llvm/--version
├── examples/                    # hello.vyx, greet.vyx, import_test.vyx, stdlib_demo.vyx
├── frontend/                    # lexer, parser, AST, ast_printer
├── ir/                          # Vyx IR, lowering, IR printer
├── llvm/                        # LLVM IR text emitter (subset only)
├── runtime/                     # C17 runtime: alloc.c (bump pool), os.c (print/sleep, Windows)
├── sema/                        # semantic analyzer, symbol table, types, module resolver
├── stdlib/                      # core.vyx, io.vyx, memory.vyx (.vyx sources)
├── support/                     # SourceBuffer, DiagnosticEngine, version, config, utf8, result
├── tests/                       # lexer, parser, module, stdlib tests + test_main runner
├── vm/                          # bytecode format, emitter, .vxx bundle, VM interpreter
└── .kilo/plans/                 # 1797345511679-vyx-compiler-blueprint.md
```

No `AGENTS.md`, no `DESIGN.md`, no `README`-level design doc beyond `README.md`. `docs/` subdirectories exist but are empty.

---

## 2. Component-by-Component State

### 2.1 `support/` — Verified, complete for current scope

| File | Purpose | State |
|------|---------|-------|
| `source.hpp/cpp` | `SourceBuffer` (UTF-8 text + line/column map), `SourceLocation` | Implemented |
| `diagnostic.hpp/cpp` | `DiagnosticEngine` (error/warning + render) | Implemented |
| `version.hpp` | `kVersion = "0.1.0"` | Implemented |
| `config.hpp/cpp` | TOML-ish config struct + loader | Implemented (declared), loader not found in tree |
| `utf8.hpp/cpp` | UTF-8 encode/decode helpers | Implemented |
| `result.hpp` | `Result<T>` template (tl::expected-style) | Implemented, unused |

**Verdict:** Solid foundation. No GC, no arena allocator despite the blueprint mentioning one.

### 2.2 `frontend/` — Verified, functional

| File | Purpose | State |
|------|---------|-------|
| `token.hpp/cpp` | `TokenKind` enum (45 kinds), `Token` struct | Implemented |
| `lexer.hpp/cpp` | Hand-written lexer: keywords, comments (`//`, `/* */`), strings (`\n \t \" \\`), numbers, identifiers | Implemented |
| `parser.hpp/cpp` | Recursive descent: let/import/return/if/block/assign/expr, precedence-climbing expressions, function decls | Implemented |
| `ast.hpp` | `BaseExpr`/`BaseStmt` virtual nodes: Literal, Identifier, Unary, Binary, Call, Let, Assign, Expr, Return, If, Import, Block, Parameter, FunctionDecl, Module | Implemented |
| `ast_printer.cpp` | AST dump (`vyx --ast`) | Implemented |

**Language grammar (current):**
- `let name: type = expr;` (annotation optional)
- `fn name(params): retType { body }`
- `import "path";`
- `if (cond) { } else { }`
- `return expr;`
- `name = expr;` (assignment)
- Expressions: literals, identifiers, unary `!`/`-`, binary `+-*/%`, `==!=`, `<><=>=`, `&&||`, calls, parenthesized, enum variant access (`Enum.Variant`)

**Missing from grammar:** `do`/`do-while` loops now implemented (alongside existing `while`, `for`, `break`, `continue`). Enums now implemented. Remaining gaps: dictionary literals, type aliases, `const`, `match`, `await`/`async`, `yield`.

### 2.3 `sema/` — Verified, functional but limited

| File | Purpose | State |
|------|---------|-------|
| `type.hpp/cpp` | `TypeKind` (Unknown,Nil,Bool,Int,Float,String,Void,Function), `Type`, `isAssignableTo`, `typeName` | Implemented |
| `symbol_table.hpp/cpp` | Scoped hash-map symbol table, slot allocation | Implemented |
| `semantic.hpp/cpp` | Name resolution, type inference, assignability checks, call arity checks | Implemented |
| `module_resolver.hpp/cpp` | Import resolution (source-relative + search paths), `.vxx` cache read/write, circular import detection, multi-module linking | Implemented |

**Type system gaps:** No generics, no unions, no optionals/nullable, no dictionary/map types. `Type::operator==` compares kind+name.

**Semantic gaps:** Loop validation complete (`while`/`do-while`/`for`/`break`/`continue`); enum validation complete; no method access checking, no generic instantiation, no overload resolution.

### 2.4 `ir/` — Verified, functional

| File | Purpose | State |
|------|---------|-------|
| `ir.hpp` | `Constant` (variant monostate/bool/int64/double/string/ArrayValue), `ArrayValue`, `Opcode`, `Inst`, `Function`, `Module` | Implemented |
| `lowering.cpp` | AST → three-address IR lowering | Implemented |
| `ir_printer.cpp` | `opcodeName`, `printIr` (`vyx --ir`) | Implemented |

**IR opcodes:** Constant, Load, Store, Add/Sub/Mul/Div/Mod, Negate, Not, Equal/NotEqual, Less/Greater/LessEqual/GreaterEqual, And/Or, NewArray, ArrayGet/ArraySet/ArrayLen, GetField/SetField, Jump/JumpIfFalse/JumpIfTrue, Call, Print, Return.

**Missing:** No `Halt` opcode in IR (VM has it), no middle-end passes (constant folding, DCE, inlining), no IR verifier, no SSA form despite blueprint describing "SSA-ish".

### 2.5 `vm/` — Verified, functional

| File | Purpose | State |
|------|---------|-------|
| `bytecode.hpp` | `Op` enum (32 opcodes), `Inst` (a/b/c), `Proto`, `BytecodeModule` | Implemented |
| `bytecode_emitter.cpp` | IR → bytecode emission, constant dedup, jump patching | Implemented |
| `bundle.hpp/cpp` | `.vxx` binary format (magic `VYX1`), save/load | Implemented |
| `vm.cpp` | Register-based VM interpreter, stack frames, runtime errors | Implemented |

**VM capabilities:** Integer/float/bool/string/array values, array ops (NewArray/Get/Set/Len), function calls with argument passing, `print` via runtime, jump-based control flow.

**VM gaps:** No garbage collector (values are variant copies, `shared_ptr` for array elements only), no bytecode validation, no bytecode versioning, no computed-goto dispatch (switch-based), no stack overflow protection, no debugger hooks.

### 2.6 `llvm/` — Stub / partially implemented

| File | Purpose | State |
|------|---------|-------|
| `llvm_emitter.hpp/cpp` | `emitLlvmIr(ir::Module)` → LLVM IR text | Partial |

**State:** Text-based LLVM IR emitter (not using LLVM C++ API). Only `main` function is meaningfully emitted; all other functions are emitted as `define i64 @name() { ret i64 0 }`. Integer constants and string constants supported; floats truncated to `add i64 0, 0`. Arrays, structs, calls to non-main functions, and control flow beyond straight-line code are not supported. **Not production-ready.**

**LLVM backend flag:** `VYX_BACKEND_LLVM=ON` finds LLVM via `find_package(LLVM CONFIG)` but the emitter does not link against LLVM libraries at all.

### 2.7 `driver/` — Verified, functional

| Command | State |
|---------|-------|
| `vyx --version` | Works |
| `vyx run <file.vyx>` | Works (module resolver + VM) |
| `vyx build <file.vyx> [-o out.vxx]` | Works |
| `vyx run-bundle <file.vxx>` | Works |
| `vyx --ast <file.vyx>` | Works |
| `vyx --ir <file.vyx>` | Works |
| `vyx --tokens <file.vyx>` | Works |
| `vyx --emit-llvm <file.vyx>` | Works (text emitter, subset) |

**Missing:** `vyx check`, `vyx fmt`, `vyx test`, `vyx repl`, `vyx disasm`, `vyx compile` (per Section 12 tooling list, several are not implemented but listed in README).

### 2.8 `runtime/` — Verified, minimal, Windows-specific

| File | Purpose | State |
|------|---------|-------|
| `alloc.c/h` | Bump-allocator pool (1 MiB), `vyxrt_alloc`/`vyxrt_free` (no-op) / `vyxrt_reset` | Implemented |
| `os.c/h` | `vyxrt_print_int`, `vyxrt_print_str`, `vyxrt_sleep_ms` | Implemented (Windows-only: `#include <windows.h>`, `Sleep`) |

**Gaps:** Bump allocator never reclaims memory (no GC), `vyxrt_free` is a no-op, Windows-only (no POSIX fallback), no string interning, no table/hash map runtime support.

### 2.9 `stdlib/` — Verified, small

| File | Contents | State |
|------|----------|-------|
| `core.vyx` | `max`, `min`, `abs`, `sign` (all `i32`) | Implemented |
| `io.vyx` | `println(text: string)` | Implemented |
| `memory.vyx` | `let version: string = "0.1.0"` | Implemented |

### 2.10 `tests/` — Verified, passing

| File | Coverage | State |
|------|----------|-------|
| `lexer_test.cpp` | Token kinds, strings, operators, comments | Implemented |
| `parser_test.cpp` | let/print, functions, if/else | Implemented |
| `module_test.cpp` | Module resolution, `.vxx` cache, circular imports | Implemented |
| `stdlib_test.cpp` | core.vyx exports (max/min/abs/sign) | Implemented |
| `test_main.cpp` | Runner + type error, VM run, bundle round-trip | Implemented |

**ctest:** 2 tests (`vyx-tests`, `hello-vm`), both pass. **Missing:** sema type tests, IR tests, VM execution tests beyond smoke, LLVM backend tests, error-message tests, boundary-case tests.

### 2.11 `examples/` — Verified

| File | Purpose | State |
|------|---------|-------|
| `hello.vyx` | Basic let/print/arithmetic | Works |
| `greet.vyx` | Function + string concat | Works |
| `import_test.vyx` | `import "greet.vyx"` | Works |
| `stdlib_demo.vyx` | stdlib `max`/`abs`/`sign` | Works |

---

## 3. Build & Tooling

- **Build system:** CMake 3.28+, Ninja generator, C++20 (`/permissive- /W4` on MSVC).
- **Targets:** `vyx-core` static lib, `vyx` CLI, `vyx-tests`, `vyxrt` runtime lib.
- **LLVM:** Optional (`-DVYX_BACKEND_LLVM=ON`), not linked, text emitter only.
- **Tests:** `ctest` from `build/release`, 2/2 pass.
- **vcpkg:** `.vcpkg.json` lists dependencies but none are actually linked in the current build (LLVM unused, tl-expected unused, doctest unused, tsl-robin-map unused).

---

## 4. Verified Working Features

1. Lexer with tokens, comments, string escapes, numbers.
2. Parser: let/import/return/if/block/assign, expressions with precedence.
3. Semantic analysis: name resolution, type inference, assignability, call arity.
4. IR lowering: AST → three-address IR.
5. Bytecode emission: IR → compact opcode stream + constant pool.
6. `.vxx` bundle: binary save/load with magic `VYX1`.
7. VM: register-based interpreter with frames, arrays, calls, print.
8. Module system: import resolution, `.vxx` cache, circular import detection, multi-module linking.
9. Stdlib: core (max/min/abs/sign), io (println), memory (version).
10. CLI: run/build/run-bundle/--ast/--ir/--tokens/--emit-llvm/--version.
11. Tests: lexer/parser/module/stdlib, ctest passes.

---

## 5. Incomplete / Broken / Missing Features

### Critical gaps (block language completeness)
1. **Loops now complete:** `while`, `do-while`, `for`, `break`, `continue` all implemented end-to-end.
2. **Enums now complete:** `enum Name { V1, V2, ... }` with `Enum.Variant` access implemented end-to-end (parser → sema → IR lowering → VM).
3. **No `union` types:** Only `struct` and `enum` composite types exist.
3. **No generics, unions, or optionals:** Type system is monomorphic primitives plus structs/arrays.
4. **No dictionary literals:** Arrays have surface syntax (`[a, b, c]`); dictionaries do not.
5. **LLVM backend is a stub:** Non-main functions return 0; floats broken; no calls/control flow.

### Quality gaps
6. **No garbage collector:** Bump allocator (1 MiB), `free` is a no-op. Memory leaks on long-running programs.
7. **No bytecode validation or versioning:** `.vxx` has magic only; no version field, no instruction verification.
8. **Runtime is Windows-only:** `os.c` uses `<windows.h>` and `Sleep`; no POSIX fallback.
9. **Missing tests:** No sema type tests, no IR tests, no VM execution tests, no LLVM tests, no error-message tests.
10. **Missing tooling:** `vyx check`, `vyx fmt`, `vyx test`, `vyx repl`, `vyx disasm`, `vyx compile` are listed in README but not implemented.

### Documentation gaps
11. **Design docs exist but need review:** All 10 documents under `docs/architecture/`, `docs/language/`, `docs/roadmap/` are written but have not been architecturally reviewed or approved.

---

## 6. Technical Debt

| Item | Detail |
|------|--------|
| `Type::operator==` | Compares only `kind`, ignores `name`. |
| Semantic `currentReturnType_` | Stored as `std::string`; comparison against `"void"`/`"auto"` is string-based, fragile. |
| IR `Constant` derivation | Derives from `std::variant`; works but non-idiomatic (slicing risk if copied by base). |
| `semantic.cpp` `print` handling | Hardcoded `call->callee == "print"` special case; not a general external-function mechanism. |
| LLVM emitter | Text-based, not LLVM C++ API; floats truncated; non-main functions stubbed. |
| `alloc.c` | 1 MiB fixed pool, no reclamation, not thread-safe. |
| `os.c` | Windows-only; `Sleep`/`<windows.h>`. |

---

## 7. Blueprint vs. Reality

The `.kilo/plans/1797345511679-vyx-compiler-blueprint.md` describes an arena-allocated AST with `std::variant` nodes, `tsl::robin_map` symbol table, interned structural types, SSA-ish IR, LLVM C++ API backend, computed-goto VM, optional ARC, and GC. **None of these are implemented.** The actual codebase uses:

- Virtual-node AST (not variant-based, not arena-allocated)
- `std::unordered_map` symbol table (not `tsl::robin_map`)
- Kind-enum `Type` (not interned structural types)
- Three-address IR (not SSA)
- Text-based LLVM stub (not LLVM C++ API)
- Switch-dispatch VM (not computed-goto)
- Bump allocator (not ARC, not GC)

The blueprint is aspirational; the implementation is a simpler, working subset.

---

## 8. Recommended Next Steps (per Section 17)

1. Submit `docs/` (10 design documents) for architectural review and approval.
2. **Wait for architectural approval before performing major rewrites.** No `for`/`do-while` loops, `break`/`continue`, `enum`, generics, GC, or LLVM backend rewrite should be implemented until the language spec and grammar are documented and approved.
3. After approval: add `for`/`do-while` loops, `break`/`continue`, `enum` types, garbage collector, LLVM backend stabilization, middle-end passes, tooling.
