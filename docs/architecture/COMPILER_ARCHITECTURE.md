# Compiler Architecture

**Status:** Documented current state (verified against source) + target state markers.  
**Audience:** Compiler engineers.

---

## 1. Pipeline Overview

```
Source (.vyx)
    │
    ▼
SourceManager / SourceBuffer        (UTF-8 text + line/column map)
    │
    ▼
Lexer                               (hand-written, token stream)
    │
    ▼
Parser                              (recursive descent → AST)
    │
    ▼
AST                                 (virtual BaseExpr/BaseStmt nodes)
    │
    ▼
Semantic Analysis                   (symbol table, type checking, resolution)
    │
    ▼
IR Lowering                         (AST → Vyx three-address IR)
    │
    ▼
Bytecode Emitter                    (IR → VM opcodes + constant pool)
    │
    ▼
Bytecode Emitter                    (IR → VM opcodes + constant pool)
    │
    ▼
.vxx bundle / VM Interpreter       (register-based execution)
```

Two backends consume the same IR:

- **Backend A (VM):** IR → bytecode → `.vxx` → register-based C++ VM interpreter (working).
- **Backend B (LLVM):** IR → LLVM IR text (fully working text emitter; all scalar, control flow, strings, arrays, dicts, closures, upvalues, try/catch opcodes lowered; links against `vyxrt` natives; `--emit-native` builds a `.exe` on Windows via clang-cl + MSVC link).

---

## 2. Component Responsibilities

### 2.1 `support/` — Foundation

| Module | Responsibility |
|--------|----------------|
| `SourceBuffer` | Holds source text; maps byte offset → line/column; provides `lineText`. |
| `DiagnosticEngine` | Collects errors/warnings with source locations; renders located diagnostics. |
| `Result<T>` | Error-propagation container (tl::expected-style); currently unused. |
| `SourceLocation` | `{line, column, offset}` attached to every token and AST node. |

### 2.2 `frontend/` — Source → AST

| Module | Responsibility | State |
|--------|----------------|-------|
| `Lexer` | UTF-8 scanning: keywords, comments (`//`, `/* */`), strings (`\n \t \" \\`), numbers, identifiers | Working |
| `Parser` | Recursive descent; `let`/`import`/`return`/`if`/block/assign; precedence-climbing expressions | Working |
| `AST` | `BaseExpr`/`BaseStmt` virtual hierarchy; `LiteralExpr` holds `variant<monostate,bool,int64,double,string>` | Working |
| `ast_printer` | `vyx --ast` dump | Working |

**Ownership:** AST nodes are `std::unique_ptr`; parser owns them until passed to semantic analyzer.

### 2.3 `sema/` — AST → Checked AST

| Module | Responsibility | State |
|--------|----------------|-------|
| `SymbolTable` | Scoped hash-map symbol table; slot allocation for locals | Working |
| `type` | `TypeKind` enum; `isAssignableTo`; `typeName`; type name resolution | Working (primitives, structs, enums) |
| `semantic` | Name resolution, type inference, assignability checks, call arity, `return` validation | Working (structs, arrays, while loops) |
| `closures` | Upvalue capture analysis via `SymbolTable.lookupDepth`; closures registered as module functions | Implemented |
| `module_resolver` | Import resolution (source-relative + search paths), `.vxx` cache, circular import detection, multi-module linking | Working |

**Ownership:** Semantic analyzer mutates AST in place (fills `resolvedSlot`, `resolvedFunction`, `index`, `maxSlots`).

### 2.4 `ir/` — Checked AST → Vyx IR

| Module | Responsibility | State |
|--------|----------------|-------|
| `ir.hpp` | `Constant` (variant), `ArrayValue`, `Opcode`, `Inst`, `Function`, `Module` | Working |
| `lowering.cpp` | AST → three-address IR (register allocation via `fresh()`) | Working |
| `ir_printer.cpp` | `vyx --ir` dump; `opcodeName` | Working |

**IR characteristics:** Three-address code; virtual registers; constant pool per function; jump targets patched during bytecode emission. Not SSA despite blueprint describing "SSA-ish".

**Opcodes:** Constant, Load, Store, Add/Sub/Mul/Div/Mod, Negate, Not, Equal/NotEqual, Less/Greater/LessEqual/GreaterEqual, And/Or, NewArray, ArrayGet/ArraySet/ArrayLen, GetField/SetField, Jump/JumpIfFalse/JumpIfTrue, Call, Print, Return, Closure/GetUpvalue/SetUpvalue/CloseUpvalue/CallClosure, ReadFile/WriteFile, StrLen/StrCharAt/StrSubstr/StrContains/StrIndexOf/StrSplit, ArraySlice, Move, DictNew/DictGet/DictSet/DictHas/DictLen/DictKeys, PushHandler/PopHandler/LoadError, ExitCall, ReadLine/ReadInt/ReadDouble, CallNative.

### 2.5 `vm/` — IR → Bytecode → VM

| Module | Responsibility | State |
|--------|----------------|-------|
| `bytecode_emitter` | IR → bytecode `Inst` stream; constant dedup; jump patching | Working |
| `bundle` | `.vxx` binary format (magic `VYX1`); save/load | Working |
| `vm` | Register-based interpreter; stack frames; runtime values; runtime errors | Working |

**Bytecode `Op` (61 defined, up to `CallNative = 65`):** PushConst, PushReg, LoadLocal, StoreLocal, Add/Sub/Mul/Div/Mod, Negate, Not, Equal/NotEqual, Less/Greater/LessEqual/GreaterEqual, And/Or, NewArray, ArrayGet/ArraySet/ArrayLen, GetField/SetField, Jump/JumpIfFalse/JumpIfTrue, Call, Print, Return, Halt, ReadLine/ReadInt/ReadDouble, StrLen/StrCharAt/StrSubstr/StrContains/StrIndexOf/StrSplit, ArraySlice, Move, DictNew/DictGet/DictSet/DictHas/DictLen/DictKeys, PushHandler/PopHandler/LoadError, ExitCall, ReadFile/WriteFile, Closure/GetUpvalue/SetUpvalue/CloseUpvalue/CallClosure, CallNative.

**VM values:** `ir::Constant` = `variant<monostate,bool,int64,double,string,ClosureValue,ArrayValue,DictValue>`. `ClosureValue` is a function index plus upvalue cells; frames may hold upvalue cell vectors shared with creating frames.

### 2.6 `llvm/` — IR → LLVM IR text

| Module | Responsibility | State |
|--------|----------------|-------|
| `llvm_emitter` | `emitLlvmIr(ir::Module)` → LLVM IR text | Fully working text emitter |

**State:** Text-based emitter (not LLVM C++ API); does not link against LLVM libraries. Emits all IR opcodes: scalars (`i64`, `double`, `i1`), strings (private globals + `vyxrt_concat`), arrays/dicts/closures via `vyxrt_*` helpers, control flow (`br`, `JumpIfFalse`/`JumpIfTrue`), calls, recursion, closures (upvalue cells, close-all), try/catch (`vyxrt_handler_*` + `_setjmp`), and `CallNative` for Vyx-registered native functions. Integers are `i64`, floats are `double`, booleans are `i1`. Output is valid IR accepted by `clang`/`clang-cl`.

Native `.exe` emission (`--emit-native`) is Windows-only: `clang-cl -c` the IR to an object, compile `runtime/os.c` + `runtime/llvm_helpers.cpp` with `cl.exe`, link with `link.exe`. Known limitations: every float is `double`; integers always `i64`; strings are caller-owned buffers that leak (matching the VM model); `--emit-native` is Windows-only.

### 2.7 `driver/` — CLI

| Command | Responsibility | State |
|---------|----------------|-------|
| `run` | Load program via module resolver → VM | Working |
| `build` | Load program → save `.vxx` bundle | Working |
| `run-bundle` | Load `.vxx` → VM | Working |
| `--ast` | Lex+parse → AST dump | Working |
| `--ir` | Lex+parse+sema → IR dump | Working |
| `--tokens` | Lex → token dump | Working |
| `--emit-llvm` | Lex+parse+sema → LLVM IR text | Working (stub emitter) |
| `--version` | Print version | Working |

---

## 3. Data Flow (verified)

1. `driver::commandRun(path)` creates `ModuleResolver` with search paths `{".", "stdlib/"}`.
2. `resolver.loadProgram(path)` → `loadIrProgram` collects modules via DFS (`collectSources`), parsing each import.
3. Pass 1 assigns global function indices across all modules (main module first).
4. Pass 2 compiles each module: lex → parse → sema → lower → emit bytecode, with external function indices.
5. Bytecodes are merged; `Call` instruction indices are remapped by name via `indexByName` + `retargetCalls`.
6. `vm::Vm::run(merged)` executes from `mainIndex` with stack frames.

---

## 4. Gaps vs. Blueprint

The `.kilo/plans/1797345511679-vyx-compiler-blueprint.md` describes: arena-allocated variant-based AST, `tsl::robin_map` symbol table, interned structural types, SSA-ish IR, middle-end passes (const fold/DCE/inlining), LLVM C++ API backend, computed-goto VM, optional ARC. **None of these are implemented.** The actual implementation uses virtual-node AST, `std::unordered_map` symbol table, kind-enum types, three-address IR, no middle-end passes, text-based LLVM stub, switch-dispatch VM, bump allocator.

---

## 5. Recommended Architectural Order (per Section 17)

Do not rewrite the compiler for cleanliness. Preserve working functionality. In order:

1. `docs/` (10 design documents) written and committed; architectural approval granted.
2. Loops complete: `while`, `do-while`, `for`, `break`, `continue` all implemented end-to-end.
3. Enums complete: `enum Name { V1, V2, ... }` with `Enum.Variant` access implemented end-to-end.
4. Next: garbage collector, LLVM backend stabilization, middle-end passes, tooling.
