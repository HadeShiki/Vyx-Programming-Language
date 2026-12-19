use std::collections::HashMap;
use crate::ir::{Constant, Module, Opcode};

#[derive(Debug, Clone, Copy, PartialEq)]
#[repr(u8)]
pub enum Op {
    PushConst = 1,
    PushReg = 2,
    LoadLocal = 3,
    StoreLocal = 4,
    Add = 5,
    Sub = 6,
    Mul = 7,
    Div = 8,
    Mod = 9,
    Negate = 10,
    Not = 11,
    Equal = 12,
    NotEqual = 13,
    Less = 14,
    Greater = 15,
    LessEqual = 16,
    GreaterEqual = 17,
    And = 18,
    Or = 19,
    NewArray = 20,
    ArrayGet = 21,
    ArraySet = 22,
    ArrayLen = 23,
    GetField = 24,
    SetField = 25,
    Jump = 26,
    JumpIfFalse = 27,
    JumpIfTrue = 28,
    Call = 29,
    Print = 30,
    Return = 31,
    Halt = 32,
    ReadLine = 33,
    ReadInt = 34,
    ReadDouble = 35,
    StrLen = 36,
    StrCharAt = 37,
    StrSubstr = 38,
    StrContains = 39,
    StrIndexOf = 40,
    StrSplit = 41,
    ArraySlice = 42,
    Move = 43,
    DictNew = 44,
    DictGet = 45,
    DictSet = 46,
    DictHas = 47,
    DictLen = 48,
    DictKeys = 49,
    PushHandler = 50,
    PopHandler = 51,
    LoadError = 52,
    ExitCall = 53,
    ReadFile = 54,
    WriteFile = 55,
    Closure = 60,
    GetUpvalue = 61,
    SetUpvalue = 62,
    CloseUpvalue = 63,
    CallClosure = 64,
    CallNative = 65,
}

#[derive(Debug, Clone)]
pub struct Inst {
    pub op: Op,
    pub a: i32,
    pub b: i32,
    pub c: i32,
}

#[derive(Debug, Clone)]
pub struct Proto {
    pub name: String,
    pub param_count: i32,
    pub local_count: i32,
    pub reg_count: i32,
    pub constants: Vec<Constant>,
    pub code: Vec<Inst>,
}

#[derive(Debug, Clone)]
pub struct BytecodeModule {
    pub functions: Vec<Proto>,
    pub main_index: i32,
}

struct LowerCtx {
    var_slots: HashMap<String, i32>,
    fn_indices: HashMap<String, i32>,
    const_pool: Vec<Constant>,
    next_slot: i32,
}

impl LowerCtx {
    fn new() -> Self {
        LowerCtx {
            var_slots: HashMap::new(),
            fn_indices: HashMap::new(),
            const_pool: Vec::new(),
            next_slot: 0,
        }
    }

    fn var_slot(&mut self, name: &str) -> i32 {
        if let Some(&slot) = self.var_slots.get(name) {
            return slot;
        }
        let slot = self.next_slot;
        self.var_slots.insert(name.to_string(), slot);
        self.next_slot += 1;
        slot
    }

    fn fn_index(&mut self, name: &str) -> i32 {
        if let Some(&idx) = self.fn_indices.get(name) {
            return idx;
        }
        panic!("unknown function '{}'", name);
    }

    fn const_index(&mut self, constant: Constant) -> i32 {
        let idx = self.const_pool.len() as i32;
        self.const_pool.push(constant);
        idx
    }
}

pub fn ir_to_bytecode(ir: &Module) -> BytecodeModule {
    // Pre-register function indices
    let mut fn_indices: HashMap<String, i32> = HashMap::new();
    for (i, fn_decl) in ir.functions.iter().enumerate() {
        fn_indices.insert(fn_decl.name.clone(), i as i32);
    }

    let mut functions = Vec::new();
    for ir_fn in &ir.functions {
        let mut ctx = LowerCtx::new();
        ctx.fn_indices = fn_indices.clone();

        // Register parameters as slots using their actual names
        for (j, param_name) in ir_fn.param_names.iter().enumerate() {
            ctx.var_slots.insert(param_name.clone(), j as i32);
        }
        ctx.next_slot = ir_fn.param_count;

        let mut code = Vec::new();
        let mut max_reg: i32 = -1;
        for ir_inst in &ir_fn.code {
            lower_inst(ir_inst, &mut ctx, &mut code);
            // Track max register used
            let regs = match ir_inst.opcode {
                // Writes dst only
                Opcode::Constant | Opcode::Load | Opcode::Negate | Opcode::Not
                | Opcode::ArrayLen | Opcode::StrLen | Opcode::DictNew | Opcode::DictLen
                | Opcode::Closure | Opcode::GetUpvalue => vec![ir_inst.dst],
                // Writes dst, reads src1 (object/array)
                Opcode::ArrayGet | Opcode::GetField => {
                    vec![ir_inst.dst, ir_inst.src1]
                }
                // NewArray: writes dst, reads src1 (size register)
                Opcode::NewArray => vec![ir_inst.dst, ir_inst.src1],
                // Store / SetUpvalue: reads src1 (value)
                Opcode::Store | Opcode::SetUpvalue => vec![ir_inst.src1],
                // Binary / ArraySet: dst, src1, src2 all registers
                Opcode::Add | Opcode::Sub | Opcode::Mul | Opcode::Div | Opcode::Mod
                | Opcode::Equal | Opcode::NotEqual | Opcode::Less | Opcode::Greater
                | Opcode::LessEqual | Opcode::GreaterEqual | Opcode::And | Opcode::Or
                | Opcode::ArraySet => {
                    vec![ir_inst.dst, ir_inst.src1, ir_inst.src2]
                }
                // SetField: src1 (object), dst (value); imm is field index
                Opcode::SetField => vec![ir_inst.src1, ir_inst.dst],
                // Move: dst <- src1
                Opcode::Move => vec![ir_inst.dst, ir_inst.src1],
                // JumpIfFalse/JumpIfTrue: dst is the condition register
                Opcode::JumpIfFalse | Opcode::JumpIfTrue => vec![ir_inst.dst],
                // Call/CallNative/CallClosure: writes dst
                Opcode::Call | Opcode::CallNative | Opcode::CallClosure => vec![ir_inst.dst],
                // Print: reads src1
                Opcode::Print => vec![ir_inst.src1],
                // String ops
                Opcode::StrCharAt | Opcode::StrContains | Opcode::StrIndexOf => {
                    vec![ir_inst.dst, ir_inst.src1, ir_inst.src2]
                }
                // StrSubstr: writes dst, reads all args
                Opcode::StrSubstr => {
                    let mut regs = vec![ir_inst.dst];
                    regs.extend(ir_inst.args.iter());
                    regs
                }
                // Dict ops
                Opcode::DictGet | Opcode::DictHas => {
                    vec![ir_inst.dst, ir_inst.src1, ir_inst.src2]
                }
                Opcode::DictSet => vec![ir_inst.src1, ir_inst.src2, ir_inst.dst],
                // Return: may write dst
                Opcode::Return => {
                    if ir_inst.dst >= 0 {
                        vec![ir_inst.dst]
                    } else {
                        vec![]
                    }
                }
                _ => vec![],
            };
            for &r in &regs {
                if r > max_reg { max_reg = r; }
            }
        }

        let reg_count = if max_reg >= 0 { max_reg + 1 } else { 0 };

        functions.push(Proto {
            name: ir_fn.name.clone(),
            param_count: ir_fn.param_count,
            local_count: ctx.next_slot,
            reg_count,
            constants: ctx.const_pool,
            code,
        });
    }

    let main_index = ir.main_index;
    BytecodeModule {
        functions,
        main_index,
    }
}

fn lower_inst(ir: &crate::ir::Inst, ctx: &mut LowerCtx, code: &mut Vec<Inst>) {
    match ir.opcode {
        Opcode::Constant => {
            let ci = ctx.const_index(ir.constant.clone());
            code.push(Inst { op: Op::PushConst, a: ir.dst, b: ci, c: 0 });
        }
        Opcode::Load => {
            let slot = ctx.var_slot(&ir.name);
            code.push(Inst { op: Op::LoadLocal, a: ir.dst, b: slot, c: 0 });
        }
        Opcode::Store => {
            let slot = ctx.var_slot(&ir.name);
            code.push(Inst { op: Op::StoreLocal, a: ir.src1, b: slot, c: 0 });
        }
        Opcode::Add => {
            code.push(Inst { op: Op::Add, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::Sub => {
            code.push(Inst { op: Op::Sub, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::Mul => {
            code.push(Inst { op: Op::Mul, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::Div => {
            code.push(Inst { op: Op::Div, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::Mod => {
            code.push(Inst { op: Op::Mod, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::Negate => {
            code.push(Inst { op: Op::Negate, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::Not => {
            code.push(Inst { op: Op::Not, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::Equal => {
            code.push(Inst { op: Op::Equal, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::NotEqual => {
            code.push(Inst { op: Op::NotEqual, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::Less => {
            code.push(Inst { op: Op::Less, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::Greater => {
            code.push(Inst { op: Op::Greater, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::LessEqual => {
            code.push(Inst { op: Op::LessEqual, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::GreaterEqual => {
            code.push(Inst { op: Op::GreaterEqual, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::And => {
            code.push(Inst { op: Op::And, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::Or => {
            code.push(Inst { op: Op::Or, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::NewArray => {
            code.push(Inst { op: Op::NewArray, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::ArrayGet => {
            code.push(Inst { op: Op::ArrayGet, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::ArraySet => {
            code.push(Inst { op: Op::ArraySet, a: ir.src1, b: ir.src2, c: ir.dst });
        }
        Opcode::ArrayLen => {
            code.push(Inst { op: Op::ArrayLen, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::StrLen => {
            code.push(Inst { op: Op::StrLen, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::StrCharAt => {
            code.push(Inst { op: Op::StrCharAt, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::StrSubstr => {
            for &arg in &ir.args {
                code.push(Inst { op: Op::PushReg, a: arg, b: 0, c: 0 });
            }
            code.push(Inst { op: Op::StrSubstr, a: ir.dst, b: ir.args.len() as i32, c: 0 });
        }
        Opcode::StrContains => {
            code.push(Inst { op: Op::StrContains, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::StrIndexOf => {
            code.push(Inst { op: Op::StrIndexOf, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::DictNew => {
            code.push(Inst { op: Op::DictNew, a: ir.dst, b: 0, c: 0 });
        }
        Opcode::DictGet => {
            code.push(Inst { op: Op::DictGet, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::DictSet => {
            code.push(Inst { op: Op::DictSet, a: ir.src1, b: ir.src2, c: ir.dst });
        }
        Opcode::DictHas => {
            code.push(Inst { op: Op::DictHas, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::DictLen => {
            code.push(Inst { op: Op::DictLen, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::GetField => {
            code.push(Inst { op: Op::GetField, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::SetField => {
            code.push(Inst { op: Op::SetField, a: ir.src1, b: 0, c: ir.src2 });
        }
        Opcode::Jump => {
            code.push(Inst { op: Op::Jump, a: ir.dst, b: 0, c: 0 });
        }
        Opcode::JumpIfFalse => {
            code.push(Inst { op: Op::JumpIfFalse, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::JumpIfTrue => {
            code.push(Inst { op: Op::JumpIfTrue, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::Move => {
            code.push(Inst { op: Op::Move, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::Print => {
            code.push(Inst { op: Op::Print, a: ir.dst, b: 0, c: 0 });
        }
        Opcode::Call => {
            if ir.name == "print" && ir.args.len() == 1 {
                code.push(Inst { op: Op::Print, a: ir.args[0], b: 0, c: 0 });
                return;
            }
            let fn_idx = ctx.fn_index(&ir.name);
            let argc = ir.src2;
            for &arg in &ir.args {
                code.push(Inst { op: Op::PushReg, a: arg, b: 0, c: 0 });
            }
            code.push(Inst { op: Op::Call, a: ir.dst, b: fn_idx, c: argc });
        }
        Opcode::Closure => {
            code.push(Inst { op: Op::Closure, a: ir.dst, b: ir.src1, c: ir.src2 });
        }
        Opcode::GetUpvalue => {
            code.push(Inst { op: Op::GetUpvalue, a: ir.dst, b: ir.src1, c: 0 });
        }
        Opcode::SetUpvalue => {
            code.push(Inst { op: Op::SetUpvalue, a: ir.src1, b: ir.dst, c: 0 });
        }
        Opcode::CloseUpvalue => {
            code.push(Inst { op: Op::CloseUpvalue, a: -1, b: 0, c: 0 });
        }
        Opcode::CallClosure => {
            let argc = ir.src2;
            for &arg in &ir.args {
                code.push(Inst { op: Op::PushReg, a: arg, b: 0, c: 0 });
            }
            code.push(Inst { op: Op::CallClosure, a: ir.dst, b: ir.src1, c: argc });
        }
        Opcode::Return => {
            if ir.dst >= 0 {
                code.push(Inst { op: Op::Return, a: ir.dst, b: 0, c: 0 });
            } else {
                code.push(Inst { op: Op::Return, a: -1, b: 0, c: 0 });
            }
        }
        Opcode::CallNative => {
            let fn_idx = ctx.fn_index(&ir.name);
            let argc = ir.src2;
            for &arg in &ir.args {
                code.push(Inst { op: Op::PushReg, a: arg, b: 0, c: 0 });
            }
            code.push(Inst { op: Op::CallNative, a: ir.dst, b: fn_idx, c: argc });
        }
        _ => {
            code.push(Inst { op: Op::Halt, a: 0, b: 0, c: 0 });
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_op_enum_values() {
        assert_eq!(Op::PushConst as u8, 1);
        assert_eq!(Op::Return as u8, 31);
        assert_eq!(Op::CallNative as u8, 65);
    }
}
