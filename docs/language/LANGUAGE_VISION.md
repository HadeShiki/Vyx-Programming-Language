# Vyx Language Vision

**Status:** Proposed (awaiting architectural approval).  
**Relationship to implementation:** Describes the intended direction; does not describe current grammar exactly.  
**Audience:** Language architect, compiler engineers, reviewers.

---

## 1. Identity Statement

Vyx is an independent, statically-typed, gradually-typed scripting language designed for embedding in applications and game engines. It is **not** Vix, **not** Luau, and **not** a clone of either. Luau is referenced only for runtime engineering philosophy (fast bytecode VM, register-based execution, gradual typing experience, embedding friendliness, developer tooling). Vyx defines its own syntax, grammar, semantics, standard library, and runtime.

## 2. Design Pillars

| Pillar | Meaning |
|--------|---------|
| Independent syntax | Vyx keywords, operators, punctuation, and grammar are designed for Vyx. No Vix carryover. Luau is inspiration only, never a template. |
| Gradual typing | Type annotations are optional where inference is sound; required where the implementation cannot verify safety. Types are checked statically where possible, errors are located diagnostics. |
| Embeddable first | C-compatible embedding API, small runtime, fast startup, predictable memory. The language remains general-purpose; no game-engine behavior leaks into the core. |
| Backend consistency | VM and LLVM backends must produce identical observable behavior for the same program. No silent semantic divergence. |
| Correctness before optimization | Features are implemented correctly and tested before being optimized. |

## 3. What Vyx Is Not (explicit non-goals for MVP)

- **Not Vix:** No Vix syntax, keywords, operators, or naming conventions are inherited.
- **Not Luau:** No Luau grammar is copied. Luau's `if` without parentheses, `then`, `end`, `local`, `function`, `::`, `?`, etc. are not adopted merely because Luau has them.
- **Not a systems language:** No manual memory management in safe code, no raw pointers exposed to Vyx programs, no inline assembly.
- **Not a REPL-first language:** A REPL is a tool, not a language design driver.

## 4. Core Semantic Commitments (subject to spec)

- Variables are block-scoped by default; `let` declares, assignment mutates.
- Functions are first-class values; closures capture by reference to enclosing scope.
- `nil` is a distinct value (not `0`, not `false`, not empty string).
- Arrays are homogeneous, bounds-checked, growable collections.
- Strings are immutable UTF-8.
- Integer division by zero is a runtime error; integer overflow is defined (wrap or trap, TBD in spec).
- Modules are imported by path; circular imports are errors.
- Errors are located diagnostics with source context; no silent failures.

## 5. Syntax Direction (principles only, not final grammar)

- Block structure with explicit delimiters (braces `{}`), not significant whitespace.
- Statements terminated by semicolons `;` (or optional where unambiguous — TBD).
- Function declarations use a dedicated keyword; anonymous functions use a distinct, readable form.
- Type annotations appear after a colon `: Type`, separated from the value.
- Comparison and logical operators use distinct tokens (`==`, `!=`, `&&`, `||`), not overloaded symbols.
- Import paths are string literals: `import "module.vyx";`.

**No tokens or constructs are finalized.** The grammar document (`docs/language/GRAMMAR.md`) will define exact syntax after this vision is approved.

## 6. Type System Direction

- Primitive types: `nil`, `bool`, `int`, `float`, `string`.
- Composite types: `array<T>`, `struct`, `fn(...) -> R`.
- Optional/nullable: `T?` where justified (TBD in spec).
- No implicit narrowing conversions; explicit casts only.
- Type inference for `let` initializers; annotations required for function parameters and return types where inference is ambiguous.

## 7. Runtime Direction

- Register-based bytecode VM for fast startup and interpretation.
- Optional native compilation via LLVM backend (semantic parity with VM required).
- Memory: RAII-style deterministic cleanup where possible; tracing GC considered for cyclic structures (decision pending).
- No global interpreter lock assumed; embedding host controls concurrency model.

## 8. Relationship to Luau

Luau informs: bytecode VM architecture, register-based execution, gradual typing UX, embedding, fast startup, developer tooling. Luau does **not** inform: syntax tokens, keyword names, statement terminators, block delimiters, or standard library function names where a Vyx-specific alternative exists.

## 9. Approval Checklist

Before any of the above is treated as settled:

- [ ] Language vision reviewed and approved by architect.
- [ ] `GRAMMAR.md` written and reviewed.
- [ ] `LANGUAGE_SPEC.md` written and reviewed.
- [ ] No syntax or semantic change is implemented until the above are approved.
