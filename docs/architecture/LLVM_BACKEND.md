# LLVM Backend

**Status:** Stub / partially implemented (verified). **Not production-ready.**  
**Audience:** Compiler engineers, LLVM backend owners.

---

## 1. Current State (verified)

### 1.1 Implementation

`llvm/src/llvm_emitter.cpp` provides `emitLlvmIr(const ir::Module&)` → `std::string` (LLVM IR text).

**What works:**
- Emits `declare i32 @printf(i8*, ...)`
- Emits global string constants (`@.str.N`) with escape handling
- Emits `main` function: alloca slots for locals, stores, integer constants, string/bool/int loads
- Emits `add`/`sub`/`mul`/`sdiv`/`srem` for arithmetic
- Emits `printf` calls for print (string via `%s`, int via `%lld`)
- `ret i32 0` at end of main

**What does NOT work / is stubbed:**
- Non-main functions are emitted as `define i64 @name() { ret i64 0 }` — **all logic dropped**
- Float constants → `add i64 0, 0` (truncated to zero)
- No function calls to non-main functions
- No control flow (no `br`, `phi`, `alloca` for if/else)
- No arrays, structs, or aggregates
- No `alloca` for non-main locals
- No LLVM C++ API usage — purely text emission
- Not linked against LLVM libraries (`find_package(LLVM CONFIG)` is found but unused)

### 1.2 Build integration

`CMakeLists.txt`:
- `option(VYX_BACKEND_LLVM "Build LLVM IR emitter backend" OFF)`
- `llvm/src/llvm_emitter.cpp` is always compiled into `vyx-core`
- When `VYX_BACKEND_LLVM=ON`: `find_package(LLVM CONFIG QUIET)`; warns if not found but continues with text emitter
- `vyx --emit-llvm <file.vyx> [-o out.ll]` invokes the text emitter

### 1.3 Correctness status

**Fails semantic parity with VM.** A program with functions other than `main`, floats, conditionals, or array operations will produce incorrect or incomplete LLVM IR. Do not use for native code generation.

---

## 2. Target Design (proposed)

Per the master prompt (Section 6), when the project is ready:

| Requirement | Status |
|-------------|--------|
| Correct lowering from Vyx IR | Not started |
| Correct type representation (int/float/string/array/struct) | Not started |
| Correct function calling conventions | Not started |
| Correct control flow (branches, phi) | Not started |
| Correct memory operations (alloca, load, store) | Partially (main only) |
| Correct runtime integration | Not started |
| Native object generation | Not started |
| Linking support (lld) | Not started |
| Optimization pipeline (O2) | Not started |

### 2.1 Recommended implementation approach

1. Replace text-based emitter with LLVM C++ API (`llvm::IRBuilder`, `llvm::Module`, `llvm::LLVMContext`).
2. Lower each Vyx IR opcode to LLVM instructions:
   - `Constant` → `ConstantInt`/`ConstantFP`/`ConstantArray`/global string
   - `Load`/`Store` → `alloca`+`load`/`store` for locals
   - Arithmetic → `llvm::BinaryOperator`
   - `Call` → `llvm::CallInst` to declared Vyx functions or runtime
   - `Jump`/`JumpIfFalse` → `llvm::BranchInst` + basic blocks
3. Use `llvm::PassManager` with O2 default.
4. Emit object file; link with `lld` to native executable.
5. Verify semantic parity: same conformance tests pass on VM and LLVM backend.

### 2.2 Feature support matrix (to be filled as implemented)

| Vyx feature | VM | LLVM backend | Parity? |
|-------------|----|--------------|---------|
| Integer arithmetic | Yes | Partial | No |
| Float arithmetic | Yes | No (truncated) | No |
| Strings | Yes | Partial | No |
| Arrays | Yes | No | No |
| Structs | No | No | N/A |
| Function calls | Yes | No (only main) | No |
| Conditionals (if/else) | Yes | No | No |
| Loops | No | No | N/A |

**LLVM support is not claimed production-ready until it generates correct executable code with semantic parity to the VM.**
