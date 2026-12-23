local M = {}

M.config = {
  vyx_path = "vyx",
}

function M.setup(opts)
  opts = opts or {}
  M.config = vim.tbl_deep_extend("force", M.config, opts)

  -- Filetype detection
  vim.filetype.add({
    extension = { vyx = "vyx" },
  })

  -- Commands
  vim.api.nvim_create_user_command("VyxBuild", function(args)
    vim.cmd("!" .. M.config.vyx_path .. " build " .. args.args)
  end, { nargs = "*" })

  vim.api.nvim_create_user_command("VyxRun", function(args)
    vim.cmd("!" .. M.config.vyx_path .. " run " .. args.args)
  end, { nargs = "*" })

  vim.api.nvim_create_user_command("VyxDisasm", function(args)
    vim.cmd("!" .. M.config.vyx_path .. " disasm " .. args.args)
  end, { nargs = "*" })
end

return M
