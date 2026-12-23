# Vyx Neovim support

Ready-to-use Neovim plugin (Lua) for the Vyx language.

## Install

### lazy.nvim
```lua
{ "Lunar/Vyx", rtp = "editor/neovim" }
```

### packer
```lua
use { "Lunar/Vyx", rtp = "editor/neovim" }
```

### Manual
Copy `editor/neovim/*` into `~/.config/nvim/` (or `%LOCALAPPDATA%\nvim\` on Windows).

## Usage
```lua
require("vyx").setup({ vyx_path = "vyx" })
```

Commands: `:VyxBuild`, `:VyxRun`, `:VyxDisasm`.

## Features
- Filetype detection for `*.vyx`
- Syntax highlighting
- Indentation
- Comment toggling (`//`)
- Build/Run/Disasm commands
