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

    let module = match compile_file(input_path) {
        Ok(m) => m,
        Err(e) => {
            eprintln!("{}", e);
            exit(1);
        }
    };

    let out_path = output_path.unwrap_or_else(|| {
        let p = std::path::Path::new(input_path);
        let stem = p.file_stem().unwrap_or_default().to_string_lossy();
        format!("{}.vxx", stem)
    });

    if let Err(e) = compile_and_bundle(&module, &out_path) {
        eprintln!("error: {}", e);
        exit(1);
    }
}

pub fn compile_file(path: &str) -> Result<ir::Module, String> {
    compile_file_with_externals(path, &[])
}

pub fn compile_files(paths: &[&str]) -> Result<ir::Module, String> {
    if paths.is_empty() {
        return Err("no input files".into());
    }

    /* Parse every file into an AST module. */
    let mut asts: Vec<ast::Module> = Vec::new();
    for path in paths {
        asts.push(parse_file(path)?);
    }

    /* Merge ASTs: concatenate all function declarations; top-level
       statements come from the first (main) file. */
    let mut merged = ast::Module::new();
    for ast in &asts {
        merged.functions.extend(ast.functions.clone());
    }
    merged.statements = asts[0].statements.clone();

    /* Semantic analysis on the merged module — all functions are now
       visible to every call site, so cross-module calls resolve. */
    let checked = sema::SemanticAnalyzer::analyze(&merged)?;

    /* Lower to IR. */
    lower::lower_module(&checked)
}

pub fn compile_file_with_externals(path: &str, external_fns: &[&str]) -> Result<ir::Module, String> {
    let ast = match parse_file(path) {
        Ok(a) => a,
        Err(e) => return Err(e),
    };

    let checked = match sema::SemanticAnalyzer::analyze_with_externals(&ast, external_fns) {
        Ok(m) => m,
        Err(e) => return Err(e),
    };

    lower::lower_module(&checked)
}

pub fn merge_modules(modules: Vec<ir::Module>) -> Result<ir::Module, String> {
    if modules.is_empty() {
        return Err("no modules to merge".into());
    }

    let mut functions: Vec<ir::Function> = Vec::new();
    let mut seen_names: std::collections::HashSet<String> = std::collections::HashSet::new();
    let mut main_index: Option<i32> = None;

    for (mi, module) in modules.iter().enumerate() {
        for (fi, func) in module.functions.iter().enumerate() {
        if seen_names.contains(&func.name) {
            return Err(format!("duplicate function '{}' across modules", func.name));
        }
            seen_names.insert(func.name.clone());
        }

        if mi == 0 {
            main_index = Some(functions.len() as i32 + module.main_index);
        }

        functions.extend(module.functions.clone());
    }

    Ok(ir::Module {
        functions,
        main_index: main_index.unwrap_or(-1),
    })
}

pub fn compile_and_bundle(module: &ir::Module, output_path: &str) -> Result<(), String> {
    let bytecode = bytecode::ir_to_bytecode(module);
    bundle::write_bundle(&bytecode, output_path)
}

pub fn parse_file(path: &str) -> Result<ast::Module, String> {
    let source = match std::fs::read_to_string(path) {
        Ok(s) => s,
        Err(e) => return Err(format!("cannot read '{}': {}", path, e)),
    };
    let tokens = lexer::Lexer::new(&source, path).tokenize()?;
    parser::Parser::new(tokens).parse_module()
}

fn sema_and_lower(ast: &ast::Module) -> Result<ir::Module, String> {
    let checked = sema::SemanticAnalyzer::analyze(ast)?;
    lower::lower_module(&checked)
}
