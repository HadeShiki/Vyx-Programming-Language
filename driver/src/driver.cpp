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
#include "vyx/sema/module_resolver.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"
#include "vyx/support/version.hpp"

#include <fstream>
#include <iostream>
#include <optional>
#include <string>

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
              << "  vyx --emit-llvm <file.vyx> [-o <out.ll>]\n";
}

/* Front-end diagnostics already render with their own "error: " prefix, so
   normalise before printing to keep exactly one prefix per line. */
void reportError(const std::string& message) {
    if (message.rfind("error: ", 0) == 0) {
        std::cerr << message;
        if (message.empty() || message.back() != '\n') std::cerr << '\n';
    } else {
        std::cerr << "error: " << message << '\n';
    }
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
ModuleResolver makeResolver() {
    ModuleResolver resolver({"."});
    resolver.addSearchPath(".");
    resolver.addSearchPath("stdlib/");
    return resolver;
}

int commandRun(const std::string& path) {
    ModuleResolver resolver = makeResolver();
    std::string error;
    vm::BytecodeModule bytecode = resolver.loadProgram(path, error);
    if (bytecode.functions.empty() && !error.empty()) {
        reportError(error);
        return 1;
    }
    vm::Vm vm;
    if (!vm.run(bytecode, error)) {
        reportError(error);
        return 1;
    }
    return 0;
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

int commandRunBundle(const std::string& path) {
    vm::BytecodeModule module;
    std::string error;
    if (!vm::loadBundle(path, module, error)) {
        reportError(error);
        return 1;
    }
    vm::Vm vm;
    if (!vm.run(module, error)) {
        reportError(error);
        return 1;
    }
    return 0;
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
    if (command == "run" && args.size() >= 3) return commandRun(args[2]);
    if (command == "build" && args.size() >= 3) return commandBuild(args[2], optionValue(args, "-o"));
    if (command == "run-bundle" && args.size() >= 3) return commandRunBundle(args[2]);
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

    std::cerr << "error: unknown command '" << command << "'\n";
    printUsage();
    return 1;
}

}
