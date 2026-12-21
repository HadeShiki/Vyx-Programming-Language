use std::process::exit;

use crate::{compile_and_bundle, compile_file};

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
        Ok(module) => module,
        Err(error) => {
            eprintln!("{}", error);
            exit(1);
        }
    };

    let out_path = output_path.unwrap_or_else(|| {
        let path = std::path::Path::new(input_path);
        let stem = path.file_stem().unwrap_or_default().to_string_lossy();
        format!("{}.vxx", stem)
    });

    if let Err(error) = compile_and_bundle(&module, &out_path) {
        eprintln!("error: {}", error);
        exit(1);
    }
}
