use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::process::Command;
use vyx_rustc::{compile_and_bundle, compile_files};

#[derive(Debug, Clone)]
struct Package {
    name: String,
    version: String,
    main: String,
}

#[derive(Debug, Clone)]
struct Dependency {
    _name: String,
    path: PathBuf,
}

#[derive(Debug, Clone)]
struct Manifest {
    package: Package,
    dependencies: Vec<Dependency>,
    root: PathBuf,
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() < 2 {
        eprintln!("usage: vyx-pkg <init|build|run> [options]");
        std::process::exit(1);
    }

    match args[1].as_str() {
        "init" => cmd_init(&args[2..]),
        "build" => cmd_build(),
        "run" => cmd_run(),
        other => {
            eprintln!("unknown command: {}", other);
            std::process::exit(1);
        }
    }
}

fn cmd_init(args: &[String]) {
    let name = if args.is_empty() {
        "myapp".to_string()
    } else {
        args[0].clone()
    };
    let root = std::env::current_dir().expect("cannot get current dir");
    let src_dir = root.join("src");
    let _ = std::fs::create_dir_all(&src_dir);

    let manifest = format!(
        r#"[package]
name = "{}"
version = "0.1.0"
main = "src/main.vyx"

[dependencies]
"#,
        name
    );
    std::fs::write(root.join("vyx.toml"), &manifest).expect("cannot write vyx.toml");

    let main_vyx = format!(
        r#"fn main() {{
    print("hello from {}");
}}
"#,
        name
    );
    std::fs::write(src_dir.join("main.vyx"), &main_vyx).expect("cannot write src/main.vyx");

    println!("initialized package '{}'", name);
}

fn cmd_build() {
    let root = std::env::current_dir().expect("cannot get current dir");
    let manifest_path = root.join("vyx.toml");
    let manifest = match read_manifest(&manifest_path) {
        Ok(m) => m,
        Err(e) => {
            eprintln!("error: {}", e);
            std::process::exit(1);
        }
    };

    /* Collect all .vyx files from main package and all dependencies. */
    let mut all_files: Vec<PathBuf> = Vec::new();

    let src_dir = manifest.root.join("src");
    if src_dir.is_dir() {
        collect_vyx_files(&src_dir, &mut all_files);
    }

    /* Also add the explicit main entry point if it's outside src/. */
    let main_path = manifest.root.join(&manifest.package.main);
    let main_key = main_path.to_string_lossy().replace('/', "\\");
    if main_path.exists() && !all_files.iter().any(|p| p.to_string_lossy().replace('/', "\\") == main_key) {
        all_files.push(main_path);
    } else if !main_path.exists() {
        eprintln!("error: main source '{}' not found", main_path.display());
        std::process::exit(1);
    }

    for dep in &manifest.dependencies {
        let dep_src = dep.path.join("src");
        if dep_src.is_dir() {
            collect_vyx_files(&dep_src, &mut all_files);
        }
    }

    /* Dedup while preserving order, comparing normalized path strings. */
    let mut seen: HashMap<String, bool> = HashMap::new();
    all_files.retain(|p| {
        let key = p.to_string_lossy().replace('/', "\\");
        if seen.contains_key(&key) {
            false
        } else {
            seen.insert(key, true);
            true
        }
    });

    /* Compile all files together as one merged module so cross-module
       calls resolve. */
    let path_strings: Vec<String> = all_files.iter()
        .map(|p| p.to_string_lossy().into_owned())
        .collect();
    let path_strs: Vec<&str> = path_strings.iter()
        .map(|s| s.as_str())
        .collect();
    let merged = match vyx_rustc::compile_files(&path_strs) {
        Ok(m) => m,
        Err(e) => {
            eprintln!("error: {}", e);
            std::process::exit(1);
        }
    };

    let out_name = format!("{}.vxx", manifest.package.name);
    let out_path = root.join(&out_name);

    if let Err(e) = vyx_rustc::compile_and_bundle(&merged, &out_path.to_string_lossy()) {
        eprintln!("error: {}", e);
        std::process::exit(1);
    }

    println!("built {}", out_path.display());
}

fn cmd_run() {
    let root = std::env::current_dir().expect("cannot get current dir");
    let manifest_path = root.join("vyx.toml");
    let manifest = match read_manifest(&manifest_path) {
        Ok(m) => m,
        Err(e) => {
            eprintln!("error: {}", e);
            std::process::exit(1);
        }
    };

    let out_name = format!("{}.vxx", manifest.package.name);
    let out_path = root.join(&out_name);

    /* Build first. */
    cmd_build();

    /* Run via the Vyx VM. */
    let vm_bin = find_vyx_binary();
    let status = Command::new(&vm_bin)
        .arg("run-bundle")
        .arg(out_path.to_string_lossy().as_ref())
        .status()
        .unwrap_or_else(|e| {
            eprintln!("error: cannot run '{}': {}", vm_bin, e);
            std::process::exit(1);
        });

    if !status.success() {
        std::process::exit(1);
    }
}

fn find_vyx_binary() -> String {
    /* Look for vyx.exe next to the pkg binary, or on PATH. */
    if let Ok(exe) = std::env::current_exe() {
        if let Some(dir) = exe.parent() {
            for candidate in &["vyx.exe", "vyx"] {
                let p = dir.join(candidate);
                if p.is_file() {
                    return p.to_string_lossy().into_owned();
                }
            }
        }
    }
    "vyx".to_string()
}

fn collect_vyx_files(dir: &Path, out: &mut Vec<PathBuf>) {
    if let Ok(entries) = std::fs::read_dir(dir) {
        for entry in entries.flatten() {
            let path = entry.path();
            if path.is_dir() {
                collect_vyx_files(&path, out);
            } else if path.extension().map_or(false, |e| e == "vyx") {
                out.push(path);
            }
        }
    }
}

fn read_manifest(path: &Path) -> Result<Manifest, String> {
    let content = std::fs::read_to_string(path)
        .map_err(|e| format!("cannot read '{}': {}", path.display(), e))?;

    let root = path
        .parent()
        .ok_or_else(|| format!("manifest has no parent directory: {}", path.display()))?
        .to_path_buf();

    let mut section: Option<String> = None;
    let mut package: Option<Package> = None;
    let mut dependencies: Vec<Dependency> = Vec::new();

    for line in content.lines() {
        let line = line.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }

        if let Some(rest) = line.strip_prefix('[') {
            let rest = rest.trim_end_matches(']').trim();
            section = Some(rest.to_string());
            continue;
        }

        if let Some(eq_pos) = line.find('=') {
            let key = line[..eq_pos].trim();
            let value = line[eq_pos + 1..].trim();

            match section.as_deref() {
                Some("package") => {
                    let pkg = package.get_or_insert_with(|| Package {
                        name: String::new(),
                        version: String::new(),
                        main: String::new(),
                    });
                    match key {
                        "name" => pkg.name = unquote(value),
                        "version" => pkg.version = unquote(value),
                        "main" => pkg.main = unquote(value),
                        _ => {}
                    }
                }
                Some("dependencies") => {
                    let dep_path = parse_dep_path(value);
                    dependencies.push(Dependency {
                        _name: key.to_string(),
                        path: root.join(dep_path),
                    });
                }
                _ => {}
            }
        }
    }

    let pkg = package.ok_or_else(|| "manifest missing [package] section".to_string())?;
    if pkg.name.is_empty() {
        return Err("package name is required".to_string());
    }
    if pkg.main.is_empty() {
        return Err("package main is required".to_string());
    }

    Ok(Manifest {
        package: pkg,
        dependencies,
        root,
    })
}

fn unquote(s: &str) -> String {
    let s = s.trim();
    if s.starts_with('"') && s.ends_with('"') {
        s[1..s.len() - 1].to_string()
    } else {
        s.to_string()
    }
}

fn parse_dep_path(value: &str) -> PathBuf {
    /* Handle: { path = "../foo" } */
    if let Some(path_key_pos) = value.find("path =") {
        let after = &value[path_key_pos + "path =".len()..];
        let v = unquote(after.trim_end_matches('}').trim());
        PathBuf::from(v)
    } else {
        PathBuf::from(value)
    }
}
