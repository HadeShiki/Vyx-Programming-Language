# Vyx

Vyx 0.1.0 — C++20 compiler + lightweight bytecode VM. Rewrite successor to Vix.

## Build

```
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
build/release/vyx.exe run examples/hello.vyx
```

## Usage

```
vyx run <file.vyx>
vyx build <file.vyx> [-o <out.vxx>]
vyx run-bundle <file.vxx>
vyx --ast <file.vyx>
vyx --ir <file.vyx>
vyx --tokens <file.vyx>
vyx --emit-llvm <file.vyx> [-o <out.ll>]
vyx --version
vyx fmt <file.vyx> [-o <out.vyx>]
vyx repl
vyx disasm <file.vxx>
```

## vcpkg

`vcpkg install --x-manifest-root .` installs llvm-core, lld, tomlplusplus, tl-expected, doctest, tsl-robin-map. The core build above works without them; LLVM native linking is optional (`-DVYX_BACKEND_LLVM=ON`).

## Layout

- `src/frontend` lexer/parser/AST, `src/sema` types/symbols/checking, `src/ir` Vyx IR + lowering
- `src/backend/vm` bytecode emitter, `.vxx` bundle, VM interpreter (register-based, GC)
- `src/backend/llvm` LLVM IR text emitter (integers, floats, booleans, strings, calls, closures)
- `src/driver` CLI, `include/vyx` public API

## Features

- **Loops:** `while`, `do-while`, `for (init; cond; inc)`, `break`, `continue`
- **Structs & Enums:** `struct Name { field: T }`, `enum Name { V1, V2 }`, field access
- **Arrays:** `[a, b, c]` literals, `arr[i]` access, `ArrayLen` opcode
- **Closures:** `fn (params) { body }` captures enclosing scope variables by reference
- **String/Int/Float/Bool:** primitives with UTF-8 strings
- **Module System:** `import "path.vyx";` with `.vxx` bundle caching
- **LLVM Backend:** `--emit-llvm` produces IR text; links with `runtime/os.c`
- **Mark-Sweep GC:** handle-based, adaptive threshold
- **Bytecode Validation:** `vyx --ast`/`-b` validate `.vxx` bundles
- **Formatter:** `vyx fmt` pretty-prints source
- **REPL:** `vyx repl` interactive evaluation
