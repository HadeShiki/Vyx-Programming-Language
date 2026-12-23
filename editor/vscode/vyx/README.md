# VS Code extension for the Vyx programming language

## Features

- Syntax highlighting for `.vyx` files (TextMate grammar)
- Auto-closing pairs for `()`, `[]`, `{}`, and `""`, with wrap-selection support
- Smart Enter: auto-inserts the missing `;` after a complete statement, indents inside `{ }`, `( )`, `[ ]`, and continues `//` comments
- Auto-trims spaces before `;` and collapses duplicate `;;` while typing
- Snippet completion for `fn`, `let`, `const`, `if`, `else`, `while`, `for`, `do`, `try`, `struct`, `enum`, `import`, `return`, `print`, and `exit`
- Colorized bracket pairs, bracket matching, and code folding for function bodies, structs, enums, and control-flow blocks
- Go to Definition (F12) for `fn`, `struct`, `enum`, `let`, and `const` declarations
- Commands: **Vyx: Run Current File**, **Vyx: Check Current File**, **Vyx: Format Current File**
- Hover documentation for keywords and builtins
- Diagnostics on save and document symbols for functions
- Code folding for function bodies, structs, enums, and control-flow blocks

## Requirements

- The `vyx` CLI binary must be on your `PATH`.

## Extension Settings

- `vyx.bin`: Path or name of the `vyx` CLI binary (default: `vyx`).

## Known Issues

None.

## Release Notes

### Unreleased

- Code folding for function bodies, structs, enums, and control-flow blocks (if/else, while, for, do, try/catch, loop, switch/match)
- Go to Definition (F12) for `fn`, `struct`, `enum`, `let`, and `const` declarations

### 0.2.1

- Snippet completion for `fn`, `let`, `const`, `if`, `else`, `while`, `for`, `do`, `try`, `struct`, `enum`, `import`, `return`, `print`, and `exit`
- Smart typing: auto-closing pairs, smart semicolon on Enter, indentation rules, and comment continuation
- Auto-trims spaces before `;` and collapses duplicate `;;` while typing
- `[vyx]` editor defaults: tab size, auto-indent, format on type, and colorized bracket pairs

### 0.2.0

- Diagnostics, completion, hover, document symbols, formatting, and run/build commands

### 0.1.0

Initial release: syntax highlighting and run-file command.
