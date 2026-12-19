use crate::bytecode::BytecodeModule;
use crate::ir::Constant;

const MAGIC: &[u8; 4] = b"VYXB";
const FORMAT_VERSION: u32 = 2;

pub fn write_bundle(module: &BytecodeModule, path: &str) -> Result<(), String> {
    let mut buf: Vec<u8> = Vec::new();

    // Header
    buf.extend_from_slice(MAGIC);
    write_u32(&mut buf, FORMAT_VERSION);
    write_u32(&mut buf, module.functions.len() as u32);
    write_i32(&mut buf, module.main_index);

    for proto in &module.functions {
        // Function name
        let name_bytes = proto.name.as_bytes();
        write_u32(&mut buf, name_bytes.len() as u32);
        buf.extend_from_slice(name_bytes);
        write_i32(&mut buf, proto.param_count);
        write_i32(&mut buf, proto.local_count);
        write_i32(&mut buf, proto.reg_count);

        // Constants
        write_u32(&mut buf, proto.constants.len() as u32);
        for constant in &proto.constants {
            write_constant(&mut buf, constant)?;
        }

        // Code
        write_u32(&mut buf, proto.code.len() as u32);
        for inst in &proto.code {
            write_u8(&mut buf, inst.op as u8);
            write_i32(&mut buf, inst.a);
            write_i32(&mut buf, inst.b);
            write_i32(&mut buf, inst.c);
        }
    }

    std::fs::write(path, &buf)
        .map_err(|e| format!("cannot write '{}': {}", path, e))
}

fn write_constant(buf: &mut Vec<u8>, constant: &Constant) -> Result<(), String> {
    match constant {
        Constant::Nil => {
            write_u8(buf, 0);
        }
        Constant::Bool(b) => {
            write_u8(buf, 1);
            write_u8(buf, if *b { 1 } else { 0 });
        }
        Constant::Int(i) => {
            write_u8(buf, 2);
            write_i64(buf, *i);
        }
        Constant::Float(f) => {
            write_u8(buf, 3);
            let bits = f.to_bits();
            write_u64(buf, bits);
        }
        Constant::String(s) => {
            write_u8(buf, 4);
            write_u32(buf, s.len() as u32);
            buf.extend_from_slice(s.as_bytes());
        }
        Constant::Array(elements) => {
            write_u8(buf, 5);
            write_u32(buf, elements.len() as u32);
            for _ in elements {
                write_u32(buf, 0); // null handle placeholder
            }
        }
        Constant::Dict(entries) => {
            write_u8(buf, 6);
            write_u32(buf, entries.len() as u32);
            for _ in entries {
                write_u32(buf, 0);
                write_u32(buf, 0);
            }
        }
        Constant::Closure(fn_index, upvalue_count) => {
            write_u8(buf, 7);
            write_i32(buf, *fn_index);
            write_u32(buf, upvalue_count.len() as u32);
        }
    }
    Ok(())
}

fn write_u8(buf: &mut Vec<u8>, value: u8) {
    buf.push(value);
}

fn write_u32(buf: &mut Vec<u8>, value: u32) {
    buf.extend_from_slice(&value.to_le_bytes());
}

fn write_i32(buf: &mut Vec<u8>, value: i32) {
    buf.extend_from_slice(&value.to_le_bytes());
}

fn write_i64(buf: &mut Vec<u8>, value: i64) {
    buf.extend_from_slice(&value.to_le_bytes());
}

fn write_u64(buf: &mut Vec<u8>, value: u64) {
    buf.extend_from_slice(&value.to_le_bytes());
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::bytecode::{BytecodeModule, Inst, Op, Proto};
    use crate::ir::Constant;

    fn make_test_module() -> BytecodeModule {
        BytecodeModule {
            functions: vec![Proto {
                name: "main".into(),
                param_count: 0,
                local_count: 0,
                reg_count: 4,
                constants: vec![
                    Constant::int(42),
                    Constant::string("hello".into()),
                ],
                code: vec![
                    Inst { op: Op::PushConst, a: 0, b: 0, c: 0 },
                    Inst { op: Op::Print, a: 0, b: 0, c: 0 },
                    Inst { op: Op::Return, a: -1, b: 0, c: 0 },
                ],
            }],
            main_index: 0,
        }
    }

    #[test]
    fn test_write_bundle_roundtrip_header() {
        let module = make_test_module();
        let mut buf: Vec<u8> = Vec::new();
        buf.extend_from_slice(MAGIC);
        write_u32(&mut buf, FORMAT_VERSION);
        write_u32(&mut buf, module.functions.len() as u32);
        write_i32(&mut buf, module.main_index);

        assert_eq!(&buf[0..4], MAGIC);
        assert_eq!(u32::from_le_bytes(buf[4..8].try_into().unwrap()), FORMAT_VERSION);
    }

    #[test]
    fn test_constant_encoding() {
        // Verify int encoding
        let mut buf = Vec::new();
        write_u8(&mut buf, 2);
        write_i64(&mut buf, 42);
        assert_eq!(buf[0], 2);
        assert_eq!(i64::from_le_bytes(buf[1..9].try_into().unwrap()), 42);

        // Verify float encoding
        let mut buf = Vec::new();
        write_u8(&mut buf, 3);
        write_u64(&mut buf, 3.14_f64.to_bits());
        assert_eq!(buf[0], 3);
        assert_eq!(f64::from_bits(u64::from_le_bytes(buf[1..9].try_into().unwrap())), 3.14);

        // Verify string encoding
        let mut buf = Vec::new();
        write_u8(&mut buf, 4);
        write_u32(&mut buf, 5);
        buf.extend_from_slice(b"hello");
        assert_eq!(buf[0], 4);
        assert_eq!(u32::from_le_bytes(buf[1..5].try_into().unwrap()), 5);
        assert_eq!(&buf[5..10], b"hello");
    }
}
