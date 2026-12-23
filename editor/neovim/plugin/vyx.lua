-- Vyx Neovim plugin entry point
if vim.g.loaded_vyx then
  return
end
vim.g.loaded_vyx = 1

require("vyx").setup()
