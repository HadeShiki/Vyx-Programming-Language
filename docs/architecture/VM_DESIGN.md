# VM Design

**Status:** Documented current state (verified) + target design markers.  
**Audience:** VM engineers, performance analysts.

---

## 1. VM Architecture (current, verified)

### 1.1 Execution model

- Register-based virtual machine with stack frames.
- Each frame: `proto` (function being executed), `ip` (instruction pointer), `locals`, `regs`, `stack` (operand stack for calls), `returnReg`.
- Values: `ir::Constant` = `variant<monostate,bool,int64,double,string,ClosureValue,ArrayValue,DictValue>`.
- Dispatch: `switch` on `Op` opcode (not computed-goto).
- Loop: `while (!frames.empty())`; pop frame when `ip >= code.size()`; `Halt` returns `true`.

### 1.2 Bytecode format

Each `Inst` = `{op (uint8), a (int32), b (int32), c (int32)}`. Each `Proto` = `{name, paramCount, localCount, regCount, constants (vector<Constant>), code (vector<Inst>)}`. `BytecodeModule` = `{functions, mainIndex}`.

### 1.3 Opcodes (61 defined, up to `CallNative = 65`)

| Op | Operands | Semantics |
|----|----------|-----------|
| PushConst | a=dst, b=constIndex | Load constant into register |
| PushReg | a=src | Push register onto operand stack |
| LoadLocal | a=dst, b=slot | Load local variable into register |
| StoreLocal | a=valueReg, b=slot | Store register into local variable |
| Add/Sub/Mul/Div/Mod | a=dst, b=left, c=right | Arithmetic (int/float/string for +) |
| Negate | a=dst, b=operand | Arithmetic negation |
| Not | a=dst, b=operand | Logical negation |
| Equal/NotEqual | a=dst, b=left, c=right | Equality (with array deep compare) |
| Less/Greater/LessEqual/GreaterEqual | a=dst, b=left, c=right | Numeric comparison |
| And/Or | a=dst, b=left, c=right | Short-circuit logical (truthiness-based) |
| NewArray | a=dst, b=size | Allocate array of `nil` elements |
| ArrayGet | a=dst, b=array, c=index | Read array element |
| ArraySet | a=array, b=index, c=value | Write array element |
| ArrayLen | a=dst, b=array | Array length |
| ArraySlice | a=dst, b=array, c=... | Slice subrange |
| GetField | a=dst, b=obj, c=field | Read struct field by index |
| SetField | a=obj, b=field, c=value | Write struct field by index |
| Move | a=dst, b=src | Register-to-register move |
| DictNew/DictGet/DictSet/DictHas/DictLen/DictKeys | ... | Dictionary operations |
| Jump | a=target | Unconditional jump |
| JumpIfFalse | a=cond, b=target | Conditional jump on falsy |
| JumpIfTrue | a=cond, b=target | Conditional jump on truthy |
| Call | a=dst, b=fnIndex, c=argc | Call function (args pre-pushed on stack) |
| CallNative | a=dst, b=..., c=... | Call a registered C native |
| Closure | a=dst, b=fnIndex | Create closure value capturing upvalue cells |
| GetUpvalue | a=dst, b=uvIndex | Read upvalue cell into register |
| SetUpvalue | a=uvIndex, b=valueReg | Write register into upvalue cell |
| CloseUpvalue | a=closureReg | Close all open upvalue cells of current frame |
| CallClosure | a=dst, b=closureReg, c=argc | Call closure value |
| Print | a=value | Print via runtime |
| Return | a=valueReg | Return to caller; pop frame |
| Halt | — | Stop execution, return true |
| ReadLine/ReadInt/ReadDouble | ... | Input builtins |
| StrLen/StrCharAt/StrSubstr/StrContains/StrIndexOf/StrSplit | ... | String builtins |
| ExitCall | ... | Process exit |
| ReadFile/WriteFile | ... | File builtins |
| PushHandler/PopHandler/LoadError | ... | `try`/`catch` handler opcodes |

### 1.4 Runtime error format

`runtime error in '<fn>' at ip=<N>: <message>` — function name and instruction pointer (ip-1, since ip is incremented before dispatch).

### 1.5 Truthiness (current VM `isTruthy`)

- `bool`: value itself
- `monostate` (`nil`): false
- `int64_t`: nonzero = true
- `double`: nonzero = true
- `string`: non-empty = true
- `array`, `struct`/`dict`, `closure`: always true (any non-nil, non-false value is truthy)

### 1.6 Gaps

1. **No stack overflow protection** — call depth capped at 8192 frames.
2. **No debugger hooks / profiler API** — cannot inspect frame state from host.
3. **No coroutine support** — frames are strictly stacked; no suspend/resume.
4. **No bytecode versioning** — only magic `VYX1`; no version field.
5. **No read/write barriers on upvalue cells** — GC roots mark open cells pointing into live frames.

GC, mark-and-sweep, upvalue cells, and bytecode validation (`passes.cpp`) are implemented.
---

## 2. Target VM Design (proposed)

Per the master prompt (Section 4.1), the VM should have:

| Feature | Recommendation | Status |
|---------|---------------|--------|
| Compact bytecode | Current `Inst` is 16 bytes (4 fields × 4 bytes); could be tighter | Not optimized |
| Efficient dispatch | Switch for MVP; consider computed-goto after profiling | Switch |
| Register-based | Current design | Implemented |
| Efficient calls | Frame push/pop with arg copying | Implemented |
| Constant handling | Constant pool per function with dedup | Implemented |
| GC integration | Tracing GC optional; decision pending | Not implemented |
| Bytecode validation | Verify opcodes/operands before execution | Not implemented |
| Bytecode versioning | Add version field to `.vxx` header | Not implemented |

---

## 3. Relationship to LLVM Backend

The VM and LLVM backend must produce identical observable behavior (Section 3.3 consistency). Currently the LLVM backend is a stub and does not satisfy this. When the LLVM backend is implemented, the same conformance test programs must run on both backends.
