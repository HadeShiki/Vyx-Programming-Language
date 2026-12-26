# Vyx Changelog

## [0.0.1-100a] — 2026-12-26

### Added
- Short-circuit evaluation for `&&`/`||` (VM, LLVM/native, and selfhost compilers)
- Selfhost compiler reorganized into subdirectories: `core/`, `lex/`, `types/`, `emit/`, `compile/`, `higher/`, `bundle/`
- Production VS Code extension: snippets, keybindings, semantic tokens, output channel, code lens, REPL, task provider, binary auto-discovery, go-to-definition, code folding
- GC unlock lifecycle: `vyx_gc_alloc_raw`/`vyx_gc_free_raw`, `vyx_gc_collect_force`, `vyx_gc_verify`, `vyx_gc_is_unlocked`
- Conformance test coverage for generics, semantic checks, import paths, and short-circuit logic
- Binary package `.vxx` (170-byte `hello.vyx`)
- Benchmark suite: `loops`, `alloc`, `calls`, `live_memory`, `closures`, `strings`, `dicts`, `structs`, `recursion`

### Fixed
- MinGW static library linking (`gcc-ar` for LTO objects, `PRIVATE`→`PUBLIC` on `vyx-embedding`)
- `vyx-gc` destroy freeing roots/raw allocs
- 64→32-bit GC pointer sentinel
- Closure capture slot allocation for nested closures
- Local count tracking in bytecode emitter

### Changed
- Selfhost import paths normalized and circular imports rejected
- `vyx --version` reports `0.0.1`
