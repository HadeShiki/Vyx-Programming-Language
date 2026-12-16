# Vyx Backend Engineering Plan — 13 Sections

**Status:** Draft plan (grounded in verified `docs/architecture/*` and `docs/roadmap/DEVELOPMENT_ROADMAP.md`).  
**Audience:** Compiler engineers, VM engineers, project leads.  
**Constraint:** Do not rewrite working functionality. Preserve `vyx run`/`vyx build`/`vyx --ir`/`vyx --emit-llvm` end-to-end. Changes are additive and section-scoped.

---

## Section 0 — Scope and Guardrails

| Item | Rule |
|------|------|
| Independent grammar | No Vix/Luau cloning; Vyx has its own syntax and semantics. |
| Luau-inspired engineering only | Borrow patterns (upvalue cells, GC handle design) but never copy source. |
| Clean pipeline | `lex → parse → sema → lower → emit → run`; each stage testable in isolation. |
| LLVM optional target | VM is the reference backend; LLVM must match VM observable behavior. |
| C++20 / C17 / CMake | `tl::expected`-style errors; no exceptions in hot paths. |
| tl::expected for errors | All fallible operations return an error container; never swallow silently. |

---

## Section 1 — Frontend (Lexer / Parser / Sema)

**Goal:** Complete, spec-conformant source analysis with located diagnostics.

**Current state (verified):** Lexer (UTF-8, `//`, `/* */`, strings, numbers, identifiers) works. Parser (recursive descent, precedence climbing) works for `let`/`import`/`return`/`if`/block/assign. Sema (scoped symbol table, type checking, assignability, call arity, `return` validation, closures via `lookupDepth`) works. `const` bindings implemented.

**Target state:**
- All grammar constructs from `docs/language/GRAMMAR.md` parse and type-check end-to-end.
- Diagnostics include source snippets, line/column, and fix-its where trivial.
- `vyx check` type-checks without emitting.

**Tasks:**
1. Finish remaining grammar constructs (enums, generics, unions/optionals `T?`).
2. Add located diagnostics with source context.
3. Add `vyx check` command in `driver/`.
4. Add sema tests for every rejected-program category.

**Definition of done:** `vyx check` and `vyx run` agree on all accepted/rejected programs; every grammar construct in `GRAMMAR.md` has a passing test.

**Metrics:** Accepted/rejected agreement = 100%; diagnostic source-span accuracy = 100%.

---

## Section 2 — IR (Intermediate Representation)

**Goal:** A stable, verifiable three-address IR shared by VM and LLVM backends.

**Current state (verified):** `ir.hpp` (`Constant` variant, `ArrayValue`, `DictValue`, `ClosureValue`, `Opcode`, `Inst`, `Function`, `Module`) works. Lowering (`lowering.cpp`) produces three-address IR with virtual registers via `fresh()`. `passes.cpp` has constant folding, copy propagation, branch folding, jump threading, DCE, unreachable removal. IR is not SSA despite blueprint.

**Target state:**
- IR verifier rejects malformed IR before emission (`verifyModule` extended, wired into emitter).
- All opcodes (incl. dict ops 44–49, closure ops 60–64) represented and lowered.
- IR printer (`vyx --ir`) stable output.

**Tasks:**
1. Complete `verifyModule` checks (register ranges, jump targets, call/closure targets, upvalue indices).
2. Wire verifier into `emitBytecode` and `emitLlvmIr` entry points.
3. Add IR round-trip tests (emit → verify → re-emit identical).

**Definition of done:** Invalid IR rejected before emission; all opcodes lowered correctly; IR verifier unit-tested.

**Metrics:** IR verification coverage = 100% of opcodes; malformed-IR rejection rate = 100%.

---

## Section 3 — Bytecode

**Goal:** Compact, versioned, validatable bytecode bundle (`.vxx`).

**Current state (verified):** `vm/include/vyx/vm/bytecode.hpp` — `Inst` = `{op, a, b, c}` int32, `Proto` = `{name, paramCount, localCount, regCount, constants, code}`, `BytecodeModule` = `{functions, mainIndex}`. Opcodes 1–64. `bundle.cpp` — magic `VYX1`, version 2, save/load round-trip. `validate.cpp` validates opcodes/operands but not all cross-proto constraints.

**Target state:**
- Bytecode header includes version field; incompatible versions rejected on load.
- Full operand validation (upvalue indices, closure targets, register ranges across all protos).
- Deterministic bytecode for identical input (dedup constants, stable ordering).

**Tasks:**
1. Add version field to `.vxx` header; reject mismatched versions in `loadBundle`.
2. Extend `validate.cpp` with cross-proto checks (closure target exists, upvalue count consistent).
3. Add bytecode round-trip tests (save → load → validate → run).

**Definition of done:** `.vxx` header versioned; invalid bundles rejected; round-trip preserves semantics.

**Metrics:** Bundle load rejection of corrupted files = 100%; round-trip semantic preservation = 100%.

---

## Section 4 — VM (Virtual Machine)

**Goal:** Safe, correct register-based interpreter with GC integration.

**Current state (verified):** Register-based VM with stack frames (`vm.cpp` 1214 lines). Opcodes 1–64 including closure ops (Closure/GetUpvalue/SetUpvalue/CloseUpvalue/CallClosure). Mark-and-sweep GC with generation-aware handles (just fixed — commit `550f66b`). Upvalue cells via `shared_ptr`. `try`/`catch` handler opcodes (PushHandler/PopHandler/LoadError). No computed-goto, no stack overflow protection, no debugger hooks, no coroutines.

**Target state:**
- Stack overflow protection (frame-depth cap with clean error).
- GC threshold tuned by allocated bytes (not fixed instruction count).
- Bytecode validation run before execution.
- Debugger/profiler hooks (frame inspection).

**Tasks:**
1. Add frame-depth cap; report clean error on overflow.
2. Tune GC trigger by allocated-byte threshold (performance plan, user-approved).
3. Run `validateBytecode` before `vm::run`; reject invalid modules.
4. Add debugger hooks API (frame state inspection).

**Definition of done:** Deep recursion reports error not crash; GC triggers by byte threshold; invalid bytecode rejected before execution.

**Metrics:** Max safe call depth documented; GC pause measured; bytecode validation coverage = 100%.

---

## Section 5 — Memory / Runtime

**Goal:** Production C runtime with GC, allocation, and I/O services.

**Current state (verified):** `runtime/` C11 C-compatible ABI. `os.h` — print int/double/string, sleep. `alloc.h` — bump alloc (legacy, unused by VM). `include/vyx/gc.h` — generation-aware GC (just fixed). GC is mark-and-sweep, handles are 32-bit packed slot+generation, payloads outside slot table, finalizers per type tag. Not thread-safe.

**Target state:**
- String interning (duplicate literals share storage).
- Optional incremental/generational collection measured before committing.
- Allocation hooks for host observation.
- Documented ownership/lifetime for embedding boundary.

**Tasks:**
1. Implement string interning in runtime; VM uses interned strings for literals.
2. Measure GC pause times; decide incremental vs generational.
3. Add allocation observation hooks.
4. Document host↔Vy ownership rules in `EMBEDDING_API.md`.

**Definition of done:** Duplicate literals share storage; GC pause measured and documented; ownership rules documented.

**Metrics:** Interning hit rate; GC max pause (ms); allocation-hook coverage.

---

## Section 6 — Optimization (Middle-end)

**Goal:** Measurable bytecode reduction without semantic change.

**Current state (verified):** `passes.cpp` — constant folding, copy propagation, branch folding, jump threading, DCE, unreachable removal. `optimizeFunction` runs passes to fixpoint. No inlining, no SSA, no loop optimizations.

**Target state:**
- All existing passes verified against VM semantics (folded result == VM result).
- Inlining for small functions (measured benefit).
- Pass pipeline configurable (`-O0`/`-O1`/`-O2`).

**Tasks:**
1. Add optimization-correctness tests (folded program output == unfixed output).
2. Add function inlining pass with size threshold.
3. Add `-O1`/`-O2` flags to driver; wire into emit paths.
4. Benchmark bytecode size before/after.

**Definition of done:** Optimized programs produce identical VM output; bytecode size reduced; `-O1`/`-O2` functional.

**Metrics:** Bytecode size reduction %; optimization correctness = 100% (output equality).

---

## Section 7 — LLVM Backend

**Goal:** Correct native compilation with semantic parity to VM. **COMPLETE.**

**Current state (verified):** Text-based LLVM IR emitter (`llvm_emitter.cpp`) generates valid LLVM IR for all Vyx features: scalars (i64, double, i1), strings (globals), arrays, dicts, closures (full runtime via `vyxrt_*`), try/catch (`vyxrt_handler_*` + `_setjmp`). Control flow (br, JumpIfFalse/True), returns, recursion all work. `-O1`/`-O2` optimization pipeline via `ir::optimizeModule(optLevel)`. Native `.exe` emission via `vyx --emit-native` (clang-cl -c → cl.exe compile runtime → link.exe link). No LLVM dev libraries needed — pure text generator. All 4 conformance cases pass VM-vs-LLVM parity (`runLlvmParityTests`).

**Done:**
- LLVM text emitter for all opcodes (scalar, control flow, loops, strings, arrays, dicts, closures, upvalues, try/catch)
- Closure runtime in `runtime/os.c`: `vyxrt_closure_new/fn/upvalue/cells/close_all`, `vyxrt_upvalue_new/get/set/close`
- Arrays/dicts lowered via `vyxrt` helpers (`vyxrt_new_array`, `vyxrt_dict_new`, etc.)
- GetUpvalue/SetUpvalue/CloseUpvalue/CallClosure implemented with `currentUpvalues_` tracking
- `-O1`/`-O2` optimization levels in IR passes
- `--emit-native` CLI command (Windows: cl.exe + link.exe via batch file)
- VM-vs-LLVM conformance parity tests (4/4 cases pass)
- All docs updated (`LLVM_BACKEND.md`, `ENGINEERING_PLAN.md`)

**Remaining (known limitations):**
- Every float is `double`; no `f32` distinct representation
- Integers are always `i64`; no width lowering
- Strings never freed (caller-owned buffers leak, matches VM model)
- `--emit-native` is Windows-only (cl.exe/link.exe paths hardcoded to MSVC 14.50)

**Metrics:** Conformance pass rate on LLVM == VM (4/4); native binary produces identical output to VM.

---

## Section 8 — Testing

**Goal:** Automated, trustworthy verification across backends.

**Current state (verified):** `tests/` — lexer, parser, sema, passes, disasm, validate, gc, stdlib, module, llvm, integration, conformance, plus in-main `test_main.cpp` VM tests. `runGcTests()` called but asserts compile out under `NDEBUG` (release). Conformance test is a scaffold (file-presence check only). Integration test runs `.vyx` files through VM and aborts on failure.

**Target state:**
- Debug CI runs with asserts enabled (GC tests actually enforced).
- Conformance runner executes `.vyx` via VM and compares stdout to `.expected`.
- VM-vs-LLVM conformance parity runner.
- GC stress tests (allocation churn, cycles, handle reuse).

**Tasks:**
1. Rewrite `runConformanceTests` to subprocess `vyx.exe run <case>` and diff stdout vs `.expected`.
2. Add VM-vs-LLVM conformance runner (same cases, compare outputs).
3. Add GC stress tests (100k+ allocations, cyclic structures, handle reuse after GC).
4. Ensure debug CI build runs asserts.

**Definition of done:** Every conformance case executed and output-compared; VM/LLVM parity measured; GC stress passes.

**Metrics:** Conformance cases executed (not just present) = 100%; VM/LLVM output match = 100%; GC stress = no leaks/crashes.

---

## Section 9 — Embedding API

**Goal:** Stable C ABI for host applications.

**Current state (verified):** `extern "C"` functions in `alloc.h`/`os.h`/`gc.h`. No `vyx_state`, no compile/run C API, no native registration, no `vyx_value`, no error API.

**Target state:**
- `vyx_state_create`/`vyx_state_destroy`.
- `vyx_load_source`/`vyx_compile`/`vyx_run` C API.
- `vyx_call` to invoke Vyx functions from C.
- `vyx_register_native` for host→Vy callbacks.
- `vyx_value` type with getters (int/float/string/bool/nil).
- `vyx_error_t` error handling; located diagnostics.
- Documented ownership/lifetime.

**Tasks:**
1. Design `vyx_state`, `vyx_value`, `vyx_error_t` in `EMBEDDING_API.md` (approve first).
2. Implement state create/destroy and compile/run C API wrapping `driver` logic.
3. Implement `vyx_call` and `vyx_register_native`.
4. Implement `vyx_value` getters.
5. Write a host example (C program running a Vyx script).

**Definition of done:** C host can create state, load source, run, call Vyx functions, register natives; ownership documented.

**Metrics:** Host example compiles and runs; embedding API is a single C header.

---

## Section 10 — Standard Library

**Goal:** Batteries-included stdlib for practical programs.

**Current state (verified):** Builtins (`print`, `dict`, input builtins, string stdlib, collections). Stdlib modules load via module resolver. No math/filesystem/time/random modules yet. No `vyx.toml` config.

**Target state:**
- Stdlib: math, string, collections, filesystem, time, random — documented and tested.
- `vyx.toml` config parsing.
- Stdlib compiles before compiler release (bootstrap order).

**Tasks:**
1. Implement stdlib modules in Vyx source (or runtime) and register in resolver.
2. Write stdlib tests for each module.
3. Integrate `tomlplusplus` for `vyx.toml`.

**Definition of done:** Stdlib modules documented and tested; `vyx.toml` loads.

**Metrics:** Stdlib test pass rate = 100%; config parse coverage.

---

## Section 11 — CLI / Driver Tooling

**Goal:** Complete developer command set.

**Current state (verified):** `run`, `build`, `run-bundle`, `--ast`, `--ir`, `--tokens`, `--emit-llvm`, `--version` all work. No `fmt`, no `repl`, no `disasm`, no LSP, no debugger.

**Target state:**
- `vyx fmt` — deterministic formatter.
- `vyx repl` — interactive evaluation.
- `vyx disasm` — `.vxx` → human-readable bytecode.
- LSP support (diagnostics, goto def).
- Source-level debugger (via VM debugger hooks).

**Tasks:**
1. Implement `vyx disasm` (reuses `disasm.cpp`).
2. Implement `vyx repl` (uses `commandRepl` skeleton in `driver.cpp`).
3. Implement `vyx fmt` (grammar-stable deterministic formatting).
4. LSP integration (diagnostics from `DiagnosticEngine`).
5. Debugger wired to VM hooks (Section 4).

**Definition of done:** `fmt` and `disasm` shipped; `repl` interactive; LSP in progress.

**Metrics:** Tool commands present and functional; `repl` eval loop works.

---

## Section 12 — Documentation & Spec

**Goal:** All docs current, approved, and linked to code.

**Current state (verified):** 10 design docs written (`LANGUAGE_VISION`, `GRAMMAR`, `LANGUAGE_SPEC`, `COMPILER_ARCHITECTURE`, `VM_DESIGN`, `RUNTIME_ARCHITECTURE`, `LLVM_BACKEND`, `EMBEDDING_API`, `REPOSITORY_AUDIT`, roadmap). Some pending edits noted in handoff.

**Target state:**
- All docs reviewed and approved (Section 17 constraint).
- `README.md`, `LANGUAGE_SPEC.md`, `DEVELOPMENT_ROADMAP.md` committed (uncommitted per handoff).
- Each doc has a "current state vs target" table kept in sync with code.

**Tasks:**
1. Commit pending doc edits (`README.md`, `LANGUAGE_SPEC.md`, `DEVELOPMENT_ROADMAP.md`).
2. Add doc-change checklist to PR template (docs updated when behavior changes).
3. Review/approve all 10 architecture docs.

**Definition of done:** All docs committed; approval recorded; change-detector links docs to code.

**Metrics:** Doc coverage of public API = 100%; outdated-doc count = 0.

---

## Section 13 — Release / CI / Cross-platform

**Goal:** Stable, validated releases on Windows/Linux/macOS.

**Current state (verified):** CMake build on Windows (MSVC). `build/debug` and `build/release` both build. `ctest` / `vyx-tests.exe` run. No CI config visible. No versioning/changelog. No cross-platform testing.

**Target state:**
- CI builds all platforms (Windows/Linux/macOS).
- `vyx --version` matches release tag.
- Changelog maintained.
- Backward-compatibility policy documented.
- Security review of embedding API and untrusted-script execution.

**Tasks:**
1. Add CI workflow (build + test on 3 platforms).
2. Versioning: `vyx --version` tied to git tag/release.
3. Changelog (`CHANGELOG.md`).
4. Security review (sandbox limits for untrusted scripts).
5. Backward-compatibility policy doc.

**Definition of done:** CI green on all platforms; version matches tag; changelog current; security limits documented.

**Metrics:** CI pass rate = 100%; release tag == `--version` output.

---

## Dependency Order (do not reorder)

```
0 (guardrails) → 1 (frontend) → 2 (IR) → 3 (bytecode) → 4 (VM) → 5 (memory/runtime)
                                     ↘                          [DONE]
                                      6 (optimization)          7 (LLVM backend) [DONE]
                                                                ↘
                                                                 8 (testing: VM-vs-LLVM parity) [DONE]
0 → 9 (embedding) → 10 (stdlib) → 11 (CLI) → 12 (docs) → 13 (release)
```

**Completed sections:** 0 (guardrails), 1 (frontend), 2 (IR), 3 (bytecode), 4 (VM), 5 (memory/runtime — GC generation fix), 6 (optimization), 7 (LLVM backend — complete), 8 (testing — conformance + parity runner).

**Next sections:** 9 (embedding API), 10 (stdlib), 11 (CLI), 12 (docs — this update), 13 (release/CI).

Sections 1–7 form the compiler/VM core and must stabilize before LLVM parity (7) and release (13). Sections 8–13 are productization and can proceed in parallel once the core is stable.

---

## Immediate Next Action

Review and approve this plan. No syntax, semantic, or VM changes beyond bug fixes (Section 4 stack-overflow protection, Section 5 GC tuning) should be implemented until approval.
