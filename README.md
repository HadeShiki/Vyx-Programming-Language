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

## Package manager

`vyx pkg` manages local dependencies via a `vyx-pkg.toml` manifest. Dependencies are a top-level `[dependencies]` table (sibling of `[package]`), and packages install to `./.vyx-packages/<name>/<version>/`.

```
vyx pkg init                    (create vyx-pkg.toml)
vyx pkg add <name> [version]    (add a dependency; version defaults to *)
vyx pkg remove <name>           (remove a dependency)
vyx pkg list                    (list installed packages)
vyx pkg install                 (install dependencies from ./packages/<name>)
```

`pkg install` copies each dependency from `./packages/<name>` into the package cache. Imports resolve by package name: `import "greeting"` finds the newest installed version under `.vyx-packages/greeting/<version>/src/`. See `examples/example_pkg/greeting/` for a working example package.

## Self-hosting compiler

`selfhost/vyxc.vyx` is a Vyx compiler written in Vyx. It compiles `.vyx` source directly to a raw `VYXB` v4 bytecode bundle with a source line table:

```
vyx run-bundle selfhost/vyxc.vxx <input.vyx> <output.vxx>
vyx run-bundle <output.vxx>
```

The compiler is split into modules under `selfhost/src/` (`core/`, `lex/`, `types/`, `emit/`, `compile/`, `higher/`, `bundle/`). Imports in compiled programs are resolved relative to the importing file, and paths are normalized (`.` and `..`) before loading and cycle checks. `selfhost/vyxc.vxx` is the host-built bootstrap (`vyx build selfhost/vyxc.vyx -o selfhost/vyxc.vxx`). It compiles itself to a byte-identical fixpoint. Diagnostics show `file:line:column` with the source line and a caret. Semantic checks reject undefined functions, wrong argument counts, duplicate declarations in the same scope, duplicate functions, assignments to const variables, and circular imports. `vyx-tests.exe` also runs a parity report over every `.vyx` file in `examples/` and `tests/`, comparing the host and self-hosted compilers and listing known gaps. `examples/hello.vyx` compiles to a 170-byte `.vxx`. Runtime errors report `file:line:column` from the line table. Supported: functions, closures with captured variables, `try`/`catch`, `let`/`const`, short-circuit `&&`/`||`, `if`/`else`, `while`, `do-while`, `for`, `for-in` over arrays/strings/dicts, `break`/`continue`, ternary `?:`, arrays, dicts, strings, `struct`/`enum` including generic structs/enums (`struct Box<T> { value: T }`, `enum Maybe<T> { None, Some }`, nested type arguments) (default construction, field access/assignment, enum variants), calls, `import` (relative paths and stdlib modules), `map`/`filter`/`reduce`/`every`/`some`, and the core builtins/natives (`print`, `exit`, `len`, `str*`, `dict*`, `readFile`/`writeFile`, `fs_*`, `arg_count`/`arg_at`).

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
- **Structs & Enums:** `struct Name { field: T }`, `enum Name { V1, V2 }`, generic `struct Box<T> { value: T }` and `enum Maybe<T> { None, Some }`, field access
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
