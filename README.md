# Vyx

Vyx 0.0.1 — C++20 compiler + lightweight bytecode VM. Rewrite successor to Vix.

## Build

```
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
build/release/vyx.exe run examples/hello.vyx
```

## Usage

```
vyx --version
vyx --help
vyx run <file.vyx>
vyx build <file.vyx> [-o <out.vxx>]
vyx run-bundle <file.vxx>
vyx check <file.vyx>          (type-check without emitting)
vyx disasm <file.vyx|.vxx>    (dump IR or bytecode)
vyx stats <file.vyx>          (function/IR/bytecode/instruction counts)
vyx --ast <file.vyx>
vyx --ir <file.vyx>
vyx --tokens <file.vyx>
vyx --emit-llvm <file.vyx> [-o <out.ll>]
vyx --emit-native <file.vyx> [-o <out.exe>]  (Windows only; clang-cl + MSVC link)
vyx fmt <file.vyx> [-o <out.vyx>]
vyx repl
```

## vcpkg

`vcpkg install --x-manifest-root .` installs llvm-core, lld, tomlplusplus, tl-expected, doctest, tsl-robin-map. The core build above works without them; LLVM native linking is optional (`-DVYX_BACKEND_LLVM=ON`).

## Layout

- `src/main.cpp` CLI entry point
- `src/frontend/` lexer/parser/AST, `src/sema/` types/symbols/checking/module resolver, `src/ir/` Vyx IR + lowering + passes
- `src/vm/` bytecode emitter, `.vxx` bundle, VM interpreter (register-based), `src/llvm/` LLVM IR text emitter
- `src/runtime/` C17 runtime with public headers in `include/` and sources in `src/` (GC, D3D11 gfx, print, sleep, fs/math/time/random natives), `src/arch/` x86-64 assembly kernels
- `src/driver/` CLI logic, `src/support/` SourceBuffer/DiagnosticEngine
- `src/lsp/`, `src/dap/`, `src/embedding/` language server, debug adapter, host API
- `stdlib/` Vyx standard library sources, `tests/` test suite, `examples/` sample programs, `benchmarks/` VM/GC benchmarks, `tools/` OCaml code generators (GC layout, opcode names, IR metadata)
- `compiler/` Rust compiler, `editor/` editor support, `docs/` design documents

## Features

- **Loops:** `while`, `do-while`, `for (init; cond; inc)`, `break`, `continue`
- **Structs & Enums:** `struct Name { field: T }`, `enum Name { V1, V2 }`, field access
- **Arrays:** `[a, b, c]` literals, `arr[i]` access, `ArrayLen` opcode
- **Closures:** `fn (params) { body }` captures enclosing scope variables by reference
- **Dictionaries & For-In:** `{key: value}` literals, dict indexing, `for x in array|string|dict`
- **Optionals:** `T?` accepts `T` or `nil` and rejects implicit narrowing to `T`
- **String/Int/Float/Bool:** primitives with UTF-8 strings
- **Error handling:** `try`/`catch` with located diagnostics
- **Module System:** `import "path.vyx";` with `.vxx` bundle caching
- **LLVM Backend:** `--emit-llvm` produces IR text; `--emit-native` builds a native `.exe` (Windows, clang-cl + MSVC link)
- **Mark-Sweep GC:** generation-aware handles, adaptive threshold, optional manual `gc_unlock`/`gc_alloc_raw`
- **Bytecode Validation & Versioning:** opcodes and operands validated before execution; `.vxx` format version 2
- **Formatter:** `vyx fmt` pretty-prints source
- **REPL:** `vyx repl` interactive evaluation
- **Tooling:** `vyx lsp` language server, `vyx debug` DAP debugger, `vyx check`, `vyx disasm`, `vyx stats`
- **Standard Library:** compact modules under `stdlib/` with concise aliases and helpers: `core` (`max3`, `between`, `absDiff`, `powInt`, `factorial`, `fib`, `isPrime`, `digitCount`), `math` (`tan`, `deg`, `rad`, `lerp`, `invLerp`, `clampf`, `hypot`, `distance2D`/`3D`, shape areas), `string` (`strip`, `startsWith`, `strLeft`/`strRight`/`strSlice`, `strBefore`/`strAfter`/`strBetween`, `strWords`, `strTitle`, `chars`, `strPadCenter`, `strTruncate`), `collections` (`head`, `tail`, `init`, `at`, `atOr`, `insert`, `removeAt`, `chunk`, `zip`, `flatten`, `scan`, `sumBy`, `minOf`/`maxOf`/`avgOf`, `partition`, `rotateLeft`/`Right`), `dict` (`dictSet`, `dictDelete`, `dictEntries`, `dictFromKeys`, `dictInvert`, `dictEquals` and short `dNew`/`dGet`/`dSet`/`dDel`/`dVals`/`dSize` aliases), `fs` (`fExists`, `fRead`, `fWrite`, `appendFile`, `copyFile`, `moveFile`, `readOr`), `random` (`rand`, `randInt`, `randFloat`, `randBool`, `chance`, `choose`, `sample`), `time` (`millis`, `seconds`, `sleep`, `elapsed`), `memory` (`collect`, `verify`, `allocRaw`/`freeRaw`), and `io` (`say`, `sayLn`, `blank`, `divider`, `banner`, `kv`, `printList`)
- **Graphics:** C renderer behind the `gfx` stdlib with a D3D11 window backend on Windows and a portable software backend everywhere (`gfxOpen`, batched 2D `gfxRect`/`gfxLine`/`gfxTri`/`gfxCircle`/`gfxRing`, 3D `gfxCube` plus instanced shape creation `gfxPlane`/`gfxSphere`/`gfxCylinder`/`gfxCone`/`gfxTorus` with rotation and per-axis scale attributes via `gfxShape`/`gfxShapeEx`/`gfxShapeFull`, mesh/material/camera/draw, offscreen `gfxSaveBmp`/`gfxPixels`; software backend presents through SDL2 loaded at runtime when available, or runs headless with `VYX_GFX_HEADLESS=1`)
