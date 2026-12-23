# Vyx JetBrains (IntelliJ) support

Ready-to-use JetBrains plugin for the Vyx language with LSP-backed features.

## Build
```bash
cd editor/jetbrains
./gradlew buildPlugin
```
The plugin zip is produced in `build/distributions/`.

## Install
Install the zip via Settings → Plugins → ⚙ → Install Plugin from Disk.

## Features
- Filetype detection for `*.vyx`
- LSP integration: diagnostics, completion, hover, goto-definition (via `vyx lsp`)
- Commands: Run / Build / Disassemble current file
- Syntax highlighting via LSP semantic tokens

## Requires
IntelliJ IDEA 2024.1+ (Community or Ultimate). `vyx` must be on PATH.
