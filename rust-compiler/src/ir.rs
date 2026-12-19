use std::fmt;

#[derive(Debug, Clone, PartialEq)]
pub enum Opcode {
    Constant,
    Load,
    Store,
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Negate,
    Not,
    Equal,
    NotEqual,
    Less,
    Greater,
    LessEqual,
    GreaterEqual,
    And,
    Or,
    NewArray,
    ArrayGet,
    ArraySet,
    ArrayLen,
    ArraySlice,
    GetField,
    SetField,
    Jump,
    JumpIfFalse,
    JumpIfTrue,
    Call,
    Print,
    ReadLine,
    ReadInt,
    ReadDouble,
    StrLen,
    StrCharAt,
    StrSubstr,
    StrContains,
    StrIndexOf,
    StrSplit,
    DictNew,
    DictGet,
    DictSet,
    DictHas,
    DictLen,
    DictKeys,
    PushHandler,
    PopHandler,
    LoadError,
    Exit,
    ReadFile,
    WriteFile,
    Move,
    Return,
    Closure,
    GetUpvalue,
    SetUpvalue,
    CloseUpvalue,
    CallClosure,
    CallNative,
}

impl fmt::Display for Opcode {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{:?}", self)
    }
}

#[derive(Debug, Clone, PartialEq)]
pub enum Constant {
    Nil,
    Bool(bool),
    Int(i64),
    Float(f64),
    String(String),
    Array(Vec<u32>),      // GC handles at runtime; null at bundle time
    Dict(Vec<(u32, u32)>), // (key, value) GC handles
    Closure(i32, Vec<u32>), // fnIndex + upvalue count
}

impl Constant {
    pub fn nil() -> Self { Constant::Nil }
    pub fn bool(b: bool) -> Self { Constant::Bool(b) }
    pub fn int(i: i64) -> Self { Constant::Int(i) }
    pub fn float(f: f64) -> Self { Constant::Float(f) }
    pub fn string(s: String) -> Self { Constant::String(s) }
}

#[derive(Debug, Clone)]
pub struct Inst {
    pub opcode: Opcode,
    pub dst: i32,
    pub src1: i32,
    pub src2: i32,
    pub imm: i32,
    pub constant: Constant,
    pub name: String,
    pub elem_type: String,
    pub args: Vec<i32>,
}

#[derive(Debug, Clone)]
pub struct Function {
    pub name: String,
    pub param_count: i32,
    pub param_names: Vec<String>,
    pub local_count: i32,
    pub constants: Vec<Constant>,
    pub upvalues: Vec<crate::ir::Upvalue>,
    pub code: Vec<Inst>,
}

#[derive(Debug, Clone)]
pub struct Module {
    pub functions: Vec<Function>,
    pub main_index: i32,
}

#[derive(Debug, Clone)]
pub struct Upvalue {
    pub index: i32,
    pub is_local: bool,
    pub reg_or_slot: i32,
}
