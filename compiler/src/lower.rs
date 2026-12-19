use crate::ir::{Function, Inst, Module, Opcode};
use std::collections::{HashMap, HashSet};

#[derive(Debug, Clone, Copy, PartialEq)]
enum VarType {
    Int,
    Float,
    String,
    Array,
    Unknown,
}

#[derive(Debug, Clone)]
pub struct IRContext {
    next_reg: i32,
    next_slot: i32,
    var_types: HashMap<String, VarType>,
    var_slots: HashMap<String, i32>,
    fn_names: HashSet<String>,
    upvalue_slots: HashMap<String, i32>,
}

impl IRContext {
    pub fn new() -> Self {
        IRContext {
            next_reg: 0,
            next_slot: 0,
            var_types: HashMap::new(),
            var_slots: HashMap::new(),
            fn_names: HashSet::new(),
            upvalue_slots: HashMap::new(),
        }
    }

    pub fn fresh(&mut self) -> i32 {
        let r = self.next_reg;
        self.next_reg += 1;
        r
    }

    fn set_var_type(&mut self, name: &str, ty: VarType) {
        self.var_types.insert(name.to_string(), ty);
    }

    fn var_type(&self, name: &str) -> VarType {
        self.var_types.get(name).copied().unwrap_or(VarType::Unknown)
    }

    pub fn var_slot(&mut self, name: &str) -> i32 {
        if let Some(&slot) = self.var_slots.get(name) {
            return slot;
        }
        let slot = self.next_slot;
        self.var_slots.insert(name.to_string(), slot);
        self.next_slot += 1;
        slot
    }

    pub fn register_fn_name(&mut self, name: &str) {
        self.fn_names.insert(name.to_string());
    }

    pub fn is_named_function(&self, name: &str) -> bool {
        self.fn_names.contains(name)
    }
}

pub fn lower_module(ast: &crate::ast::Module) -> Result<Module, String> {
    let mut ctx = IRContext::new();
    let mut functions = Vec::new();

    // Register function names before lowering statements so calls to
    // user functions resolve to Op::Call instead of Op::CallClosure.
    for fn_decl in &ast.functions {
        ctx.register_fn_name(&fn_decl.name);
    }

    // Lower top-level statements into a synthetic "main" function,
    // but only if there are statements and no user-defined main.
    let has_user_main = ast.functions.iter().any(|f| f.name == "main");
    if !ast.statements.is_empty() && !has_user_main {
        let mut main_code = Vec::new();
        for stmt in &ast.statements {
            lower_stmt(&mut ctx, stmt, &mut main_code, &mut functions)?;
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
    }

    // Lower user functions
    for fn_decl in &ast.functions {
        let mut code = Vec::new();
        let mut local_count = 0;
        let param_names: Vec<String> = fn_decl.parameters.iter().map(|(n, _)| n.clone()).collect();
        for _ in &fn_decl.parameters {
            local_count += 1;
        }
        for stmt in &fn_decl.body {
            lower_stmt(&mut ctx, stmt, &mut code, &mut functions)?;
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
        ctx.register_fn_name(&fn_decl.name);
    }

    // Find main index
    let main_index = functions.iter().position(|f| f.name == "main")
        .unwrap_or(0) as i32;

    Ok(Module { functions, main_index })
}

fn lower_stmt(ctx: &mut IRContext, stmt: &crate::ast::Stmt, code: &mut Vec<Inst>, functions: &mut Vec<Function>) -> Result<(), String> {
    match stmt {
        crate::ast::Stmt::Let { name, annotation: _, initializer, is_const: _ } => {
            if let Some(init) = initializer {
                let reg = lower_expr(ctx, init, code)?;
                let ty = infer_var_type(ctx, init);
                ctx.set_var_type(name, ty);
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
                lower_stmt(ctx, s, code, functions)?;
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
                    lower_stmt(ctx, s, code, functions)?;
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
                lower_stmt(ctx, s, code, functions)?;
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
                lower_stmt(ctx, init, code, functions)?;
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
                    lower_stmt(ctx, s, code, functions)?;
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
                    lower_stmt(ctx, s, code, functions)?;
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
                lower_stmt(ctx, s, code, functions)?;
            }
        }
        crate::ast::Stmt::Assign { name, value } => {
            if let Some(&uv_idx) = ctx.upvalue_slots.get(name) {
                let val_reg = lower_expr(ctx, value, code)?;
                code.push(Inst {
                    opcode: Opcode::SetUpvalue,
                    dst: uv_idx,
                    src1: val_reg,
                    src2: -1,
                    imm: 0,
                    constant: crate::ir::Constant::nil(),
                    name: String::new(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
            } else {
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
        }
        crate::ast::Stmt::Expr { expression } => {
            lower_expr(ctx, expression, code)?;
        }
        crate::ast::Stmt::Break | crate::ast::Stmt::Continue => {
            // No-op in MVP lowering (no break/continue targets tracked)
        }
        crate::ast::Stmt::Try { try_body, catch_body } => {
            // No-op in MVP lowering (try/catch not lowered)
            for s in try_body { lower_stmt(ctx, s, code, functions)?; }
            for s in catch_body { lower_stmt(ctx, s, code, functions)?; }
        }
        crate::ast::Stmt::Struct { name: _, fields: _ } => {}
        crate::ast::Stmt::Enum { name: _, variants: _ } => {}
        crate::ast::Stmt::Function { name, parameters, return_annotation: _, body } => {
            // --- Upvalue analysis: find outer variables referenced in body ---
            let mut upvar_names: Vec<String> = Vec::new();
            let param_names_set: HashSet<String> = parameters.iter().map(|(n, _)| n.clone()).collect();
            let mut inner_let_names: HashSet<String> = HashSet::new();
            let mut all_idents: Vec<String> = Vec::new();
            collect_idents(body, &mut all_idents, &mut inner_let_names);
            for ident in all_idents {
                if !param_names_set.contains(&ident) && !inner_let_names.contains(&ident) {
                    if !upvar_names.contains(&ident) {
                        upvar_names.push(ident);
                    }
                }
            }

            // Build Upvalue descriptors (reg_or_slot = enclosing variable's slot index)
            let mut upvalues: Vec<crate::ir::Upvalue> = Vec::new();
            let mut upvalue_slots: HashMap<String, i32> = HashMap::new();
            for (idx, var_name) in upvar_names.iter().enumerate() {
                let slot = ctx.var_slots.get(var_name).copied().unwrap_or(idx as i32);
                upvalues.push(crate::ir::Upvalue {
                    index: idx as i32,
                    is_local: true,
                    reg_or_slot: slot,
                });
                upvalue_slots.insert(var_name.clone(), idx as i32);
            }

            // Inner context with upvalue slots and parameter slots
            let mut inner_ctx = IRContext {
                next_reg: 0,
                next_slot: parameters.len() as i32,
                var_types: HashMap::new(),
                var_slots: HashMap::new(),
                fn_names: HashSet::new(),
                upvalue_slots,
            };
            for (j, param_name) in parameters.iter().enumerate() {
                inner_ctx.var_slots.insert(param_name.0.clone(), j as i32);
            }

            let mut inner_code = Vec::new();
            let local_count = parameters.len() as i32;
            let param_names: Vec<String> = parameters.iter().map(|(n, _)| n.clone()).collect();
            for stmt in body {
                lower_stmt(&mut inner_ctx, stmt, &mut inner_code, functions)?;
            }
            if !upvalues.is_empty() {
                inner_code.push(Inst {
                    opcode: Opcode::CloseUpvalue,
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
            inner_code.push(Inst {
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
            let fn_idx = functions.len() as i32;
            let upvalue_count = upvalues.len() as i32;
            functions.push(Function {
                name: name.clone(),
                param_count: parameters.len() as i32,
                param_names,
                local_count,
                constants: Vec::new(),
                upvalues,
                code: inner_code,
            });
            ctx.register_fn_name(name);
            let closure_reg = ctx.fresh();
            code.push(Inst {
                opcode: Opcode::Closure,
                dst: closure_reg,
                src1: fn_idx,
                src2: upvalue_count,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: String::new(),
                elem_type: String::new(),
                args: Vec::new(),
            });
            code.push(Inst {
                opcode: Opcode::Store,
                dst: closure_reg,
                src1: closure_reg,
                src2: -1,
                imm: 0,
                constant: crate::ir::Constant::nil(),
                name: name.clone(),
                elem_type: String::new(),
                args: Vec::new(),
            });
        }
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
            if let Some(&uv_idx) = ctx.upvalue_slots.get(name) {
                let reg = ctx.fresh();
                code.push(Inst {
                    opcode: Opcode::GetUpvalue,
                    dst: reg,
                    src1: uv_idx,
                    src2: -1,
                    imm: 0,
                    constant: crate::ir::Constant::nil(),
                    name: String::new(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
                Ok(reg)
            } else {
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
            match callee.as_str() {
                "len" => {
                    let arg_reg = lower_expr(ctx, &arguments[0], code)?;
                    let arg_ty = match &arguments[0] {
                        crate::ast::Expr::Array { .. } => VarType::Array,
                        crate::ast::Expr::Identifier { name } => ctx.var_type(name),
                        _ => VarType::Unknown,
                    };
                    let opcode = if arg_ty == VarType::Array {
                        Opcode::ArrayLen
                    } else {
                        Opcode::StrLen
                    };
                    let reg = ctx.fresh();
                    code.push(Inst {
                        opcode,
                        dst: reg,
                        src1: arg_reg,
                        src2: -1,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: Vec::new(),
                    });
                    Ok(reg)
                }
                "dict" => {
                    let reg = ctx.fresh();
                    code.push(Inst {
                        opcode: Opcode::DictNew,
                        dst: reg,
                        src1: -1,
                        src2: -1,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: Vec::new(),
                    });
                    ctx.set_var_type(callee, VarType::Array);
                    Ok(reg)
                }
                "dictSet" => {
                    let obj_reg = lower_expr(ctx, &arguments[0], code)?;
                    let key_reg = lower_expr(ctx, &arguments[1], code)?;
                    let val_reg = lower_expr(ctx, &arguments[2], code)?;
                    code.push(Inst {
                        opcode: Opcode::DictSet,
                        dst: val_reg,
                        src1: obj_reg,
                        src2: key_reg,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: Vec::new(),
                    });
                    Ok(obj_reg)
                }
                "dictGet" => {
                    let obj_reg = lower_expr(ctx, &arguments[0], code)?;
                    let key_reg = lower_expr(ctx, &arguments[1], code)?;
                    let reg = ctx.fresh();
                    code.push(Inst {
                        opcode: Opcode::DictGet,
                        dst: reg,
                        src1: obj_reg,
                        src2: key_reg,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: Vec::new(),
                    });
                    Ok(reg)
                }
                "dictHas" => {
                    let obj_reg = lower_expr(ctx, &arguments[0], code)?;
                    let key_reg = lower_expr(ctx, &arguments[1], code)?;
                    let reg = ctx.fresh();
                    code.push(Inst {
                        opcode: Opcode::DictHas,
                        dst: reg,
                        src1: obj_reg,
                        src2: key_reg,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: Vec::new(),
                    });
                    Ok(reg)
                }
                "dictLen" => {
                    let obj_reg = lower_expr(ctx, &arguments[0], code)?;
                    let reg = ctx.fresh();
                    code.push(Inst {
                        opcode: Opcode::DictLen,
                        dst: reg,
                        src1: obj_reg,
                        src2: -1,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: Vec::new(),
                    });
                    Ok(reg)
                }
                "strContains" => {
                    let s_reg = lower_expr(ctx, &arguments[0], code)?;
                    let sub_reg = lower_expr(ctx, &arguments[1], code)?;
                    let reg = ctx.fresh();
                    code.push(Inst {
                        opcode: Opcode::StrContains,
                        dst: reg,
                        src1: s_reg,
                        src2: sub_reg,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: Vec::new(),
                    });
                    Ok(reg)
                }
                "strIndexOf" => {
                    let s_reg = lower_expr(ctx, &arguments[0], code)?;
                    let sub_reg = lower_expr(ctx, &arguments[1], code)?;
                    let reg = ctx.fresh();
                    code.push(Inst {
                        opcode: Opcode::StrIndexOf,
                        dst: reg,
                        src1: s_reg,
                        src2: sub_reg,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: Vec::new(),
                    });
                    Ok(reg)
                }
                "strCharAt" => {
                    let s_reg = lower_expr(ctx, &arguments[0], code)?;
                    let idx_reg = lower_expr(ctx, &arguments[1], code)?;
                    let reg = ctx.fresh();
                    code.push(Inst {
                        opcode: Opcode::StrCharAt,
                        dst: reg,
                        src1: s_reg,
                        src2: idx_reg,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: Vec::new(),
                    });
                    Ok(reg)
                }
                "strSubstr" => {
                    let s_reg = lower_expr(ctx, &arguments[0], code)?;
                    let start_reg = lower_expr(ctx, &arguments[1], code)?;
                    let len_reg = lower_expr(ctx, &arguments[2], code)?;
                    let reg = ctx.fresh();
                    code.push(Inst {
                        opcode: Opcode::StrSubstr,
                        dst: reg,
                        src1: -1,
                        src2: -1,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: vec![s_reg, start_reg, len_reg],
                    });
                    Ok(reg)
                }
                "print" => {
                    let arg_reg = lower_expr(ctx, &arguments[0], code)?;
                    code.push(Inst {
                        opcode: Opcode::Print,
                        dst: arg_reg,
                        src1: 0,
                        src2: 0,
                        imm: 0,
                        constant: crate::ir::Constant::nil(),
                        name: String::new(),
                        elem_type: String::new(),
                        args: Vec::new(),
                    });
                    Ok(arg_reg)
                }
                _ => {
                    let mut arg_regs = Vec::new();
                    for arg in arguments {
                        arg_regs.push(lower_expr(ctx, arg, code)?);
                    }
                    let reg = ctx.fresh();
                    if ctx.is_named_function(callee) {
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
                    } else {
                        // CallClosure: load closure value from variable slot, then call
                        let closure_reg = ctx.fresh();
                        code.push(Inst {
                            opcode: Opcode::Load,
                            dst: closure_reg,
                            src1: ctx.var_slot(callee),
                            src2: -1,
                            imm: 0,
                            constant: crate::ir::Constant::nil(),
                            name: callee.clone(),
                            elem_type: String::new(),
                            args: Vec::new(),
                        });
                        code.push(Inst {
                            opcode: Opcode::CallClosure,
                            dst: reg,
                            src1: closure_reg,
                            src2: arg_regs.len() as i32,
                            imm: 0,
                            constant: crate::ir::Constant::nil(),
                            name: String::new(),
                            elem_type: String::new(),
                            args: arg_regs,
                        });
                    }
                    Ok(reg)
                }
            }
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
            let is_string = match &**object {
                crate::ast::Expr::Identifier { name } => ctx.var_type(name) == VarType::String,
                _ => false,
            };
            let opcode = if is_string { Opcode::StrCharAt } else { Opcode::ArrayGet };
            let reg = ctx.fresh();
            code.push(Inst {
                opcode,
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
        crate::ast::Expr::Ternary { condition, then_branch, else_branch } => {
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
            let then_reg = lower_expr(ctx, then_branch, code)?;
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
            let else_start = code.len() as i32;
            code[jump_false_idx as usize].src1 = else_start;
            let else_reg = lower_expr(ctx, else_branch, code)?;
            let end = code.len() as i32;
            code[jump_idx as usize].dst = end;
            if else_reg != then_reg {
                code.push(Inst {
                    opcode: Opcode::Move,
                    dst: then_reg,
                    src1: else_reg,
                    src2: -1,
                    imm: 0,
                    constant: crate::ir::Constant::nil(),
                    name: String::new(),
                    elem_type: String::new(),
                    args: Vec::new(),
                });
            }
            Ok(then_reg)
        }
    }
}

fn infer_var_type(ctx: &IRContext, init: &crate::ast::Expr) -> VarType {
    match init {
        crate::ast::Expr::Array { .. } => VarType::Array,
        crate::ast::Expr::Literal { value } => match value {
            crate::ast::Literal::String(_) => VarType::String,
            crate::ast::Literal::Int(_) => VarType::Int,
            crate::ast::Literal::Float(_) => VarType::Float,
            crate::ast::Literal::Bool(_) => VarType::Int,
            crate::ast::Literal::Nil => VarType::Unknown,
        },
        crate::ast::Expr::Identifier { name } => ctx.var_type(name),
        crate::ast::Expr::Call { callee, .. } => match callee.as_str() {
            "dict" => VarType::Array,
            "len" => VarType::Int,
            "strContains" | "strIndexOf" | "strCharAt" | "strSubstr" => VarType::String,
            _ => VarType::Unknown,
        },
        crate::ast::Expr::Binary { op, left, right } => {
            if *op == crate::ast::BinaryOp::Add {
                let lt = infer_var_type(ctx, left);
                let rt = infer_var_type(ctx, right);
                if lt == VarType::String || rt == VarType::String {
                    return VarType::String;
                }
            }
            VarType::Unknown
        }
        _ => VarType::Unknown,
    }
}

fn collect_idents(stmts: &[crate::ast::Stmt], idents: &mut Vec<String>, let_names: &mut HashSet<String>) {
    for stmt in stmts {
        match stmt {
            crate::ast::Stmt::Let { name, initializer, .. } => {
                let_names.insert(name.clone());
                if let Some(init) = initializer {
                    collect_expr_idents(init, idents);
                }
            }
            crate::ast::Stmt::Assign { value, .. } => {
                collect_expr_idents(value, idents);
            }
            crate::ast::Stmt::Expr { expression } => {
                collect_expr_idents(expression, idents);
            }
            crate::ast::Stmt::Return { value } => {
                if let Some(v) = value {
                    collect_expr_idents(v, idents);
                }
            }
            crate::ast::Stmt::If { condition, then_branch, else_branch } => {
                collect_expr_idents(condition, idents);
                collect_idents(then_branch, idents, let_names);
                if let Some(eb) = else_branch {
                    collect_idents(eb, idents, let_names);
                }
            }
            crate::ast::Stmt::While { condition, body } => {
                collect_expr_idents(condition, idents);
                collect_idents(body, idents, let_names);
            }
            crate::ast::Stmt::For { init, condition, update, body } => {
                if let Some(init) = init {
                    collect_idents(std::slice::from_ref(init), idents, let_names);
                }
                if let Some(cond) = condition {
                    collect_expr_idents(cond, idents);
                }
                if let Some(upd) = update {
                    collect_expr_idents(upd, idents);
                }
                collect_idents(body, idents, let_names);
            }
            crate::ast::Stmt::Block { statements } => {
                collect_idents(statements, idents, let_names);
            }
            crate::ast::Stmt::Try { try_body, catch_body } => {
                collect_idents(try_body, idents, let_names);
                collect_idents(catch_body, idents, let_names);
            }
            _ => {}
        }
    }
}

fn collect_expr_idents(expr: &crate::ast::Expr, idents: &mut Vec<String>) {
    match expr {
        crate::ast::Expr::Identifier { name } => {
            idents.push(name.clone());
        }
        crate::ast::Expr::Unary { operand, .. } => {
            collect_expr_idents(operand, idents);
        }
        crate::ast::Expr::Binary { left, right, .. } => {
            collect_expr_idents(left, idents);
            collect_expr_idents(right, idents);
        }
        crate::ast::Expr::Call { arguments, .. } => {
            for arg in arguments {
                collect_expr_idents(arg, idents);
            }
        }
        crate::ast::Expr::FieldAccess { object, .. } => {
            collect_expr_idents(object, idents);
        }
        crate::ast::Expr::Index { object, index } => {
            collect_expr_idents(object, idents);
            collect_expr_idents(index, idents);
        }
        crate::ast::Expr::Array { elements } => {
            for e in elements {
                collect_expr_idents(e, idents);
            }
        }
        crate::ast::Expr::Ternary { condition, then_branch, else_branch } => {
            collect_expr_idents(condition, idents);
            collect_expr_idents(then_branch, idents);
            collect_expr_idents(else_branch, idents);
        }
        _ => {}
    }
}
