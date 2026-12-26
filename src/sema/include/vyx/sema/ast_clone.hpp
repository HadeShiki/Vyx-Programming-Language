#pragma once

#include "vyx/frontend/ast.hpp"

#include <memory>

namespace vyx {

std::unique_ptr<ast::BaseExpr> cloneExpr(const ast::BaseExpr& expr);
std::unique_ptr<ast::BaseStmt> cloneStmt(const ast::BaseStmt& stmt);
std::unique_ptr<ast::BlockStmt> cloneBlock(const ast::BlockStmt& block);

}  // namespace vyx