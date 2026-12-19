pub mod ast;
pub mod bundle;
pub mod bytecode;
pub mod ir;
pub mod lexer;
pub mod lower;
pub mod parser;
pub mod sema;

use std::process::exit;

pub fn run() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() < 2 {
        eprintln!("usage: vyx-rustc <file.vyx> [-o <out.vxx>]");
        exit(1);
    }
    let input_path = &args[1];
    let mut output_path: Option<String> = None;
    let mut i = 2;
    while i < args.len() {
        if args[i] == "-o" && i + 1 < args.len() {
            output_path = Some(args[i + 1].clone());
            i += 2;
        } else {
            i += 1;
        }
    }

    let source = match std::fs::read_to_string(input_path) {
        Ok(s) => s,
        Err(e) => {
            eprintln!("error: cannot read '{}': {}", input_path, e);
            exit(1);
        }
    };

    let ast = match lexer_and_parse(&source, input_path) {
        Ok(a) => a,
        Err(e) => {
            eprintln!("{}", e);
            exit(1);
        }
    };

    let ir_module = match sema_and_lower(&ast) {
        Ok(m) => m,
        Err(e) => {
            eprintln!("{}", e);
            exit(1);
        }
    };

    let bytecode = bytecode::ir_to_bytecode(&ir_module);

    let out_path = output_path.unwrap_or_else(|| {
        let p = std::path::Path::new(input_path);
        let stem = p.file_stem().unwrap_or_default().to_string_lossy();
        format!("{}.vxx", stem)
    });

    if let Err(e) = bundle::write_bundle(&bytecode, &out_path) {
        eprintln!("error: {}", e);
        exit(1);
    }
}

fn lexer_and_parse(source: &str, path: &str) -> Result<ast::Module, String> {
    let tokens = lexer::Lexer::new(source, path).tokenize()?;
    parser::Parser::new(tokens).parse_module()
}

fn sema_and_lower(ast: &ast::Module) -> Result<ir::Module, String> {
    let checked = sema::SemanticAnalyzer::analyze(ast)?;
    lower::lower_module(&checked)
}
