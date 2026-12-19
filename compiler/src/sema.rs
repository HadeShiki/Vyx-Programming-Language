use crate::ast::{BinaryOp, Expr, FunctionDecl, Literal, Module, Stmt, UnaryOp};

#[derive(Debug, Clone, PartialEq)]
pub enum Type {
    Nil,
    Bool,
    Int,
    Float,
    String,
    Function,
    Unknown,
    Auto,
}

impl Type {
    pub fn name(&self) -> &'static str {
        match self {
            Type::Nil => "nil",
            Type::Bool => "bool",
            Type::Int => "int",
            Type::Float => "float",
            Type::String => "string",
            Type::Function => "fn",
            Type::Unknown => "unknown",
            Type::Auto => "auto",
        }
    }

    pub fn is_assignable_to(&self, target: &Type) -> bool {
        if *self == Type::Unknown || *self == Type::Auto {
            return true;
        }
        if *target == Type::Auto {
            return true;
        }
        if *self == Type::Nil && *target != Type::Nil {
            return true; // nil assignable to anything in this MVP
        }
        self == target
    }
}

#[derive(Debug)]
pub struct Symbol {
    pub name: String,
    pub ty: Type,
    pub is_const: bool,
    pub initialized: bool,
}

pub struct SymbolTable {
    scopes: Vec<Vec<Symbol>>,
}

impl SymbolTable {
    pub fn new() -> Self {
        SymbolTable { scopes: vec![Vec::new()] }
    }

    pub fn push_scope(&mut self) {
        self.scopes.push(Vec::new());
    }

    pub fn pop_scope(&mut self) {
        if self.scopes.len() > 1 {
            self.scopes.pop();
        }
    }

    pub fn declare(&mut self, name: String, ty: Type, is_const: bool) -> Result<(), String> {
        let scope = self.scopes.last_mut().unwrap();
        if scope.iter().any(|s| s.name == name) {
            return Err(format!("redeclaration of '{}'", name));
        }
        scope.push(Symbol { name, ty, is_const, initialized: false });
        Ok(())
    }

    pub fn resolve(&self, name: &str) -> Option<&Symbol> {
        for scope in self.scopes.iter().rev() {
            if let Some(sym) = scope.iter().find(|s| s.name == name) {
                return Some(sym);
            }
        }
        None
    }

    pub fn resolve_mut(&mut self, name: &str) -> Option<&mut Symbol> {
        for scope in self.scopes.iter_mut().rev() {
            if let Some(sym) = scope.iter_mut().find(|s| s.name == name) {
                return Some(sym);
            }
        }
        None
    }

    pub fn set_initialized(&mut self, name: &str) -> Result<(), String> {
        match self.resolve_mut(name) {
            Some(sym) => { sym.initialized = true; Ok(()) }
            None => Err(format!("undefined variable '{}'", name)),
        }
    }
}

pub struct SemanticAnalyzer {
    table: SymbolTable,
    current_return_type: Type,
    errors: Vec<String>,
}

impl SemanticAnalyzer {
    pub fn new() -> Self {
        SemanticAnalyzer {
            table: SymbolTable::new(),
            current_return_type: Type::Unknown,
            errors: Vec::new(),
        }
    }

    pub fn declare_external_fn(&mut self, name: &str) {
        let _ = self.table.declare(name.to_string(), Type::Function, false);
    }

    pub fn analyze(module: &Module) -> Result<Module, String> {
        let mut analyzer = SemanticAnalyzer::new();
        // Register built-in functions
        analyzer.table.declare("print".to_string(), Type::Function, false)?;
        analyzer.table.declare("len".to_string(), Type::Function, false)?;
        analyzer.table.declare("dict".to_string(), Type::Function, false)?;
        analyzer.table.declare("dictSet".to_string(), Type::Function, false)?;
        analyzer.table.declare("dictGet".to_string(), Type::Function, false)?;
        analyzer.table.declare("dictHas".to_string(), Type::Function, false)?;
        analyzer.table.declare("dictLen".to_string(), Type::Function, false)?;
        analyzer.table.declare("strContains".to_string(), Type::Function, false)?;
        analyzer.table.declare("strIndexOf".to_string(), Type::Function, false)?;
        analyzer.table.declare("strCharAt".to_string(), Type::Function, false)?;
        analyzer.table.declare("strSubstr".to_string(), Type::Function, false)?;
        analyzer.check_module(module)?;
        if !analyzer.errors.is_empty() {
            return Err(analyzer.errors.join("\n"));
        }
        Ok(module.clone())
    }

    pub fn analyze_with_externals(module: &Module, external_fns: &[&str]) -> Result<Module, String> {
        let mut analyzer = SemanticAnalyzer::new();
        analyzer.table.declare("print".to_string(), Type::Function, false)?;
        analyzer.table.declare("len".to_string(), Type::Function, false)?;
        analyzer.table.declare("dict".to_string(), Type::Function, false)?;
        analyzer.table.declare("dictSet".to_string(), Type::Function, false)?;
        analyzer.table.declare("dictGet".to_string(), Type::Function, false)?;
        analyzer.table.declare("dictHas".to_string(), Type::Function, false)?;
        analyzer.table.declare("dictLen".to_string(), Type::Function, false)?;
        analyzer.table.declare("strContains".to_string(), Type::Function, false)?;
        analyzer.table.declare("strIndexOf".to_string(), Type::Function, false)?;
        analyzer.table.declare("strCharAt".to_string(), Type::Function, false)?;
        analyzer.table.declare("strSubstr".to_string(), Type::Function, false)?;
        for fn_name in external_fns {
            analyzer.declare_external_fn(fn_name);
        }
        analyzer.check_module(module)?;
        if !analyzer.errors.is_empty() {
            return Err(analyzer.errors.join("\n"));
        }
        Ok(module.clone())
    }

    fn check_module(&mut self, module: &Module) -> Result<(), String> {
        // First pass: register all function names
        for fn_decl in &module.functions {
            let _ = fn_decl.parameters.iter().map(|(_, ann)| {
                ann.as_ref().map(|a| self.type_from_annotation(a)).unwrap_or(Type::Auto)
            }).collect::<Vec<_>>();
            let _ = fn_decl.return_annotation.as_ref()
                .map(|a| self.type_from_annotation(a))
                .unwrap_or(Type::Unknown);
            // Register function as a symbol
            self.table.declare(fn_decl.name.clone(), Type::Function, false)?;
        }

        // Second pass: check statements
        for stmt in &module.statements {
            self.check_statement(stmt)?;
        }

        // Third pass: check function bodies
        for fn_decl in &module.functions {
            self.check_function(fn_decl, false)?;
        }

        Ok(())
    }

    fn check_function(&mut self, fn_decl: &FunctionDecl, is_nested: bool) -> Result<(), String> {
        if !is_nested {
            self.table.push_scope();
        }
        let ret_type = fn_decl.return_annotation.as_ref()
            .map(|a| self.type_from_annotation(a))
            .unwrap_or(Type::Unknown);
        let old_return = std::mem::replace(&mut self.current_return_type, ret_type);

        // Register parameters
        for (name, ann) in &fn_decl.parameters {
            let ty = ann.as_ref().map(|a| self.type_from_annotation(a)).unwrap_or(Type::Auto);
            self.table.declare(name.clone(), ty, false)?;
            self.table.set_initialized(name)?;
        }

        for stmt in &fn_decl.body {
            self.check_statement(stmt)?;
        }

        self.current_return_type = old_return;
        if !is_nested {
            self.table.pop_scope();
        }
        Ok(())
    }

    fn check_statement(&mut self, stmt: &Stmt) -> Result<(), String> {
        match stmt {
            Stmt::Let { name, annotation, initializer, is_const } => {
                let ty = annotation.as_ref()
                    .map(|a| self.type_from_annotation(a))
                    .unwrap_or_else(|| {
                        initializer.as_ref()
                            .map(|e| self.infer_expr_type(e).unwrap_or(Type::Unknown))
                            .unwrap_or(Type::Unknown)
                    });
                self.table.declare(name.clone(), ty.clone(), *is_const)?;
                if let Some(init) = initializer {
                    let init_ty = self.infer_expr_type(init)?;
                    if !init_ty.is_assignable_to(&ty) {
                        self.errors.push(format!("type mismatch: cannot assign {} to {}", init_ty.name(), ty.name()));
                    }
                }
                self.table.set_initialized(name)?;
            }
            Stmt::Import { path: _ } => {
                // Import resolution is handled by the driver; just check it's a string literal
            }
            Stmt::Return { value } => {
                if let Some(v) = value {
                    let v_ty = self.infer_expr_type(v)?;
                    if self.current_return_type != Type::Unknown
                        && !v_ty.is_assignable_to(&self.current_return_type)
                    {
                        self.errors.push(format!("return type mismatch: expected {}, got {}", self.current_return_type.name(), v_ty.name()));
                    }
                }
            }
            Stmt::If { condition, then_branch, else_branch } => {
                let cond_ty = self.infer_expr_type(condition)?;
                if cond_ty != Type::Bool && cond_ty != Type::Unknown {
                    self.errors.push(format!("if condition must be bool, got {}", cond_ty.name()));
                }
                self.table.push_scope();
                for s in then_branch { self.check_statement(s)?; }
                self.table.pop_scope();
                if let Some(eb) = else_branch {
                    self.table.push_scope();
                    for s in eb { self.check_statement(s)?; }
                    self.table.pop_scope();
                }
            }
            Stmt::While { condition, body } => {
                let cond_ty = self.infer_expr_type(condition)?;
                if cond_ty != Type::Bool && cond_ty != Type::Unknown {
                    self.errors.push(format!("while condition must be bool, got {}", cond_ty.name()));
                }
                self.table.push_scope();
                for s in body { self.check_statement(s)?; }
                self.table.pop_scope();
            }
            Stmt::For { init, condition, update, body } => {
                if let Some(init) = init {
                    self.check_statement(init)?;
                }
                if let Some(cond) = condition {
                    let cond_ty = self.infer_expr_type(cond)?;
                    if cond_ty != Type::Bool && cond_ty != Type::Unknown {
                        self.errors.push(format!("for condition must be bool, got {}", cond_ty.name()));
                    }
                }
                if let Some(upd) = update {
                    self.infer_expr_type(upd)?;
                }
                self.table.push_scope();
                for s in body { self.check_statement(s)?; }
                self.table.pop_scope();
            }
            Stmt::Block { statements } => {
                self.table.push_scope();
                for s in statements { self.check_statement(s)?; }
                self.table.pop_scope();
            }
            Stmt::Assign { name, value } => {
                let sym = self.table.resolve(name).ok_or_else(|| format!("undefined variable '{}'", name))?;
                let sym_ty = sym.ty.clone();
                let is_const = sym.is_const;
                if is_const {
                    self.errors.push(format!("cannot assign to const '{}'", name));
                }
                let value_ty = self.infer_expr_type(value)?;
                if !value_ty.is_assignable_to(&sym_ty) {
                    self.errors.push(format!("type mismatch: cannot assign {} to {}", value_ty.name(), sym_ty.name()));
                }
                self.table.set_initialized(name)?;
            }
            Stmt::Expr { expression } => {
                self.infer_expr_type(expression)?;
            }
            Stmt::Break | Stmt::Continue => {}
            Stmt::Try { try_body, catch_body } => {
                self.table.push_scope();
                for s in try_body { self.check_statement(s)?; }
                self.table.pop_scope();
                self.table.push_scope();
                for s in catch_body { self.check_statement(s)?; }
                self.table.pop_scope();
            }
            Stmt::Struct { name: _, fields: _ } => {}
            Stmt::Enum { name: _, variants: _ } => {}
            Stmt::Function { name, parameters, return_annotation, body } => {
                self.table.declare(name.clone(), Type::Function, false)?;
                self.table.set_initialized(name)?;
                let fn_decl = FunctionDecl {
                    name: name.clone(),
                    parameters: parameters.clone(),
                    return_annotation: return_annotation.clone(),
                    body: body.clone(),
                };
                self.check_function(&fn_decl, true)?;
            }
        }
        Ok(())
    }

    fn infer_expr_type(&mut self, expr: &Expr) -> Result<Type, String> {
        match expr {
            Expr::Literal { value } => Ok(match value {
                Literal::Nil => Type::Nil,
                Literal::Bool(_) => Type::Bool,
                Literal::Int(_) => Type::Int,
                Literal::Float(_) => Type::Float,
                Literal::String(_) => Type::String,
            }),
            Expr::Identifier { name } => {
                match self.table.resolve(name) {
                    Some(sym) => {
                        if !sym.initialized {
                            self.errors.push(format!("use of possibly uninitialized variable '{}'", name));
                        }
                        Ok(sym.ty.clone())
                    }
                    None => {
                        self.errors.push(format!("undefined variable '{}'", name));
                        Ok(Type::Unknown)
                    }
                }
            }
            Expr::Unary { op, operand } => {
                let operand_ty = self.infer_expr_type(operand)?;
                match op {
                    UnaryOp::Not => {
                        if operand_ty != Type::Bool && operand_ty != Type::Unknown {
                            self.errors.push(format!("'!' requires bool operand, got {}", operand_ty.name()));
                        }
                        Ok(Type::Bool)
                    }
                    UnaryOp::Negate => {
                        if operand_ty != Type::Int && operand_ty != Type::Float && operand_ty != Type::Unknown {
                            self.errors.push(format!("'-' requires numeric operand, got {}", operand_ty.name()));
                        }
                        Ok(operand_ty)
                    }
                }
            }
            Expr::Binary { left, op, right } => {
                let left_ty = self.infer_expr_type(left)?;
                let right_ty = self.infer_expr_type(right)?;
                match op {
                    BinaryOp::Add | BinaryOp::Sub | BinaryOp::Mul | BinaryOp::Div | BinaryOp::Mod => {
                        if *op == BinaryOp::Add {
                            // String concatenation is allowed
                            if left_ty == Type::String && right_ty == Type::String {
                                return Ok(Type::String);
                            }
                            if left_ty == Type::String || right_ty == Type::String {
                                if left_ty != Type::Unknown && left_ty != Type::String {
                                    self.errors.push(format!("left operand must be string or numeric for +, got {}", left_ty.name()));
                                }
                                if right_ty != Type::Unknown && right_ty != Type::String {
                                    self.errors.push(format!("right operand must be string or numeric for +, got {}", right_ty.name()));
                                }
                                return Ok(Type::String);
                            }
                        }
                        if left_ty != Type::Int && left_ty != Type::Float && left_ty != Type::Unknown && left_ty != Type::Auto {
                            self.errors.push(format!("left operand must be numeric, got {}", left_ty.name()));
                        }
                        if right_ty != Type::Int && right_ty != Type::Float && right_ty != Type::Unknown && right_ty != Type::Auto {
                            self.errors.push(format!("right operand must be numeric, got {}", right_ty.name()));
                        }
                        if left_ty == Type::Float || right_ty == Type::Float {
                            Ok(Type::Float)
                        } else {
                            Ok(Type::Int)
                        }
                    }
                    BinaryOp::Equal | BinaryOp::NotEqual => Ok(Type::Bool),
                    BinaryOp::Less | BinaryOp::Greater | BinaryOp::LessEqual | BinaryOp::GreaterEqual => {
                        if left_ty != Type::Int && left_ty != Type::Float && left_ty != Type::Unknown && left_ty != Type::Auto {
                            self.errors.push(format!("left operand must be numeric, got {}", left_ty.name()));
                        }
                        if right_ty != Type::Int && right_ty != Type::Float && right_ty != Type::Unknown && right_ty != Type::Auto {
                            self.errors.push(format!("right operand must be numeric, got {}", right_ty.name()));
                        }
                        Ok(Type::Bool)
                    }
                    BinaryOp::And | BinaryOp::Or => {
                        if left_ty != Type::Bool && left_ty != Type::Unknown {
                            self.errors.push(format!("left operand must be bool, got {}", left_ty.name()));
                        }
                        if right_ty != Type::Bool && right_ty != Type::Unknown {
                            self.errors.push(format!("right operand must be bool, got {}", right_ty.name()));
                        }
                        Ok(Type::Bool)
                    }
                }
            }
            Expr::Call { callee, arguments } => {
                if let Some(sym) = self.table.resolve(callee) {
                    if sym.ty != Type::Function {
                        self.errors.push(format!("'{}' is not a function", callee));
                    }
                    // In this MVP we don't track function signatures precisely; just check arg count loosely
                    if arguments.len() > 8 {
                        self.errors.push(format!("too many arguments to call to '{}'", callee));
                    }
                } else {
                    self.errors.push(format!("undefined function '{}'", callee));
                }
                for arg in arguments {
                    self.infer_expr_type(arg)?;
                }
                // Built-in return types
                let builtin_ty = match callee.as_str() {
                    "len" => Type::Int,
                    "dict" => Type::Unknown,
                    "dictGet" => Type::Unknown,
                    "dictHas" => Type::Bool,
                    "dictLen" => Type::Int,
                    "strContains" => Type::Bool,
                    "strIndexOf" => Type::Int,
                    "strCharAt" => Type::String,
                    "strSubstr" => Type::String,
                    "print" => Type::Nil,
                    _ => Type::Unknown,
                };
                Ok(builtin_ty)
            }
            Expr::FieldAccess { object, field: _ } => {
                self.infer_expr_type(object)?;
                Ok(Type::Unknown)
            }
            Expr::Index { object, index: _ } => {
                self.infer_expr_type(object)?;
                Ok(Type::Unknown)
            }
            Expr::Array { elements } => {
                for e in elements { self.infer_expr_type(e)?; }
                Ok(Type::Unknown)
            }
            Expr::Ternary { condition, then_branch, else_branch } => {
                let cond_ty = self.infer_expr_type(condition)?;
                if cond_ty != Type::Bool && cond_ty != Type::Unknown {
                    self.errors.push(format!("ternary condition must be bool, got {}", cond_ty.name()));
                }
                self.infer_expr_type(then_branch)?;
                self.infer_expr_type(else_branch)?;
                Ok(Type::Unknown)
            }
        }
    }

    fn type_from_annotation(&self, ann: &str) -> Type {
        match ann {
            "int" => Type::Int,
            "float" => Type::Float,
            "bool" => Type::Bool,
            "string" => Type::String,
            "nil" => Type::Nil,
            _ => Type::Unknown,
        }
    }

}
