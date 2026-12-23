# Vyx Vim support

Ready-to-use Vim plugin for the Vyx language.

## Install

### vim-plug
```vim
Plug 'Lunar/Vyx', { 'rtp': 'editor/vim' }
```

### Manual
Copy `editor/vim/*` into `~/.vim/` (or `%USERPROFILE%\vimfiles\` on Windows):
```
cp -r editor/vim/* ~/.vim/
```

## Features
- Filetype detection for `*.vyx`
- Syntax highlighting (keywords, types, builtins, attributes, strings, comments, numbers, operators)
- Indentation
- Comment toggling (`//`)

## Requires
Vim 8+