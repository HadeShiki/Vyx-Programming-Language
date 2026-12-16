# Vyx Development Roadmap

**Status:** Active implementation (architecture documents approved).  
**Audience:** Project leads, compiler engineers.  
**Constraint:** Per Section 17 of the master prompt, no major rewrites until architecture documents (`LANGUAGE_SPEC.md`, `GRAMMAR.md`, `COMPILER_ARCHITECTURE.md`, `VM_DESIGN.md`, `RUNTIME_ARCHITECTURE.md`, `LLVM_BACKEND.md`, `EMBEDDING_API.md`) are reviewed and approved.

---

## Phase 0 — Repository Audit (complete)

| Item | Status |
|------|--------|
| Architecture understood | Done (`REPOSITORY_AUDIT.md`) |
| Incomplete components identified | Done |
| Technical debt cataloged | Done |
| Baseline established | Done (ctest 2/2, build passes) |
| Documentation started | Done (vision, grammar, spec, architecture docs written) |

---

## Phase 1 — Language Foundation

Goal: Define Vyx's independent identity and close the most significant grammar gaps.

| # | Task | Dependencies | Definition of done |
|---|------|--------------|-------------------|
| 1.1 | Approve `LANGUAGE_VISION.md` + `GRAMMAR.md` + `LANGUAGE_SPEC.md` | — | Architect sign-off |
| 1.2 | Add `while`/`for` loops + `break`/`continue` | Grammar approved | Lexer/parser/sema/VM handle loops; tests pass |
| 1.3 | Add `struct` + field access (`GetField`/`SetField`) | Grammar approved | No more "not implemented" runtime errors |
| 1.4 | Add array/dictionary literal syntax | Grammar approved | Surface syntax compiles to `NewArray` |
| 1.5 | Add `const` / immutable bindings | Grammar approved | Sema rejects reassignment of `const` |
| 1.6 | Add error handling (`try`/`catch` or `Result`) | Grammar approved | Specified error semantics implemented |
| 1.7 | Add closures (`fn (params) { body }`) | Grammar approved | Closures capture enclosing scope by reference; `CallClosure` VM opcode |
| 1.8 | Add `do-while` loop | Grammar approved | `do { } while (cond);` compiles and runs |

**Exit criteria:** Programs with loops, structs, arrays, and literals compile and run correctly in the VM.

---

## Phase 2 — Compiler Core

Goal: Stabilize the compiler pipeline; add type-system features; no architecture rewrite.

| # | Task | Dependencies | Definition of done |
|---|------|--------------|-------------------|
| 2.1 | Add generics / type parameters | Spec approved | `fn id<T>(x: T): T` type-checks |
| 2.2 | Add unions / optionals (`T?`) | Spec approved | `x?: T` compiles; nil-checked access |
| 2.3 | Improve diagnostics (fix-its, source snippets) | — | Located diagnostics with context |
| 2.4 | Add IR verifier | — | Invalid IR rejected before emission |
| 2.5 | Add middle-end passes (constant folding, DCE) | IR stable | Measurable bytecode reduction; tests pass |
| 2.6 | Add `vyx check` command | — | Type-checks without emitting |

**Exit criteria:** `vyx check` and `vyx run` agree on all accepted/rejected programs; IR verifier catches malformed IR.

---

## Phase 3 — Virtual Machine

Goal: Make the VM safe for long-running and embedded use.

| # | Task | Dependencies | Definition of done |
|---|------|--------------|-------------------|
| 3.1 | Add garbage collector or replace bump allocator | Runtime architecture decision | No memory exhaustion on long-running loops |
| 3.2 | Add bytecode validation | — | `.vxx` loading rejects bad opcodes/operands |
| 3.3 | Add bytecode versioning | — | `.vxx` header has version field; incompatible versions rejected |
| 3.4 | Add stack overflow protection | — | Deep recursion reports error, not crash |
| 3.5 | Add debugger/profiler hooks | — | Host can inspect frames, set breakpoints |
| 3.6 | Profile dispatch; evaluate computed-goto | — | Documented dispatch cost; optional faster dispatch |

**Exit criteria:** VM runs a long-running loop (100k+ iterations) without memory exhaustion; invalid `.vxx` rejected cleanly.

---

## Phase 4 — Runtime and Standard Library

Goal: Complete runtime and stdlib for practical use.

| # | Task | Dependencies | Definition of done |
|---|------|--------------|-------------------|
| 4.1 | POSIX runtime (`os.c` for Linux/macOS) | — | Builds and runs on non-Windows |
| 4.2 | String interning | — | Duplicate literals share storage |
| 4.3 | Stdlib: math, string, collections, filesystem, time, random | — | Modules documented and tested |
| 4.4 | `vyx.toml` config parsing | — | `tomlplusplus` integrated; config loads |
| 4.5 | Embedding API (`vyx_state`, `vyx_value`, native registration) | `EMBEDDING_API.md` approved | C host can create state, run source, call Vyx functions |

**Exit criteria:** Stdlib modules documented and tested; embedding API compiles as C header; host example runs a Vyx script.

---

## Phase 5 — Performance

Goal: Profile-driven optimization; no premature optimization.

| # | Task | Dependencies | Definition of done |
|---|------|--------------|-------------------|
| 5.1 | Add benchmark suite | — | Microbenchmarks for VM dispatch, array ops, calls |
| 5.2 | Profile VM hot paths | Benchmarks exist | Identify top 3 hot paths |
| 5.3 | Optimize top hot path | Profile data | Measurable improvement; no regressions |
| 5.4 | Optimize allocations | GC/allocator work | Fewer allocations in tight loops |

**Exit criteria:** Benchmarks show no regressions; at least one hot path optimized with measured improvement.

---

## Phase 6 — LLVM Backend

Goal: Correct native compilation with semantic parity to VM.

| # | Task | Dependencies | Definition of done |
|---|------|--------------|-------------------|
| 6.1 | Replace text emitter with LLVM C++ API | `LLVM_BACKEND.md` approved | `llvm::IRBuilder`-based emission |
| 6.2 | Lower all IR opcodes to LLVM | — | Arithmetic, calls, control flow, arrays, closures |
| 6.3 | Emit object + link with lld | — | Native executable runs correctly |
| 6.4 | O2 optimization pipeline | — | `-O2` pass manager applied |
| 6.5 | Conformance parity with VM | VM stable | Same test programs pass on both backends |

**Exit criteria:** LLVM backend generates correct native executables; semantic parity with VM for all conformance tests.

---

## Phase 7 — Developer Tooling

Goal: Round out the developer experience.

| # | Task | Dependencies | Definition of done |
|---|------|--------------|-------------------|
| 7.1 | `vyx fmt` formatter | Grammar stable | Deterministic formatting |
| 7.2 | `vyx repl` | Parser stable | Interactive evaluation |
| 7.3 | `vyx disasm` | — | `.vxx` → human-readable bytecode |
| 7.4 | LSP support | Grammar stable | Editor integration (diagnostics, goto def) |
| 7.5 | Debugger | VM debugger hooks | Source-level stepping |

**Exit criteria:** At least `fmt` and `disasm` shipped; LSP in progress.

---

## Phase 8 — Production Readiness

Goal: Stability, compatibility, security, release.

| # | Task | Definition of done |
|---|------|-------------------|
| 8.1 | Cross-platform testing (Windows, Linux, macOS) | CI builds all platforms |
| 8.2 | Security review (embedding API, untrusted scripts) | No sandbox escapes; documented limits |
| 8.3 | Performance validation | Benchmarks meet targets |
| 8.4 | Release engineering (versioning, changelog) | `vyx --version` matches release tag |
| 8.5 | Backward compatibility policy | Documented breaking-change process |

---

## Risks and Trade-offs

| Risk | Mitigation |
|------|------------|
| LLVM API drift across vcpkg baseline | Pin `builtin-baseline` after first LLVM success |
| MSVC C++20 conformance gaps | Avoid bleeding-edge features; verify `/permissive-` |
| `lld` vs `link.exe` on Windows | Test both in CI |
| Stdlib bootstrap order | Compiler first, then stdlib compile |
| GC pause times in game loops | Optional GC; RAII default; measure before committing |
| Syntax drift from Vix/Luau | Enforce independent grammar; review all new tokens |

---

## Immediate Next Action

Review and approve the documentation set (`docs/language/*`, `docs/architecture/*`). No syntax, semantic, or VM changes beyond bug fixes should be implemented until approval.
