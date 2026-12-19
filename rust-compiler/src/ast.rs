#[derive(Debug, Clone)]
pub struct Module {
    pub statements: Vec<Stmt>,
    pub functions: Vec<FunctionDecl>,
}

#[derive(Debug, Clone)]
pub enum Stmt {
    Let { name: String, annotation: Option<String>, initializer: Option<Expr>, is_const: bool },
    Import { path: String },
    Return { value: Option<Expr> },
    If { condition: Expr, then_branch: Vec<Stmt>, else_branch: Option<Vec<Stmt>> },
    While { condition: Expr, body: Vec<Stmt> },
    For { init: Option<Box<Stmt>>, condition: Option<Expr>, update: Option<Expr>, body: Vec<Stmt> },
    Block { statements: Vec<Stmt> },
    Assign { name: String, value: Expr },
    Expr { expression: Expr },
    Break,
    Continue,
    Try { try_body: Vec<Stmt>, catch_body: Vec<Stmt> },
    Struct { name: String, fields: Vec<(String, String)> },
    Enum { name: String, variants: Vec<String> },
    Function { name: String, parameters: Vec<(String, Option<String>)>, return_annotation: Option<String>, body: Vec<Stmt> },
}

#[derive(Debug, Clone)]
pub enum Expr {
    Literal { value: Literal },
    Identifier { name: String },
    Unary { op: UnaryOp, operand: Box<Expr> },
    Binary { left: Box<Expr>, op: BinaryOp, right: Box<Expr> },
    Call { callee: String, arguments: Vec<Expr> },
    FieldAccess { object: Box<Expr>, field: String },
    Index { object: Box<Expr>, index: Box<Expr> },
    Array { elements: Vec<Expr> },
    Ternary { condition: Box<Expr>, then_branch: Box<Expr>, else_branch: Box<Expr> },
}

#[derive(Debug, Clone)]
pub enum Literal {
    Nil,
    Bool(bool),
    Int(i64),
    Float(f64),
    String(String),
}

#[derive(Debug, Clone, Copy)]
pub enum UnaryOp {
    Not,
    Negate,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum BinaryOp {
    Add, Sub, Mul, Div, Mod,
    Equal, NotEqual, Less, Greater, LessEqual, GreaterEqual,
    And, Or,
}

#[derive(Debug, Clone)]
pub struct FunctionDecl {
    pub name: String,
    pub parameters: Vec<(String, Option<String>)>, // (name, annotation)
    pub return_annotation: Option<String>,
    pub body: Vec<Stmt>,
}

impl Module {
    pub fn new() -> Self {
        Module { statements: Vec::new(), functions: Vec::new() }
    }
}
