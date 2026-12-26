#include "vyx/sema/module_resolver.hpp"

#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/ir/passes.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/vm/bundle.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <sys/stat.h>
#include <utility>
#include "vyx/support/arena.hpp"

namespace vyx {
namespace {

/* Optional compile-stage profiling, enabled with VYX_PROFILE_COMPILE=1. */
struct CompileProfiler {
    bool enabled_ = false;
    std::chrono::steady_clock::time_point t0_;
    void enable() {
        enabled_ = true;
        const char* v = std::getenv("VYX_PROFILE_COMPILE");
        enabled_ = v && std::string(v) == "1";
        t0_ = std::chrono::steady_clock::now();
    }
    void mark(const std::string& stage) {
        if (!enabled_) return;
        auto now = std::chrono::steady_clock::now();
        t0_ = now;
    }
};

CompileProfiler g_profile;

/* --- Incremental compilation: per-module lowered-IR cache. --- */

constexpr char kCacheMagic[4] = { 'V', 'Y', 'X', 'C' };
constexpr std::uint32_t kCacheVersion = 1;

std::uint64_t fnv1a(std::string_view s) {
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

std::string hexEncode(std::uint64_t v) {
    static const char* digits = "0123456789abcdef";
    char buf[17];
    for (int i = 0; i < 16; ++i) {
        buf[15 - i] = digits[v & 0xF];
        v >>= 4;
    }
    buf[16] = '\0';
    return std::string(buf);
}

std::string ensureCacheDir(const std::string& mainPath) {
    std::filesystem::path p(mainPath);
    std::string dir = (p.parent_path() / ".vyx-cache").string();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

bool writeStr(std::ostream& os, const std::string& s) {
    std::uint32_t n = static_cast<std::uint32_t>(s.size());
    os.write(reinterpret_cast<const char*>(&n), sizeof(n));
    os.write(s.data(), n);
    return os.good();
}

/* Only non-GC constants are cacheable (lowered IR never emits ClosureValue /
   ArrayValue / DictValue as constants, and aborting keeps caches loadable). */
bool writeConstant(std::ostream& os, const ir::Constant& c) {
    const std::uint8_t tag = static_cast<std::uint8_t>(c.index());
    if (tag > 4) return false;
    os.write(reinterpret_cast<const char*>(&tag), 1);
    switch (tag) {
    case 0: break; // monostate
    case 1: { bool v = std::get<bool>(c); os.write(reinterpret_cast<const char*>(&v), 1); break; }
    case 2: { std::int64_t v = std::get<std::int64_t>(c); os.write(reinterpret_cast<const char*>(&v), 8); break; }
    case 3: { double v = std::get<double>(c); os.write(reinterpret_cast<const char*>(&v), 8); break; }
    case 4: if (!writeStr(os, std::get<std::string>(c))) return false; break;
    }
    return os.good();
}

bool writeInst(std::ostream& os, const ir::Inst& inst) {
    std::uint8_t op = static_cast<std::uint8_t>(inst.opcode);
    os.write(reinterpret_cast<const char*>(&op), 1);
    std::int32_t dst = inst.dst, s1 = inst.src1, s2 = inst.src2, imm = inst.imm;
    os.write(reinterpret_cast<const char*>(&dst), 4);
    os.write(reinterpret_cast<const char*>(&s1), 4);
    os.write(reinterpret_cast<const char*>(&s2), 4);
    os.write(reinterpret_cast<const char*>(&imm), 4);
    if (!writeConstant(os, inst.constant)) return false;
    if (!writeStr(os, inst.name) || !writeStr(os, inst.elemType)) return false;
    std::uint32_t na = static_cast<std::uint32_t>(inst.args.size());
    os.write(reinterpret_cast<const char*>(&na), 4);
    for (int a : inst.args) os.write(reinterpret_cast<const char*>(&a), 4);
    return os.good();
}

bool saveModuleCache(const std::string& path, const ir::Module& module, std::uint64_t hash) {
    const std::string tmp = path + ".tmp";
    {
        std::ofstream os(tmp, std::ios::binary);
        if (!os) return false;
        os.write(kCacheMagic, 4);
        std::uint32_t ver = kCacheVersion;
        os.write(reinterpret_cast<const char*>(&ver), 4);
        os.write(reinterpret_cast<const char*>(&hash), 8);
        std::uint32_t n = static_cast<std::uint32_t>(module.functions.size());
        os.write(reinterpret_cast<const char*>(&n), 4);
        std::int32_t mainIndex = module.mainIndex;
        os.write(reinterpret_cast<const char*>(&mainIndex), 4);
        for (const auto& fn : module.functions) {
            if (!writeStr(os, fn.name)) return false;
            std::int32_t pc = fn.paramCount, lc = fn.localCount;
            os.write(reinterpret_cast<const char*>(&pc), 4);
            os.write(reinterpret_cast<const char*>(&lc), 4);
            unsigned char ih = fn.inlineHint ? 1 : 0, p = fn.pure ? 1 : 0, e = fn.exported ? 1 : 0;
            os.write(reinterpret_cast<const char*>(&ih), 1);
            os.write(reinterpret_cast<const char*>(&p), 1);
            os.write(reinterpret_cast<const char*>(&e), 1);
            std::uint32_t nc = static_cast<std::uint32_t>(fn.constants.size());
            os.write(reinterpret_cast<const char*>(&nc), 4);
            for (const auto& c : fn.constants) if (!writeConstant(os, c)) return false;
            std::uint32_t nu = static_cast<std::uint32_t>(fn.upvalues.size());
            os.write(reinterpret_cast<const char*>(&nu), 4);
            for (const auto& u : fn.upvalues) {
                std::int32_t index = u.index;
                unsigned char isLocal = u.isLocal ? 1 : 0;
                std::int32_t regOrSlot = u.regOrSlot, typeKind = u.typeKind;
                os.write(reinterpret_cast<const char*>(&index), 4);
                os.write(reinterpret_cast<const char*>(&isLocal), 1);
                os.write(reinterpret_cast<const char*>(&regOrSlot), 4);
                os.write(reinterpret_cast<const char*>(&typeKind), 4);
            }
            std::uint32_t ncode = static_cast<std::uint32_t>(fn.code.size());
            os.write(reinterpret_cast<const char*>(&ncode), 4);
            for (const auto& inst : fn.code) if (!writeInst(os, inst)) return false;
        }
        os.flush();
        if (!os.good()) return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

bool readExact(std::istream& is, void* dst, std::size_t n) {
    return is.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(n)) && is.good();
}

bool readStr(std::istream& is, std::string& s);
bool readConstant(std::istream& is, ir::Constant& c);

bool readVec(std::istream& is, std::vector<ir::Inst>& v) {
    std::uint32_t n = 0;
    if (!readExact(is, &n, 4)) return false;
    v.resize(n);
    for (auto& e : v) {
        std::uint8_t op = 0;
        std::int32_t dst, s1, s2, imm = 0;
        if (!readExact(is, &op, 1) || !readExact(is, &dst, 4) || !readExact(is, &s1, 4) ||
            !readExact(is, &s2, 4) || !readExact(is, &imm, 4)) return false;
        if (!readConstant(is, e.constant)) return false;
        if (!readStr(is, e.name) || !readStr(is, e.elemType)) return false;
        std::uint32_t na = 0;
        if (!readExact(is, &na, 4)) return false;
        e.args.resize(na);
        for (auto& a : e.args) if (!readExact(is, &a, 4)) return false;
        e.opcode = static_cast<ir::Opcode>(op);
        e.dst = dst; e.src1 = s1; e.src2 = s2; e.imm = imm;
    }
    return true;
}

bool readConstant(std::istream& is, ir::Constant& c) {
    std::uint8_t tag = 0;
    if (!readExact(is, &tag, 1)) return false;
    switch (tag) {
    case 0: c = ir::Constant{std::monostate{}}; break;
    case 1: { bool v; if (!readExact(is, &v, 1)) return false; c = v; break; }
    case 2: { std::int64_t v; if (!readExact(is, &v, 8)) return false; c = v; break; }
    case 3: { double v; if (!readExact(is, &v, 8)) return false; c = v; break; }
    case 4: { std::string v; if (!readStr(is, v)) return false; c = std::move(v); break; }
    default: return false;
    }
    return true;
}

bool readStr(std::istream& is, std::string& s) {
    std::uint32_t n = 0;
    if (!readExact(is, &n, 4)) return false;
    s.resize(n);
    return is.read(s.data(), static_cast<std::streamsize>(n)) && is.good();
}

bool loadModuleCache(const std::string& path, std::uint64_t hash, ir::Module& out) {
    std::ifstream is(path, std::ios::binary);
    if (!is) return false;
    char magic[4];
    std::uint32_t ver = 0;
    std::uint64_t stored = 0;
    if (!readExact(is, magic, 4) || !std::equal(magic, magic + 4, kCacheMagic)) return false;
    if (!readExact(is, &ver, 4) || ver != kCacheVersion) return false;
    if (!readExact(is, &stored, 8) || stored != hash) return false;
    try {
        std::uint32_t n = 0;
        if (!readExact(is, &n, 4) || n > 1000000) return false; // sanity cap
        if (!readExact(is, &out.mainIndex, 4)) return false;
        out.functions.clear();
        out.functions.reserve(n);
        for (std::uint32_t i = 0; i < n; ++i) {
            ir::Function fn;
            if (!readStr(is, fn.name)) return false;
            std::int32_t pc = 0, lc = 0;
            if (!readExact(is, &pc, 4) || !readExact(is, &lc, 4)) return false;
            if (pc < 0 || lc < 0 || lc > 10000000) return false;
            unsigned char ih = 0, p = 0, e = 0;
            if (!readExact(is, &ih, 1) || !readExact(is, &p, 1) || !readExact(is, &e, 1)) return false;
            fn.paramCount = pc; fn.localCount = lc; fn.inlineHint = ih != 0; fn.pure = p != 0; fn.exported = e != 0;
            std::uint32_t nc = 0;
            if (!readExact(is, &nc, 4) || nc > 1000000) return false;
            fn.constants.resize(nc);
            for (auto& c : fn.constants) if (!readConstant(is, c)) return false;
            std::uint32_t nu = 0;
            if (!readExact(is, &nu, 4) || nu > 1000000) return false;
            fn.upvalues.resize(nu);
            for (auto& u : fn.upvalues) {
                if (!readExact(is, &u.index, 4) || !readExact(is, &u.isLocal, 1) ||
                    !readExact(is, &u.regOrSlot, 4) || !readExact(is, &u.typeKind, 4)) return false;
            }
            if (!readVec(is, fn.code)) return false;
            out.functions.push_back(std::move(fn));
        }
        return is.good();
    } catch (...) {
        return false;  // corrupt cache must never crash the compiler
    }
}

/* Rewrite every call target from the module-local index the front end
   produced into the index of the same function in the merged module. The
   callee name is the stable key; numeric indices are not comparable across
   modules. */
bool retargetCalls(ir::Module& module, const std::unordered_map<std::string, int>& indexByName,
                   std::string& error) {
    for (ir::Function& fn : module.functions) {
        for (ir::Inst& inst : fn.code) {
            if (inst.opcode == ir::Opcode::Closure && !inst.name.empty()) {
                const auto found = indexByName.find(inst.name);
                if (found == indexByName.end()) {
                    error = "undefined function '" + inst.name + "' referenced from '" + fn.name + "'";
                    return false;
                }
                inst.imm = found->second;
                continue;
            }
            if (inst.opcode != ir::Opcode::Call) continue;
            const auto found = indexByName.find(inst.name);
            if (found == indexByName.end()) {
                error = "undefined function '" + inst.name + "' called from '" + fn.name + "'";
                return false;
            }
            inst.imm = found->second;
        }
    }
    return true;
}

}  // namespace

ModuleResolver::ModuleResolver(std::vector<std::string> searchPaths)
    : searchPaths_(std::move(searchPaths)) {}

void ModuleResolver::addSearchPath(std::string path) {
    searchPaths_.push_back(std::move(path));
}

void ModuleResolver::addPackageRoot(std::string path) {
    packageRoots_.push_back(std::move(path));
}

void ModuleResolver::registerNative(const std::string& name) {
    nativeFunctions_.insert(name);
}

std::string ModuleResolver::resolveSource(const std::string& importPath,
                                          const std::string& importerPath) const {
    auto resolveOne = [](const std::string& candidate) -> std::string {
        std::ifstream direct(candidate);
        if (static_cast<bool>(direct)) return candidate;
        std::ifstream withExt(candidate + ".vyx");
        if (static_cast<bool>(withExt)) return candidate + ".vyx";
        return "";
    };

    if (!importerPath.empty()) {
        const std::size_t slash = importerPath.find_last_of("\\/");
        const std::string dir = (slash == std::string::npos) ? "" : importerPath.substr(0, slash + 1);
        const std::string resolved = resolveOne(dir + importPath);
        if (!resolved.empty()) return resolved;
    }
    for (const std::string& sp : searchPaths_) {
        std::string candidate;
        if (sp.empty() || sp == ".") {
            candidate = importPath;
        } else {
            candidate = sp;
            if (!candidate.empty() && candidate.back() != '/' && candidate.back() != '\\') {
                candidate += '/';
            }
            candidate += importPath;
        }
        const std::string resolved = resolveOne(candidate);
        if (!resolved.empty()) return resolved;
    }
    for (const std::string& root : packageRoots_) {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
            if (!entry.is_directory()) continue;
            if (entry.path().filename().string() != importPath) continue;
            for (const auto& version : std::filesystem::directory_iterator(entry.path(), ec)) {
                if (!version.is_directory()) continue;
                for (const std::string& sub : {"", "src/"}) {
                    const std::string resolved = resolveOne(version.path().string() + "/" + sub + importPath);
                    if (!resolved.empty()) return resolved;
                }
            }
        }
    }
    return "";
}

std::string ModuleResolver::cachePathFor(const std::string& sourcePath) const {
    const std::size_t dot = sourcePath.find_last_of('.');
    if (dot == std::string::npos) return sourcePath + ".vxx";
    return sourcePath.substr(0, dot) + ".vxx";
}

bool ModuleResolver::sourceNewerThanCache(const std::string& sourcePath,
                                          const std::string& cachePath) const {
    struct stat sourceStat = {};
    struct stat cacheStat = {};
    if (stat(sourcePath.c_str(), &sourceStat) != 0) return true;
    if (stat(cachePath.c_str(), &cacheStat) != 0) return true;
    return sourceStat.st_mtime > cacheStat.st_mtime;
}

std::string ModuleResolver::readFileText(const std::string& path) const {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool ModuleResolver::parseSource(const std::string& sourcePath, SourceModule& out) const {
    out.path = sourcePath;
    out.source = SourceBuffer(sourcePath, readFileText(sourcePath));

    /* The engine points into `out.source`, so the buffer must outlive it. */
    DiagnosticEngine diagnostics(&out.source);
    Lexer lexer(out.source, diagnostics);
    g_profile.mark("lex " + sourcePath);
    std::vector<Token> tokens = lexer.scanAll();
    g_profile.mark("scanAll done " + sourcePath);
    Parser parser(std::move(tokens), diagnostics);
    out.ast = parser.parseModule();

    if (diagnostics.hasErrors()) {
        out.parseError = diagnostics.render();
        return false;
    }
    return true;
}

bool ModuleResolver::parseSourceFromText(const std::string& source, const std::string& filename,
                                         SourceModule& out) const {
    out.path = filename;
    out.source = SourceBuffer(filename, source);

    DiagnosticEngine diagnostics(&out.source);
    Lexer lexer(out.source, diagnostics);
    Parser parser(lexer.scanAll(), diagnostics);
    out.ast = parser.parseModule();

    if (diagnostics.hasErrors()) {
        out.parseError = diagnostics.render();
        return false;
    }
    return true;
}

bool ModuleResolver::compileSource(const std::string& source, const std::string& filename,
                                   vm::BytecodeModule& out, std::string& error) {
    SourceModule unit;
    if (!parseSourceFromText(source, filename, unit)) {
        error = unit.parseError;
        return false;
    }

    DiagnosticEngine diagnostics(&unit.source);
    SemanticAnalyzer analyzer(diagnostics);
    for (const std::string& name : nativeFunctions_) {
        analyzer.registerExternalFunction(name, 0);
    }
    if (!analyzer.analyze(unit.ast)) {
        error = diagnostics.render();
        return false;
    }

    ir::Module irModule = lowerToIr(unit.ast, nativeFunctions_, nullptr, unit.path);

    /* Build a name→index map for this module so calls between its own
       functions can be retargeted. */
    std::unordered_map<std::string, int> indexByName;
    indexByName.reserve(irModule.functions.size());
    for (std::size_t i = 0; i < irModule.functions.size(); ++i) {
        indexByName[irModule.functions[i].name] = static_cast<int>(i);
    }
    if (!retargetCalls(irModule, indexByName, error)) return false;

    lastStats_ = ir::optimizeModule(irModule);

    std::string verifyError;
    if (!ir::verifyModule(irModule, &verifyError)) {
        error = "internal error: " + verifyError;
        return false;
    }

    out = emitBytecode(irModule);
    return true;
}

bool ModuleResolver::lowerSourceToIr(const std::string& source, const std::string& filename,
                                     ir::Module& out, std::string& error) {
    SourceModule unit;
    if (!parseSourceFromText(source, filename, unit)) {
        error = unit.parseError;
        return false;
    }

    DiagnosticEngine diagnostics(&unit.source);
    SemanticAnalyzer analyzer(diagnostics);
    for (const std::string& name : nativeFunctions_) {
        analyzer.registerExternalFunction(name, 0);
    }
    if (!analyzer.analyze(unit.ast)) {
        error = diagnostics.render();
        return false;
    }

    ir::Module irModule = lowerToIr(unit.ast, nativeFunctions_, nullptr, unit.path);

    std::unordered_map<std::string, int> indexByName;
    indexByName.reserve(irModule.functions.size());
    for (std::size_t i = 0; i < irModule.functions.size(); ++i) {
        indexByName[irModule.functions[i].name] = static_cast<int>(i);
    }
    if (!retargetCalls(irModule, indexByName, error)) return false;

    lastStats_ = ir::optimizeModule(irModule);

    std::string verifyError;
    if (!ir::verifyModule(irModule, &verifyError)) {
        error = "internal error: " + verifyError;
        return false;
    }

    out = std::move(irModule);
    return true;
}

bool ModuleResolver::compileModule(const std::string& sourcePath,
                                   const std::unordered_map<std::string, int>& externalFunctions,
                                   vm::BytecodeModule& out, std::string& error) {
    SourceModule unit;
    if (!parseSource(sourcePath, unit)) {
        error = unit.parseError;
        return false;
    }

    DiagnosticEngine diagnostics(&unit.source);
    SemanticAnalyzer analyzer(diagnostics);
    for (const auto& kv : externalFunctions) analyzer.registerExternalFunction(kv.first, kv.second);
    for (const std::string& name : nativeFunctions_) analyzer.registerExternalFunction(name, 0);
    if (!analyzer.analyze(unit.ast)) {
        error = diagnostics.render();
        return false;
    }

    ir::Module irModule = lowerToIr(unit.ast, nativeFunctions_, nullptr, unit.path);

    /* Build a name→index map for this module so calls between its own
       functions can be retargeted. */
    std::unordered_map<std::string, int> indexByName;
    indexByName.reserve(irModule.functions.size());
    for (std::size_t i = 0; i < irModule.functions.size(); ++i) {
        indexByName[irModule.functions[i].name] = static_cast<int>(i);
    }
    if (!retargetCalls(irModule, indexByName, error)) return false;

    lastStats_ = ir::optimizeModule(irModule);

    std::string verifyError;
    if (!ir::verifyModule(irModule, &verifyError)) {
        error = "internal error: " + verifyError;
        return false;
    }

    out = emitBytecode(irModule);
    return true;
}

bool ModuleResolver::loadModule(const std::string& sourcePath, vm::BytecodeModule& out,
                                std::string& error) {
    if (hasCircularImport(sourcePath)) {
        error = "circular import detected: '" + sourcePath + "'";
        return false;
    }
    markLoading(sourcePath);

    const std::string cachePath = cachePathFor(sourcePath);

    if (!sourceNewerThanCache(sourcePath, cachePath)) {
        if (vm::loadBundle(cachePath, out, error)) {
            unmarkLoading(sourcePath);
            return true;
        }
    }

    if (!compileModule(sourcePath, {}, out, error)) {
        unmarkLoading(sourcePath);
        return false;
    }

    std::string saveError;
    (void)vm::saveBundle(out, cachePath, saveError);

    unmarkLoading(sourcePath);
    return true;
}

void ModuleResolver::collectSources(const std::string& path, const std::string& importerPath,
                                    std::vector<SourceModule>& out,
                                    std::unordered_set<std::string>& visited,
                                    std::vector<std::string>& stack, std::string& error,
                                    bool isRoot) const {
    std::string resolved;
    if (isRoot) {
        std::ifstream test(path);
        resolved = static_cast<bool>(test) ? path : resolveSource(path, importerPath);
    } else {
        resolved = resolveSource(path, importerPath);
    }
    if (resolved.empty()) {
        error = "module '" + path + "' not found";
        return;
    }
    const auto cycleStart = std::find(stack.begin(), stack.end(), resolved);
    if (cycleStart != stack.end()) {
        std::string cycle = resolved;
        for (auto it = std::next(cycleStart); it != stack.end(); ++it) {
            cycle += " -> ";
            cycle += *it;
        }
        cycle += " -> " + resolved;
        error = "circular import detected: " + cycle;
        return;
    }
    if (!visited.insert(resolved).second) return;

    SourceModule unit;
    const bool ok = parseSource(resolved, unit);

    std::vector<std::string> imports;
    if (ok) {
        for (const auto& stmt : unit.ast.statements) {
            if (const auto* imp = dynamic_cast<const ast::ImportStmt*>(stmt.get())) {
                imports.push_back(imp->path);
            }
        }
    }

    out.push_back(std::move(unit));
    stack.push_back(resolved);
    for (const std::string& import : imports) {
        collectSources(import, resolved, out, visited, stack, error, false);
        if (!error.empty()) return;
    }
    stack.pop_back();
}

bool ModuleResolver::loadIrProgram(const std::string& mainPath, ir::Module& out,
                                   std::string& error, VyxGCMode* gcModeOut) {
    std::vector<SourceModule> modules;
    std::unordered_set<std::string> visited;
    std::vector<std::string> stack;
    std::string resolutionError;
    collectSources(mainPath, "", modules, visited, stack, resolutionError, true);

    if (!resolutionError.empty()) {
        error = resolutionError;
        return false;
    }
    if (modules.empty()) {
        error = "cannot load program from '" + mainPath + "'";
        return false;
    }
    for (const SourceModule& unit : modules) {
        if (!unit.parseError.empty()) {
            error = unit.parseError;
            return false;
        }
    }

    const std::string mainResolved = modules[0].path;
    g_profile.mark("collectSources (parse all)");
    const std::string cacheDir = ensureCacheDir(mainPath);

    /* Extract GC mode from the main module's ![gc(...)] attribute. */
    if (gcModeOut) {
        *gcModeOut = VYX_GC_MODE_TRACING;
        for (const auto& attr : modules[0].ast.attributes) {
            if (attr.name == "gc" && attr.args.size() == 1) {
                if (attr.args[0] == "manual") *gcModeOut = VYX_GC_MODE_MANUAL;
                else if (attr.args[0] == "tracing") *gcModeOut = VYX_GC_MODE_TRACING;
            }
        }
    }

    /* Every function declared anywhere, plus every native function, so a
       module can call into a sibling module or a C native: sema only needs
       to know that the name exists. */
    std::unordered_set<std::string> declared;
    for (const SourceModule& unit : modules) {
        for (const auto& fn : unit.ast.functions) declared.insert(fn.name);
    }
    for (const std::string& name : nativeFunctions_) declared.insert(name);

    /* Merged-program fast path: if the combined source hash matches a cached
       optimized IR, skip parsing/sema/lowering/merge/optimize entirely. */
    auto computeCombinedHash = [&]() {
        std::uint64_t combined = 0;
        for (const SourceModule& unit : modules) {
            std::uint64_t h = fnv1a(unit.path);
            h ^= fnv1a(unit.source.text()) * 1099511628211ull;
            combined ^= h + 0x9e3779b97f4a7c15ull + (combined << 6) + (combined >> 2);
        }
        return combined;
    };
    const std::uint64_t combinedHash = computeCombinedHash();
    {
        ir::Module merged;
        if (loadModuleCache(cacheDir + "/merged.cache", combinedHash, merged)) {
            out = std::move(merged);
            g_profile.mark("merged cache hit");
            return true;
        }
    }

    support::Arena arena;
    std::vector<ir::Module, support::ArenaAllocator<ir::Module>> lowered{
        support::ArenaAllocator<ir::Module>(&arena)};
    lowered.reserve(modules.size());
    std::vector<char> fromCache(modules.size(), 0);

    for (std::size_t mi = 0; mi < modules.size(); ++mi) {
        SourceModule& unit = modules[mi];
        const std::uint64_t hash = fnv1a(unit.source.text());
        const std::string moduleCache = cacheDir + "/" + hexEncode(fnv1a(unit.path)) + ".cache";
        ir::Module cached;
        if (loadModuleCache(moduleCache, hash, cached)) {
            lowered.push_back(std::move(cached));
            fromCache[mi] = 1;
            continue;
        }

        std::unordered_set<std::string> localNames;
        localNames.reserve(unit.ast.functions.size());
        for (const auto& fn : unit.ast.functions) localNames.insert(fn.name);

        DiagnosticEngine diagnostics(&unit.source);
        SemanticAnalyzer analyzer(diagnostics);

        for (const std::string& name : declared) {
            if (localNames.find(name) == localNames.end()) {
                analyzer.registerExternalFunction(name, 0);
            }
        }

        if (!analyzer.analyze(unit.ast)) {
            error = diagnostics.render();
            return false;
        }
        ir::Module loweredModule = lowerToIr(unit.ast, nativeFunctions_, nullptr, unit.path);
        (void)saveModuleCache(moduleCache, loweredModule, hash);
        lowered.push_back(std::move(loweredModule));
    }
    g_profile.mark("per-module sema+lower (incremental)");

    out = ir::Module{};
    std::unordered_map<std::string, int> indexByName;
    indexByName.reserve(64);

    for (std::size_t i = 0; i < lowered.size(); ++i) {
        const bool isMainModule = (modules[i].path == mainResolved);
        for (ir::Function& fn : lowered[i].functions) {
            if (!isMainModule && fn.name == "main") continue; /* synthetic entry */
            if (indexByName.find(fn.name) != indexByName.end()) {
                error = "duplicate function '" + fn.name + "'";
                return false;
            }
            indexByName[fn.name] = static_cast<int>(out.functions.size());
            out.functions.push_back(std::move(fn));
        }
    }

    const auto mainEntry = indexByName.find("main");
    if (mainEntry == indexByName.end()) {
        error = "program has no 'main' entry point";
        return false;
    }
    out.mainIndex = mainEntry->second;
    g_profile.mark("merge modules");

    if (!retargetCalls(out, indexByName, error)) return false;
    g_profile.mark("retargetCalls");
    lastStats_ = ir::optimizeModule(out);
    g_profile.mark("optimizeModule");
    g_profile.mark("optimizeModule done");

    std::string verifyError;
    if (!ir::verifyModule(out, &verifyError)) {
        error = "internal error: " + verifyError;
        return false;
    }
    g_profile.mark("verifyModule");
    (void)saveModuleCache(cacheDir + "/merged.cache", out, combinedHash);
    return true;
}

vm::BytecodeModule ModuleResolver::loadProgram(const std::string& mainPath, std::string& error) {
    g_profile.enable();
    g_profile.mark("start");

    ir::Module module;
    VyxGCMode gcMode = VYX_GC_MODE_TRACING;
    if (!loadIrProgram(mainPath, module, error, &gcMode)) return {};
    g_profile.mark("loadIrProgram (parse+sema+lower+merge)");
    vm::BytecodeModule bytecode = emitBytecode(module);
    bytecode.gcMode = gcMode;
    g_profile.mark("emitBytecode");
    return bytecode;
}

bool ModuleResolver::hasCircularImport(const std::string& path) const {
    return loading_.find(path) != loading_.end();
}

void ModuleResolver::markLoading(const std::string& path) {
    loading_.insert(path);
}

void ModuleResolver::unmarkLoading(const std::string& path) {
    loading_.erase(path);
}

}  // namespace vyx
