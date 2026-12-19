use crate::ir::{Function, Inst, Module, Opcode};

#[derive(Debug, Clone)]
pub struct IRContext {
    next_reg: i32,
}

impl IRContext {
    pub fn new() -> Self {
        IRContext { next_reg: 0 }
    }

    pub fn fresh(&mut self) -> i32 {
        let r = self.next_reg;
        self.next_reg += 1;
        r
    }
}

pub fn lower_module(ast: &crate::ast::Module) -> Result<Module, String> {
    let mut ctx = IRContext::new();
    let mut functions = Vec::new();

    // Lower top-level statements into a synthetic "main" function
    let mut main_code = Vec::new();
    for stmt in &ast.statements {
        lower_stmt(&mut ctx, stmt, &mut main_code)?;
    }
    main_code.push(Inst {
        opcode: Opcode::Return,
        dst: -1,
        src1: -1,
        src2: -1,
        imm: 0,
        constant: crate::ir::Constant::nil(),
        name: String::new(),
        elem_type: String::new(),
        args: Vec::new(),
    });

    let main_fn = Function {
        name: "main".into(),
        param_count: 0,
        param_names: Vec::new(),
        local_count: 0,
        constants: Vec::new(),
        upvalues: Vec::new(),
        code: main_code,
    };
    functions.push(main_fn);

    // Lower user functions
    for fn_decl in &ast.functions {
        let mut code = Vec::new();
        let mut local_count = 0;
        let param_names: Vec<String> = fn_decl.parameters.iter().map(|(n, _)| n.clone()).collect();
        for _ in &fn_decl.parameters {
            local_count += 1;
        }
        for stmt in &fn_decl.body {
            lower_stmt(&mut ctx, stmt, &mut code)?;
        }
        code.push(Inst {
            opcode: Opcode::Return,
            dst: -1,
            src1: -1,
            src2: -1,
            imm: 0,
            constant: crate::ir::Constant::nil(),
            name: String::new(),
            elem_type: String::new(),
            args: Vec::new(),
        });

        functions.push(Function {
            name: fn_decl.name.clone(),
            param_count: fn_decl.parameters.len() as i32,
            param_names,
            local_count,
            constants: Vec::new(),
            upvalues: Vec::new(),
            code,
        });
    }

    // Find main index
    let main_index = functions.iter().position(|f| f.name == "main")
        .unwrap_or(0) as i32;

    Ok(Module { functions, main_index })
}

fn lower_stmt(ctx: &mut IRContext, stmt: &crate::ast::Stmt, code: &mut Vec<Inst>) -> Result<(), String> {
    match stmt {
        crate::ast::Stmt::Let { name, annotation: _, initializer, is_const: _ } => {
            if let Some(init) = initializer {
                let reg = lower_expr(ctx, init, code)?;
                code.push(Inst {
                    opcode: Opcode::Store,
                    dst: reg,
                    src1: reg,
                    src2: -1,
                    imm: 0,
                    constant: crate::ir::Constant::nil(),
                    name: name.clone(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
            }
        }
        crate::ast::Stmt::Import { path: _ } => {
            // Import resolution handled externally; no IR needed at this level
        }
        crate::ast::Stmt::Return { value } => {
            if let Some(v) = value {
                let reg = lower_expr(ctx, v, code)?;
                code.push(Inst {
                    opcode: Opcode::Return,
                    dst: reg,
                    src1: -1,
                    src2: -1,
                    imm: 0,
                    constant: crate::ir::Constant::nil(),
                    name: String::new(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
            } else {
                code.push(Inst {
                    opcode: Opcode::Return,
                    dst: -1,
                    src1: -1,
                    src2: -1,
                    imm: 0,
                    constant: crate::ir::Constant::nil(),
                    name: String::new(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
            }
        }
        crate::ast::Stmt::If { condition, then_branch, else_branch } => {
            let cond_reg = lower_expr(ctx, condition, code)?;
            let jump_false_idx = code.len() as i32;
            code.push(Inst {
                opcode: Opcode::JumpIfFalse,
                dst: cond_reg,
                src1: 0, // placeholder, patched later
                src2: -1,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            for s in then_branch {
                lower_stmt(ctx, s, code)?;
            }
            let jump_idx = code.len() as i32;
            code.push(Inst {
                opcode: Opcode::Jump,
                dst: 0, // placeholder
                src1: -1,
                src2: -1,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            // Patch jump_false target
            let else_start = code.len() as i32;
            code[jump_false_idx as usize].src1 = else_start;
            if let Some(eb) = else_branch {
                for s in eb {
                    lower_stmt(ctx, s, code)?;
                }
            }
            // Patch jump target to end
            let end = code.len() as i32;
            code[jump_idx as usize].dst = end;
        }
        crate::ast::Stmt::While { condition, body } => {
            let loop_start = code.len() as i32;
            let cond_reg = lower_expr(ctx, condition, code)?;
            let exit_idx = code.len() as i32;
            code.push(Inst {
                opcode: Opcode::JumpIfFalse,
                dst: cond_reg,
                src1: 0, // placeholder
                src2: -1,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            for s in body {
                lower_stmt(ctx, s, code)?;
            }
            code.push(Inst {
                opcode: Opcode::Jump,
                dst: loop_start,
                src1: -1,
                src2: -1,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            let exit = code.len() as i32;
            code[exit_idx as usize].src1 = exit;
        }
        crate::ast::Stmt::For { init, condition, update, body } => {
            if let Some(init) = init {
                lower_stmt(ctx, init, code)?;
            }
            let loop_start = code.len() as i32;
            if let Some(cond) = condition {
                let cond_reg = lower_expr(ctx, cond, code)?;
                let exit_idx = code.len() as i32;
                code.push(Inst {
                    opcode: Opcode::JumpIfFalse,
                    dst: cond_reg,
                    src1: 0, // placeholder
                    src2: -1,
                    imm: 0,
                    constant: crate::ir::Constant::nil(),
                    name: String::new(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
                for s in body {
                    lower_stmt(ctx, s, code)?;
                }
                if let Some(upd) = update {
                    lower_expr(ctx, upd, code)?;
                }
                code.push(Inst {
                    opcode: Opcode::Jump,
                    dst: loop_start,
                    src1: -1,
                    src2: -1,
                    imm: 0,
                    constant: crate::ir::Constant::nil(),
                    name: String::new(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
                let exit = code.len() as i32;
                code[exit_idx as usize].src1 = exit;
            } else {
                for s in body {
                    lower_stmt(ctx, s, code)?;
                }
                if let Some(upd) = update {
                    lower_expr(ctx, upd, code)?;
                }
                code.push(Inst {
                    opcode: Opcode::Jump,
                    dst: loop_start,
                    src1: -1,
                    src2: -1,
                    imm: 0,
                    constant: crate::ir::Constant::nil(),
                    name: String::new(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
            }
        }
        crate::ast::Stmt::Block { statements } => {
            for s in statements {
                lower_stmt(ctx, s, code)?;
            }
        }
        crate::ast::Stmt::Assign { name, value } => {
            let reg = lower_expr(ctx, value, code)?;
            code.push(Inst {
                opcode: Opcode::Store,
                dst: reg,
                src1: reg,
                src2: -1,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: name.clone(),
                elem_type: String::new(),
                args: Vec::new(),
            });
        }
        crate::ast::Stmt::Expr { expression } => {
            lower_expr(ctx, expression, code)?;
        }
        crate::ast::Stmt::Break | crate::ast::Stmt::Continue => {
            // No-op in MVP lowering (no break/continue targets tracked)
        }
        crate::ast::Stmt::Try { try_body, catch_body } => {
            // No-op in MVP lowering (try/catch not lowered)
            for s in try_body { lower_stmt(ctx, s, code)?; }
            for s in catch_body { lower_stmt(ctx, s, code)?; }
        }
        crate::ast::Stmt::Struct { name: _, fields: _ } => {}
        crate::ast::Stmt::Enum { name: _, variants: _ } => {}
    }
    Ok(())
}

fn lower_expr(ctx: &mut IRContext, expr: &crate::ast::Expr, code: &mut Vec<Inst>) -> Result<i32, String> {
    match expr {
        crate::ast::Expr::Literal { value } => {
            let reg = ctx.fresh();
            let constant = match value {
                crate::ast::Literal::Nil => crate::ir::Constant::nil(),
                crate::ast::Literal::Bool(b) => crate::ir::Constant::bool(*b),
                crate::ast::Literal::Int(i) => crate::ir::Constant::int(*i),
                crate::ast::Literal::Float(f) => crate::ir::Constant::float(*f),
                crate::ast::Literal::String(s) => crate::ir::Constant::string(s.clone()),
            };
            code.push(Inst {
                opcode: Opcode::Constant,
                dst: reg,
                src1: -1,
                src2: -1,
                imm: 0,
                constant,
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            Ok(reg)
        }
        crate::ast::Expr::Identifier { name } => {
            let reg = ctx.fresh();
            code.push(Inst {
                opcode: Opcode::Load,
                dst: reg,
                src1: 0, // slot index, placeholder
                src2: -1,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: name.clone(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            Ok(reg)
        }
        crate::ast::Expr::Unary { op, operand } => {
            let operand_reg = lower_expr(ctx, operand, code)?;
            let reg = ctx.fresh();
            let opcode = match op {
                crate::ast::UnaryOp::Not => Opcode::Not,
                crate::ast::UnaryOp::Negate => Opcode::Negate,
            };
            code.push(Inst {
                opcode,
                dst: reg,
                src1: operand_reg,
                src2: -1,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            Ok(reg)
        }
        crate::ast::Expr::Binary { left, op, right } => {
            let left_reg = lower_expr(ctx, left, code)?;
            let right_reg = lower_expr(ctx, right, code)?;
            let reg = ctx.fresh();
            let opcode = match op {
                crate::ast::BinaryOp::Add => Opcode::Add,
                crate::ast::BinaryOp::Sub => Opcode::Sub,
                crate::ast::BinaryOp::Mul => Opcode::Mul,
                crate::ast::BinaryOp::Div => Opcode::Div,
                crate::ast::BinaryOp::Mod => Opcode::Mod,
                crate::ast::BinaryOp::Equal => Opcode::Equal,
                crate::ast::BinaryOp::NotEqual => Opcode::NotEqual,
                crate::ast::BinaryOp::Less => Opcode::Less,
                crate::ast::BinaryOp::Greater => Opcode::Greater,
                crate::ast::BinaryOp::LessEqual => Opcode::LessEqual,
                crate::ast::BinaryOp::GreaterEqual => Opcode::GreaterEqual,
                crate::ast::BinaryOp::And => Opcode::And,
                crate::ast::BinaryOp::Or => Opcode::Or,
            };
            code.push(Inst {
                opcode,
                dst: reg,
                src1: left_reg,
                src2: right_reg,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            Ok(reg)
        }
        crate::ast::Expr::Call { callee, arguments } => {
            let mut arg_regs = Vec::new();
            for arg in arguments {
                arg_regs.push(lower_expr(ctx, arg, code)?);
            }
            let reg = ctx.fresh();
            code.push(Inst {
                opcode: Opcode::Call,
                dst: reg,
                src1: 0, // function index, placeholder
                src2: arg_regs.len() as i32,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: callee.clone(),
                elem_type: String::new(),
                args: arg_regs,
            });
            Ok(reg)
        }
        crate::ast::Expr::FieldAccess { object, field } => {
            let obj_reg = lower_expr(ctx, object, code)?;
            let reg = ctx.fresh();
            code.push(Inst {
                opcode: Opcode::GetField,
                dst: reg,
                src1: obj_reg,
                src2: 0, // field index, placeholder
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: field.clone(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            Ok(reg)
        }
        crate::ast::Expr::Index { object, index } => {
            let obj_reg = lower_expr(ctx, object, code)?;
            let index_reg = lower_expr(ctx, index, code)?;
            let reg = ctx.fresh();
            code.push(Inst {
                opcode: Opcode::ArrayGet,
                dst: reg,
                src1: obj_reg,
                src2: index_reg,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            Ok(reg)
        }
        crate::ast::Expr::Array { elements } => {
            let mut elem_regs = Vec::new();
            for e in elements {
                elem_regs.push(lower_expr(ctx, e, code)?);
            }
            let count_reg = ctx.fresh();
            code.push(Inst {
                opcode: Opcode::Constant,
                dst: count_reg,
                src1: -1,
                src2: -1,
                imm: 0,
                constant: crate::ir::Constant::int(elem_regs.len() as i64),
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            let reg = ctx.fresh();
            code.push(Inst {
                opcode: Opcode::NewArray,
                dst: reg,
                src1: count_reg,
                src2: -1,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            for (i, &elem_reg) in elem_regs.iter().enumerate() {
                let idx_reg = ctx.fresh();
                code.push(Inst {
                    opcode: Opcode::Constant,
                    dst: idx_reg,
                    src1: -1,
                    src2: -1,
                    imm: 0,
                    constant: crate::ir::Constant::int(i as i64),
                    name: String::new(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
                code.push(Inst {
                    opcode: Opcode::ArraySet,
                    dst: elem_reg,
                    src1: reg,
                    src2: idx_reg,
                    imm: 0,
                    constant: crate::ir::Constant::nil(),
                    name: String::new(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
            }
            Ok(reg)
        }
    }
}
