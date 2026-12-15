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
```

## vcpkg

`vcpkg install --x-manifest-root .` installs llvm-core, lld, tomlplusplus, tl-expected, doctest, tsl-robin-map. The core build above works without them; LLVM native linking is optional (`-DVYX_BACKEND_LLVM=ON`).

## Layout

- `src/frontend` lexer/parser/AST, `src/sema` types/symbols/checking, `src/ir` Vyx IR + lowering
- `src/backend/vm` bytecode emitter, `.vxx` bundle, VM interpreter
- `src/backend/llvm` LLVM IR text emitter (subset: main + int/string paths)
- `src/driver` CLI, `include/vyx` public API
