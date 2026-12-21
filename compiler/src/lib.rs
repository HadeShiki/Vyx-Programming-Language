pub mod backend;
pub mod cli;
pub mod frontend;
pub mod ir;
pub mod package;
pub mod sema;

use std::collections::HashSet;

use frontend::ast;
use sema::SemanticAnalyzer;

pub fn compile_file(path: &str) -> Result<ir::Module, String> {
    compile_file_with_externals(path, &[])
}

pub fn compile_files(paths: &[&str]) -> Result<ir::Module, String> {
    if paths.is_empty() {
        return Err("no input files".into());
    }

    let mut asts: Vec<ast::Module> = Vec::new();
    for path in paths {
        asts.push(parse_file(path)?);
    }

    let mut merged = ast::Module::new();
    for module in &asts {
        merged.functions.extend(module.functions.clone());
        merged.statements.extend(module.statements.clone());
    }

    let checked = SemanticAnalyzer::analyze(&merged)?;
    ir::lower::lower_module(&checked)
}

pub fn compile_file_with_externals(path: &str, external_fns: &[&str]) -> Result<ir::Module, String> {
    let module = parse_file(path)?;
    let checked = SemanticAnalyzer::analyze_with_externals(&module, external_fns)?;
    ir::lower::lower_module(&checked)
}

pub fn merge_modules(modules: Vec<ir::Module>) -> Result<ir::Module, String> {
    if modules.is_empty() {
        return Err("no modules to merge".into());
    }

    let mut functions: Vec<ir::Function> = Vec::new();
    let mut seen_names: HashSet<String> = HashSet::new();
    let mut main_index: Option<i32> = None;

    for (index, module) in modules.iter().enumerate() {
        for func in &module.functions {
            if !seen_names.insert(func.name.clone()) {
                return Err(format!("duplicate function '{}' across modules", func.name));
            }
        }

        if index == 0 {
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
    let bytecode = backend::bytecode::ir_to_bytecode(module);
    backend::bundle::write_bundle(&bytecode, output_path)
}

pub fn parse_file(path: &str) -> Result<ast::Module, String> {
    let source = std::fs::read_to_string(path)
        .map_err(|e| format!("cannot read '{}': {}", path, e))?;
    let tokens = frontend::lexer::Lexer::new(&source, path).tokenize()?;
    frontend::parser::Parser::new(tokens).parse_module()
}
