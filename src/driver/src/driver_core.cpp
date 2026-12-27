#include "vyx/driver/driver.hpp"

#include "vyx/llvm/llvm_emitter.hpp"
#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/vm/bundle.hpp"
#include "vyx/vm/disasm.hpp"
#include "vyx/vm/validate.hpp"
#include "vyx/vm/vm.hpp"
#include "vyx/frontend/ast_printer.hpp"
#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/ir_printer.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/ir/passes.hpp"
#include "vyx/sema/module_resolver.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"
#include "vyx/support/version.hpp"
#include "vyx/support/toml.hpp"
#include "vyx/support/package.hpp"
#include "vyx/support/pack.hpp"
#include "lsp.hpp"
#include "dap.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "vyx/driver/driver_core.hpp"
#include "vyx/driver/driver_pkg.hpp"
namespace vyx {
namespace {

void printUsage() {
    std::cout << "vyx " << kVersion << '\n'
              << "usage:\n"
              << "  vyx --version\n"
              << "  vyx run <file.vyx>\n"
              << "  vyx build <file.vyx> [-o <out.vxx>]\n"
              << "  vyx run-bundle <file.vxx>\n"
              << "  vyx check <file.vyx>\n"
              << "  vyx disasm <file.vyx|file.vxx>\n"
              << "  vyx stats <file.vyx>\n"
              << "  vyx --ast <file.vyx>\n"
              << "  vyx --ir <file.vyx>\n"
              << "  vyx --tokens <file.vyx>\n"
              << "  vyx --emit-llvm <file.vyx> [-o <out.ll>]\n"
              << "  vyx --emit-native <file.vyx> [-o <out>]\n"
              << "  vyx fmt <file.vyx> [-o <out.vyx>]\n"
              << "  vyx repl\n"
              << "  vyx lsp\n"
              << "  vyx debug <file.vyx>\n"
              << "  vyx pkg <init|add|remove|list|install>\n";
}


std::optional<std::string> readFileText(const std::string& path) {    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return text;
}

bool writeTextFile(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out << text;
    return static_cast<bool>(out);
}

std::string defaultBundlePath(const std::string& sourcePath) {
    std::size_t dot = sourcePath.find_last_of('.');
    if (dot == std::string::npos) return sourcePath + ".vxx";
    return sourcePath.substr(0, dot) + ".vxx";
}

std::string defaultExePath(const std::string& sourcePath) {
#ifdef _WIN32
    const char* ext = ".exe";
#else
    const char* ext = "";
#endif
    std::size_t dot = sourcePath.find_last_of('.');
    if (dot == std::string::npos) return sourcePath + ext;
    return sourcePath.substr(0, dot) + ext;
}

std::optional<std::string> optionValue(const std::vector<std::string>& args, const std::string& flag) {
    for (std::size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] == flag) return args[i + 1];
    }
    return std::nullopt;
}

struct Pipeline {
    SourceBuffer source;
    DiagnosticEngine diagnostics;
    ast::Module module;
    ir::Module irModule;
    bool ok = false;

    Pipeline(std::string name, std::string text)
        : source(std::move(name), std::move(text)), diagnostics(&source) {}
};

std::string exeDir() {
#ifdef _WIN32
    char buf[MAX_PATH];
    DWORD len = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (len == 0 || len == MAX_PATH) return ".";
    std::string path(buf, len);
    auto pos = path.find_last_of("\\/");
    if (pos == std::string::npos) return ".";
    return path.substr(0, pos);
#else
    try {
        auto p = std::filesystem::read_symlink("/proc/self/exe");
        return p.parent_path().string();
    } catch (...) {
        return ".";
    }
#endif
}

std::string findStdlibDir() {
    std::filesystem::path dir = exeDir();
    while (true) {
        std::error_code ec;
        if (std::filesystem::exists(dir / "stdlib", ec) && !ec) {
            return (dir / "stdlib").string() + "/";
        }
        if (!dir.has_parent_path() || dir.parent_path() == dir) break;
        dir = dir.parent_path();
    }
    return "stdlib/";
}

std::optional<Pipeline> runFrontEnd(const std::string& path, bool withSema) {
    auto text = readFileText(path);
    if (!text) {
        std::cerr << "error: cannot read '" << path << "'\n";
        return std::nullopt;
    }
    Pipeline pipeline(path, std::move(*text));
    Lexer lexer(pipeline.source, pipeline.diagnostics);
    std::vector<Token> tokens = lexer.scanAll();
    Parser parser(std::move(tokens), pipeline.diagnostics);
    pipeline.module = parser.parseModule();
    if (withSema && !pipeline.diagnostics.hasErrors()) {
        SemanticAnalyzer analyzer(pipeline.diagnostics);
        (void)analyzer.analyze(pipeline.module);
    }
    if (pipeline.diagnostics.hasErrors()) {
        std::cerr << pipeline.diagnostics.render();
        pipeline.ok = false;
        return pipeline;
    }
    pipeline.ok = true;
    return pipeline;
}

bool hasSuffix(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

/* Resolver configured the same way for every source-level command. */
/* vyx.toml configuration. Only the [vyx] table is read. */
struct VyxConfig {
    std::uint64_t gcThreshold = 10000;
    std::vector<std::string> searchPaths;
};

VyxConfig loadVyxToml(const std::string& cwd) {
    VyxConfig cfg;
    auto text = readFileText(cwd + "/vyx.toml");
    if (!text) return cfg;
    TomlTable root = parseToml(*text);
    auto it = root.find("vyx");
    if (it == root.end() || it->second.type != TomlValue::Type::Table) return cfg;
    const TomlTable& vyx = it->second.table;
    auto git = vyx.find("gc_threshold");
    if (git != vyx.end() && git->second.type == TomlValue::Type::String) {
        try { cfg.gcThreshold = std::stoull(git->second.str); } catch (...) {}
    }
    auto sit = vyx.find("search_paths");
    if (sit != vyx.end() && sit->second.type == TomlValue::Type::Table) {
        for (const auto& [key, val] : sit->second.table) {
            if (val.type == TomlValue::Type::String) cfg.searchPaths.push_back(val.str);
        }
    }
    return cfg;
}

static VyxConfig gConfig;

ModuleResolver makeResolver() {
    gConfig = loadVyxToml(".");
    ModuleResolver resolver({"."});
    resolver.addSearchPath(".");
    resolver.addSearchPath("packages/");
    resolver.addSearchPath(findStdlibDir());
    for (const auto& p : gConfig.searchPaths) resolver.addSearchPath(p);

    if (const char* pkgEnv = std::getenv("VYX_PACKAGES_DIR")) resolver.addPackageRoot(pkgEnv);
    else if (const char* home = std::getenv("HOME")) resolver.addPackageRoot(std::string(home) + "/.vyx/packages");
    else resolver.addPackageRoot(".vyx-store");

    resolver.registerNative("math_sqrt");
    resolver.registerNative("math_sin");
    resolver.registerNative("math_cos");
    resolver.registerNative("math_pow");
    resolver.registerNative("math_floor");
    resolver.registerNative("math_ceil");
    resolver.registerNative("math_abs");
    resolver.registerNative("time_now");
    resolver.registerNative("time_sleep_ms");
    resolver.registerNative("random_seed");
    resolver.registerNative("random_int");
    resolver.registerNative("random_double");
    resolver.registerNative("fs_exists");
    resolver.registerNative("fs_list_dir");
    resolver.registerNative("fs_read_file");
    resolver.registerNative("fs_write_file");
    resolver.registerNative("fs_remove");
    resolver.registerNative("pack_standalone");
    resolver.registerNative("str_chr");
    resolver.registerNative("str_ord");
    resolver.registerNative("arg_count");
    resolver.registerNative("arg_at");
    resolver.registerNative("gfx_create");
    resolver.registerNative("gfx_destroy");
    resolver.registerNative("gfx_should_close");
    resolver.registerNative("gfx_poll");
    resolver.registerNative("gfx_begin_frame");
    resolver.registerNative("gfx_end_frame");
    resolver.registerNative("gfx_clear");
    resolver.registerNative("gfx_elapsed");
    resolver.registerNative("gfx_delta_time");
    resolver.registerNative("gfx_camera");
    resolver.registerNative("gfx_camera_look_at");
    resolver.registerNative("gfx_mesh_create");
    resolver.registerNative("gfx_mesh_cube");
    resolver.registerNative("gfx_mesh_quad");
    resolver.registerNative("gfx_mesh_destroy");
    resolver.registerNative("gfx_material_lit");
    resolver.registerNative("gfx_material_unlit");
    resolver.registerNative("gfx_material_destroy");
    resolver.registerNative("gfx_set_light_direction");
    resolver.registerNative("gfx_set_light_color");
    resolver.registerNative("gfx_draw");
    resolver.registerNative("gfx_rect");
    resolver.registerNative("gfx_line");
    resolver.registerNative("gfx_tri");
    resolver.registerNative("gfx_cube");
    resolver.registerNative("gfx_shape");
    resolver.registerNative("gfx_circle");
    resolver.registerNative("gfx_ring");
    resolver.registerNative("gfx_backend");
    resolver.registerNative("gfx_width");
    resolver.registerNative("gfx_height");
    resolver.registerNative("gfx_save_bmp");
    resolver.registerNative("gfx_key_down");
    resolver.registerNative("gfx_key_pressed");
    resolver.registerNative("gfx_mouse_x");
    resolver.registerNative("gfx_mouse_y");
    resolver.registerNative("gfx_mouse_delta_x");
    resolver.registerNative("gfx_mouse_delta_y");
    resolver.registerNative("gfx_map");
    resolver.registerNative("gfx_last_error");
    resolver.registerNative("gc_unlock");
    resolver.registerNative("gc_lock");
    resolver.registerNative("gc_is_unlocked");
    resolver.registerNative("gc_collect");
    resolver.registerNative("gc_collect_force");
    resolver.registerNative("gc_verify");
    resolver.registerNative("gc_alloc_raw");
    resolver.registerNative("gc_free_raw");

    return resolver;
}

int commandRun(const std::string& path, const std::vector<std::string>& programArgs) {
    ModuleResolver resolver = makeResolver();
    std::string error;
    vm::BytecodeModule bytecode = resolver.loadProgram(path, error);
    if (bytecode.functions.empty() && !error.empty()) {
        reportError(error);
        return 1;
    }
    vm::Vm vm(bytecode.gcMode);
    vm.setGcThreshold(gConfig.gcThreshold);
    vm.setProgramArgs(programArgs);
    if (!vm.run(bytecode, error)) {
        reportError(error);
        return 1;
    }
    return vm.exitCode().value_or(0);
}

int commandBuild(const std::string& path, const std::optional<std::string>& output) {
    ModuleResolver resolver = makeResolver();
    std::string error;
    vm::BytecodeModule bytecode = resolver.loadProgram(path, error);
    if (bytecode.functions.empty() && !error.empty()) {
        reportError(error);
        return 1;
    }
    std::string outPath = output.value_or(defaultBundlePath(path));
    if (!vm::saveBundle(bytecode, outPath, error)) {
        reportError(error);
        return 1;
    }
    std::cout << "wrote " << outPath << '\n';
    return 0;
}

int commandBuildStandalone(const std::string& path, const std::optional<std::string>& output) {
    ModuleResolver resolver = makeResolver();
    std::string error;
    vm::BytecodeModule bytecode = resolver.loadProgram(path, error);
    if (bytecode.functions.empty() && !error.empty()) {
        reportError(error);
        return 1;
    }
    std::string exe = output.value_or("");
    if (exe.empty()) {
        exe = path;
        const std::size_t dot = exe.find_last_of('.');
        if (dot != std::string::npos) exe = exe.substr(0, dot);
        exe += ".exe";
    }
    const std::string tmp = exe + ".tmp.vxx";
    if (!vm::saveBundle(bytecode, tmp, error)) {
        reportError(error);
        return 1;
    }
    if (!vyx::support::packStandalone(tmp, exe, error)) {
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
        reportError(error);
        return 1;
    }
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    std::cout << "wrote " << exe << "\n";
    return 0;
}

int commandRunBundle(const std::string& path, const std::vector<std::string>& programArgs) {
    vm::BytecodeModule module;
    std::string error;
    if (!vm::loadBundle(path, module, error)) {
        reportError(error);
        return 1;
    }
    if (!vm::validateBytecode(module, error)) {
        reportError(error);
        return 1;
    }
    vm::Vm vm(module.gcMode);
    vm.setGcThreshold(gConfig.gcThreshold);
    vm.setProgramArgs(programArgs);
    if (!vm.run(module, error)) {
        reportError(error);
        return 1;
    }
    return vm.exitCode().value_or(0);
}

/* Front-run the whole pipeline and report health: imports, sema, optimiser,
   IR verification, bytecode emission and bytecode validation. */
int commandCheck(const std::string& path) {
    std::string error;

    /* A bundle has already been through the pipeline: loading it validates the
       bytecode, so all that is left is to report on it. */
    if (hasSuffix(path, ".vxx")) {
        vm::BytecodeModule bundle;
        if (!vm::loadBundle(path, bundle, error)) {
            reportError(error);
            return 1;
        }
        std::size_t instructions = 0;
        for (const vm::Proto& proto : bundle.functions) instructions += proto.code.size();
        std::cout << "ok: " << path << " (bundle)\n"
                  << "  functions   " << bundle.functions.size() << '\n'
                  << "  bytecode    " << instructions << " instructions\n";
        return 0;
    }

    ModuleResolver resolver = makeResolver();

    ir::Module irModule;
    if (!resolver.loadIrProgram(path, irModule, error)) {
        reportError(error);
        return 1;
    }

    vm::BytecodeModule bytecode = emitBytecode(irModule);
    if (!vm::validateBytecode(bytecode, error)) {
        reportError(error);
        return 1;
    }

    std::size_t irInstructions = 0;
    for (const ir::Function& fn : irModule.functions) irInstructions += fn.code.size();
    std::size_t byteInstructions = 0;
    for (const vm::Proto& proto : bytecode.functions) byteInstructions += proto.code.size();

    std::cout << "ok: " << path << '\n'
              << "  functions   " << irModule.functions.size() << '\n'
              << "  ir          " << irInstructions << " instructions\n"
              << "  bytecode    " << byteInstructions << " instructions\n";
    const ir::PassStats& s = resolver.lastOptimizationStats();
    std::cout << "  optimized   " << s.instructionsBefore << " -> " << s.instructionsAfter
              << " instructions (" << s.constantsFolded << " folded, " << s.copiesPropagated
              << " copies, " << s.deadInstructions << " dead, " << s.branchesFolded
              << " branches, " << s.jumpsThreaded << " jumps, " << s.unreachableRemoved
              << " unreachable)\n";
    return 0;
}

int commandDisasm(const std::string& path) {
    std::string error;

    if (hasSuffix(path, ".vxx")) {
        vm::BytecodeModule module;
        if (!vm::loadBundle(path, module, error)) {
            reportError(error);
            return 1;
        }
        std::cout << vm::disassemble(module);
        return 0;
    }

    ModuleResolver resolver = makeResolver();
    ir::Module irModule;
    if (!resolver.loadIrProgram(path, irModule, error)) {
        reportError(error);
        return 1;
    }
    std::cout << "; optimized ir\n" << vm::disassemble(irModule);
    std::cout << "; bytecode\n" << vm::disassemble(emitBytecode(irModule));
    return 0;
}

int commandFmt(const std::string& path, const std::optional<std::string>& output) {
    auto pipeline = runFrontEnd(path, false);
    if (!pipeline || !pipeline->ok) return 1;
    std::string text = formatModule(pipeline->module);
    std::string outPath = output.value_or(path);
    if (!writeTextFile(outPath, text)) {
        std::cerr << "error: cannot write '" << outPath << "'\n";
        return 1;
    }
    std::cout << "wrote " << outPath << '\n';
    return 0;
}

bool replLooksIncomplete(const std::string& text) {
    int depth = 0;
    bool inString = false;
    bool inComment = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (inComment) {
            if (c == '\n') inComment = false;
            continue;
        }
        if (inString) {
            if (c == '\\' && i + 1 < text.size()) ++i;
            else if (c == '"') inString = false;
            continue;
        }
        if (c == '"') inString = true;
        else if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') inComment = true;
        else if (c == '{') ++depth;
        else if (c == '}') --depth;
    }
    if (inString || depth > 0) return true;
    for (std::size_t i = text.size(); i-- > 0;) {
        const char c = text[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        return std::string("+-*/%([{,!&|=<>;:").find(c) != std::string::npos &&
               c != ';' && c != ':';
    }
    return false;
}

std::string formatReplValue(const ir::Constant& c) {
    std::ostringstream oss;
    std::visit([&](auto&& arg) {
        using T = std::decay_t<decltype(arg)>;
        if constexpr (std::is_same_v<T, std::monostate>) {
            oss << "nil";
        } else if constexpr (std::is_same_v<T, bool>) {
            oss << (arg ? "true" : "false");
        } else if constexpr (std::is_same_v<T, std::int64_t>) {
            oss << arg;
        } else if constexpr (std::is_same_v<T, double>) {
            oss << arg;
        } else if constexpr (std::is_same_v<T, std::string>) {
            oss << arg;
        } else {
            oss << "<value>";
        }
    }, c);
    return oss.str();
}

int commandRepl() {
    std::cout << "vyx " << kVersion << "\nType ':help' for commands, ':quit' to exit.\n";
    vm::Vm vm;
    std::vector<std::pair<std::string, std::string>> decls;
    std::unordered_map<std::string, ir::Constant> savedValues;
    std::string buffer;

    auto rebuildDeclSource = [&]() {
        std::string source;
        for (const auto& [key, text] : decls) {
            (void)key;
            source += text;
            if (!source.empty() && source.back() != '\n') source += '\n';
        }
        return source;
    };
    auto upsertDecl = [&](const std::string& key, std::string text) {
        for (auto& entry : decls) {
            if (entry.first == key) {
                entry.second = std::move(text);
                return;
            }
        }
        decls.push_back({key, std::move(text)});
    };

    for (;;) {
        std::cout << (buffer.empty() ? "vyx> " : "...  ") << std::flush;
        std::string line;
        if (!std::getline(std::cin, line)) break;
        buffer += line;
        buffer += '\n';
        if (buffer.find_first_not_of(" \t\r\n") == std::string::npos) {
            buffer.clear();
            continue;
        }

        /* REPL commands */
        {
            std::string trimmed = buffer;
            std::size_t start = trimmed.find_first_not_of(" \t\r\n");
            std::size_t end = trimmed.find_last_not_of(" \t\r\n");
            if (start != std::string::npos && end != std::string::npos) {
                trimmed = trimmed.substr(start, end - start + 1);
            }
            if (!trimmed.empty() && trimmed[0] == ':') {
                if (trimmed == ":quit" || trimmed == ":exit") {
                    buffer.clear();
                    return 0;
                } else if (trimmed == ":help") {
                    std::cout << "Vyx REPL commands:\n"
                              << "  :quit, :exit  - Leave the REPL\n"
                              << "  :clear        - Clear the input buffer\n"
                              << "  :help         - Show this help\n";
                    buffer.clear();
                    continue;
                } else if (trimmed == ":clear") {
                    buffer.clear();
                    continue;
                } else {
                    std::cerr << "error: unknown command '" << trimmed << "'\n";
                    buffer.clear();
                    continue;
                }
            }
        }

        const std::string declSource = rebuildDeclSource();
        const std::string mergedSource = declSource + buffer;

        std::size_t declStmtCount = 0;
        {
            SourceBuffer declBuf("<repl>", declSource);
            DiagnosticEngine declDiag(&declBuf);
            Lexer declLexer(declBuf, declDiag);
            Parser declParser(declLexer.scanAll(), declDiag);
            declStmtCount = declParser.parseModule().statements.size();
        }

        SourceBuffer source("<repl>", mergedSource);
        DiagnosticEngine diagnostics(&source);
        Lexer lexer(source, diagnostics);
        Parser parser(lexer.scanAll(), diagnostics);
        ast::Module merged = parser.parseModule();
        if (diagnostics.hasErrors()) {
            if (replLooksIncomplete(buffer)) continue;
            std::cerr << diagnostics.render();
            buffer.clear();
            continue;
        }

        SemanticAnalyzer analyzer(diagnostics);
        if (!analyzer.analyze(merged)) {
            std::cerr << diagnostics.render();
            buffer.clear();
            continue;
        }

        std::vector<std::pair<std::string, int>> topLets;
        for (const auto& stmt : merged.statements) {
            if (const auto* letStmt = dynamic_cast<const ast::LetStmt*>(stmt.get())) {
                topLets.push_back({letStmt->name, letStmt->slot});
            }
        }

        std::vector<ir::Constant> seed(
            static_cast<std::size_t>(std::max(4096, merged.maxSlots)),
            ir::Constant{std::monostate{}});
        for (const auto& [name, slot] : topLets) {
            auto found = savedValues.find(name);
            if (found != savedValues.end() && slot >= 0 &&
                slot < static_cast<int>(seed.size())) {
                seed[static_cast<std::size_t>(slot)] = found->second;
            }
        }

        ast::Module lowerModule;
        lowerModule.maxSlots = merged.maxSlots;
        lowerModule.functions = std::move(merged.functions);
        for (std::size_t i = 0; i < merged.statements.size(); ++i) {
            if (i < declStmtCount &&
                dynamic_cast<const ast::LetStmt*>(merged.statements[i].get())) {
                continue;
            }
            lowerModule.statements.push_back(std::move(merged.statements[i]));
        }

        int lastExprReg = -1;
        ir::Module irModule = lowerToIr(lowerModule, {}, &lastExprReg, "<repl>");
        std::string verifyError;
        if (!ir::verifyModule(irModule, &verifyError)) {
            reportError("internal error: " + verifyError);
            buffer.clear();
            continue;
        }

        vm::BytecodeModule bytecode = emitBytecode(irModule);
        std::vector<ir::Constant> finalLocals;
        std::vector<ir::Constant> finalRegs;
        std::string error;
        if (!vm.runSession(bytecode, seed, &finalLocals, &finalRegs, error)) {
            reportError(error);
            buffer.clear();
            continue;
        }
        if (vm.exitCode()) return *vm.exitCode();

        if (lastExprReg >= 0 &&
            static_cast<std::size_t>(lastExprReg) < finalRegs.size()) {
            std::cout << formatReplValue(finalRegs[static_cast<std::size_t>(lastExprReg)]) << '\n';
        }

        for (const auto& [name, slot] : topLets) {
            if (slot >= 0 && slot < static_cast<int>(finalLocals.size())) {
                savedValues[name] = finalLocals[static_cast<std::size_t>(slot)];
            }
        }

        {
            SourceBuffer chunkBuf("<repl>", buffer);
            DiagnosticEngine chunkDiag(&chunkBuf);
            Lexer chunkLexer(chunkBuf, chunkDiag);
            Parser chunkParser(chunkLexer.scanAll(), chunkDiag);
            ast::Module chunk = chunkParser.parseModule();
            for (auto& fn : chunk.functions) {
                ast::Module single;
                single.functions.push_back(std::move(fn));
                upsertDecl("fn:" + single.functions[0].name, formatModule(single));
            }
            for (auto& stmt : chunk.statements) {
                std::string key;
                if (const auto* s = dynamic_cast<const ast::StructDecl*>(stmt.get()))
                    key = "struct:" + s->name;
                else if (const auto* e = dynamic_cast<const ast::EnumDecl*>(stmt.get()))
                    key = "enum:" + e->name;
                else if (const auto* imp = dynamic_cast<const ast::ImportStmt*>(stmt.get()))
                    key = "import:" + imp->path;
                else if (const auto* letStmt = dynamic_cast<const ast::LetStmt*>(stmt.get()))
                    key = "let:" + letStmt->name;
                else
                    continue;
                ast::Module single;
                single.statements.push_back(std::move(stmt));
                upsertDecl(key, formatModule(single));
            }
        }

        buffer.clear();
    }
    return 0;
}

int commandLsp() {
    lsp::LspServer server;
    return server.run();
}

int commandDebug(const std::string& path) {
    dap::DapServer server;
    return server.run();
}

int commandStats(const std::string& path) {
    std::string error;

    if (hasSuffix(path, ".vxx")) {
        vm::BytecodeModule module;
        if (!vm::loadBundle(path, module, error)) {
            reportError(error);
            return 1;
        }
        std::cout << vm::statistics(module);
        return 0;
    }

    ModuleResolver resolver = makeResolver();
    ir::Module irModule;
    if (!resolver.loadIrProgram(path, irModule, error)) {
        reportError(error);
        return 1;
    }
    std::cout << vm::statistics(irModule);
    std::cout << vm::statistics(emitBytecode(irModule));
    return 0;
}

/* --- Package manager --- */

}  // namespace

void reportError(const std::string& message) {
    if (message.rfind("error: ", 0) == 0) {
        std::cerr << message;
        if (message.empty() || message.back() != '\n') std::cerr << '\n';
    } else {
        std::cerr << "error: " << message << '\n';
    }
}


int runDriver(const std::vector<std::string>& args) {
    if (args.size() < 2) {
        printUsage();
        return 0;
    }
    const std::string& command = args[1];

    if (command == "--version" || command == "-V" || command == "version") {
        std::cout << "vyx " << kVersion << '\n';
        return 0;
    }
    if (command == "--help" || command == "-h" || command == "help") {
        printUsage();
        return 0;
    }
    if (command == "run" && args.size() >= 3) {
        std::vector<std::string> programArgs(args.begin() + 3, args.end());
        return commandRun(args[2], programArgs);
    }
    if (command == "build" && args.size() >= 3) {
        const auto output = optionValue(args, "-o");
        bool standalone = false;
        for (std::size_t i = 3; i < args.size(); ++i) {
            if (args[i] == "--standalone") standalone = true;
        }
        if (standalone) return commandBuildStandalone(args[2], output);
        return commandBuild(args[2], output);
    }
    if (command == "run-bundle" && args.size() >= 3) {
        std::vector<std::string> programArgs(args.begin() + 3, args.end());
        return commandRunBundle(args[2], programArgs);
    }
    if (command == "check" && args.size() >= 3) return commandCheck(args[2]);
    if (command == "disasm" && args.size() >= 3) return commandDisasm(args[2]);
    if (command == "stats" && args.size() >= 3) return commandStats(args[2]);
    if (command == "--ast" && args.size() >= 3) {
        auto pipeline = runFrontEnd(args[2], false);
        if (!pipeline || !pipeline->ok) return 1;
        std::cout << printModule(pipeline->module);
        return 0;
    }
    if (command == "--ir" && args.size() >= 3) {
        ModuleResolver resolver = makeResolver();
        ir::Module irModule;
        std::string error;
        if (!resolver.loadIrProgram(args[2], irModule, error)) {
            reportError(error);
            return 1;
        }
        std::cout << printIr(irModule);
        return 0;
    }
    if (command == "--tokens" && args.size() >= 3) {
        auto text = readFileText(args[2]);
        if (!text) {
            std::cerr << "error: cannot read '" << args[2] << "'\n";
            return 1;
        }
        SourceBuffer source(args[2], std::move(*text));
        DiagnosticEngine diagnostics(&source);
        Lexer lexer(source, diagnostics);
        for (const Token& token : lexer.scanAll()) {
            std::cout << tokenKindName(token.kind) << ' ' << token.lexeme << '\n';
        }
        if (diagnostics.hasErrors()) {
            std::cerr << diagnostics.render();
            return 1;
        }
        return 0;
    }
    if (command == "fmt" && args.size() >= 3) return commandFmt(args[2], optionValue(args, "-o"));
    if (command == "repl") return commandRepl();
    if (command == "lsp") return commandLsp();
    if (command == "debug" && args.size() >= 3) return commandDebug(args[2]);
    if (command == "pkg") {
        if (args.size() >= 3 && args[2] == "init") return commandPkgInit(".");
        if (args.size() >= 4 && args[2] == "add") return commandPkgAdd(args[3], args.size() >= 5 ? args[4] : "");
        if (args.size() >= 4 && args[2] == "remove") return commandPkgRemove(args[3]);
        if (args.size() >= 3 && args[2] == "list") return commandPkgList();
        if (args.size() >= 3 && args[2] == "install") {
            if (args.size() >= 4) return commandPkgInstallFromUrl(args[3]);
            return commandPkgInstall();
        }
        return commandPkg();
    }
    if (command == "--emit-llvm" && args.size() >= 3) {
        ModuleResolver resolver = makeResolver();
        ir::Module irModule;
        std::string error;
        if (!resolver.loadIrProgram(args[2], irModule, error)) {
            reportError(error);
            return 1;
        }
        std::string text = emitLlvmIr(irModule);
        auto output = optionValue(args, "-o");
        if (!output) {
            std::cout << text;
            return 0;
        }
        if (!writeTextFile(*output, text)) {
            std::cerr << "error: cannot write '" << *output << "'\n";
            return 1;
        }
        std::cout << "wrote " << *output << '\n';
        return 0;
    }
    if (command == "--emit-native" && args.size() >= 3) {
        ModuleResolver resolver = makeResolver();
        ir::Module irModule;
        std::string error;
        if (!resolver.loadIrProgram(args[2], irModule, error)) {
            reportError(error);
            return 1;
        }
        std::string llText = emitLlvmIr(irModule);
        auto output = optionValue(args, "-o");
        std::string exePath = output ? *output : defaultExePath(args[2]);
#ifdef _WIN32
        if (exePath.size() >= 4 && exePath.compare(exePath.size() - 4, 4, ".exe") != 0) {
            exePath += ".exe";
        }
#endif
        std::string llPath = exePath + ".ll";
        if (!writeTextFile(llPath, llText)) {
            std::cerr << "error: cannot write '" << llPath << "'\n";
            return 1;
        }
        std::cout << "wrote " << llPath << '\n';

        /* Compile LLVM IR to object file. */
        std::string objPath = exePath + ".o";
        std::string clangCmd = "clang -O2 -c \"" + llPath + "\" -o \"" + objPath + "\"";
        int result = std::system(clangCmd.c_str());
        if (result != 0) {
            std::cerr << "error: clang compilation failed for '" << llPath << "'\n";
            return 1;
        }
        std::cout << "wrote " << objPath << '\n';

        /* Compile Vyx runtime sources with clang (cross-platform). */
        std::string rtDir = "src/runtime";
        std::string rtInclude = rtDir + "/include";
        std::vector<std::pair<std::string, std::string>> rtSources = {
            {"os.c", exePath + "_rt_os.o"},
            {"runtime.c", exePath + "_rt_runtime.o"},
            {"llvm_helpers.c", exePath + "_rt_helpers.o"},
        };
        for (const auto& [name, obj] : rtSources) {
            std::string cmd = "clang -O2 -c -std=c17 \"" + rtDir + "/src/" + name +
                             "\" -o \"" + obj + "\" -I\"" + rtInclude + "\"";
            result = std::system(cmd.c_str());
            if (result != 0) {
                std::cerr << "error: clang compilation failed for '" << name << "'\n";
                return 1;
            }
            std::cout << "wrote " << obj << '\n';
        }

        /* Link everything into a native executable with clang. */
        std::string linkCmd = "clang -O2 -o \"" + exePath + "\" \"" + objPath + "\"";
        for (const auto& entry : rtSources) linkCmd += " \"" + entry.second + "\"";
#ifdef _WIN32
        linkCmd += " -lkernel32 -luser32 -ladvapi32";
#else
        linkCmd += " -lm -lpthread -ldl";
#endif
        result = std::system(linkCmd.c_str());
        if (result != 0) {
            std::cerr << "error: linking failed for '" << exePath << "'\n";
            return 1;
        }
        std::filesystem::remove(llPath);
        std::filesystem::remove(objPath);
        for (const auto& entry : rtSources) std::filesystem::remove(entry.second);
        std::cout << "wrote " << exePath << '\n';
        return 0;
    }

    std::cerr << "error: unknown command '" << command << "'\n";
    printUsage();
    return 1;
}

}

