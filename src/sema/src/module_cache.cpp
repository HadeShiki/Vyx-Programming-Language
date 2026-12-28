#include "vyx/sema/module_cache.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/vm/bundle.hpp"

namespace vyx {

CompileProfiler g_profile;

void CompileProfiler::enable() {
    enabled_ = false;
    const char* v = std::getenv("VYX_PROFILE_COMPILE");
    enabled_ = v && std::string(v) == "1";
    if (!enabled_) return;
    t0_ = std::chrono::steady_clock::now();
    total_ns_ = 0;
    std::cerr << "\n=== Vyx compile profile ===\n";
}

void CompileProfiler::mark(const std::string& stage) {
    if (!enabled_) return;
    const auto now = std::chrono::steady_clock::now();
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now - t0_).count();
    total_ns_ += ns;
    std::cerr << "  " << std::left << std::setw(44) << stage
              << std::fixed << std::setprecision(2)
              << static_cast<double>(ns) / 1e6 << " ms\n";
    t0_ = now;
}

void CompileProfiler::total() {
    if (!enabled_) return;
    const auto now = std::chrono::steady_clock::now();
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now - t0_).count();
    total_ns_ += ns;
    std::cerr << "  " << std::left << std::setw(44) << "TOTAL"
              << std::fixed << std::setprecision(2)
              << static_cast<double>(total_ns_) / 1e6 << " ms\n\n";
}

void CompileProfiler::note(const std::string& label, std::chrono::nanoseconds ns) {
    if (!enabled_) return;
    std::cerr << "  " << std::left << std::setw(44) << label
              << std::fixed << std::setprecision(2)
              << static_cast<double>(ns.count()) / 1e6 << " ms\n";
}

/* --- Incremental compilation: per-module lowered-IR cache. --- */

constexpr char kCacheMagic[4] = { 'V', 'Y', 'X', 'C' };
constexpr std::uint32_t kCacheVersion = 2;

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

bool writeConstant(std::ostream& os, const ir::Constant& c) {
    const std::uint8_t tag = static_cast<std::uint8_t>(c.index());
    if (tag > 4) return false;
    os.write(reinterpret_cast<const char*>(&tag), 1);
    switch (tag) {
    case 0: break;
    case 1: {
        bool v = std::get<bool>(c);
        os.write(reinterpret_cast<const char*>(&v), 1);
        break;
    }
    case 2: {
        std::int64_t v = std::get<std::int64_t>(c);
        os.write(reinterpret_cast<const char*>(&v), 8);
        break;
    }
    case 3: {
        double v = std::get<double>(c);
        os.write(reinterpret_cast<const char*>(&v), 8);
        break;
    }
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

/* Serialize a lowered module to its cache byte format (no file I/O), so the
   bytes can be written to disk on a background thread. */
std::string serializeModuleToBytes(const ir::Module& module, std::uint64_t hash) {
    std::ostringstream os;
    os.write(kCacheMagic, 4);
    std::uint32_t ver = kCacheVersion;
    os.write(reinterpret_cast<const char*>(&ver), 4);
    os.write(reinterpret_cast<const char*>(&hash), 8);
    std::uint32_t n = static_cast<std::uint32_t>(module.functions.size());
    os.write(reinterpret_cast<const char*>(&n), 4);
    std::int32_t mainIndex = module.mainIndex;
    os.write(reinterpret_cast<const char*>(&mainIndex), 4);
    for (const auto& fn : module.functions) {
        writeStr(os, fn.name);
        std::int32_t pc = fn.paramCount, lc = fn.localCount;
        os.write(reinterpret_cast<const char*>(&pc), 4);
        os.write(reinterpret_cast<const char*>(&lc), 4);
        unsigned char ih = fn.inlineHint ? 1 : 0, p = fn.pure ? 1 : 0,
                      e = fn.exported ? 1 : 0;
        os.write(reinterpret_cast<const char*>(&ih), 1);
        os.write(reinterpret_cast<const char*>(&p), 1);
        os.write(reinterpret_cast<const char*>(&e), 1);
        std::uint32_t nc = static_cast<std::uint32_t>(fn.constants.size());
        os.write(reinterpret_cast<const char*>(&nc), 4);
        for (const auto& c : fn.constants) writeConstant(os, c);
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
        for (const auto& inst : fn.code) writeInst(os, inst);
    }
    /* External C libraries (cache format v2). */
    std::uint32_t nlib = static_cast<std::uint32_t>(module.externLibs.size());
    os.write(reinterpret_cast<const char*>(&nlib), 4);
    for (const auto& lib : module.externLibs) {
        writeStr(os, lib.path);
        std::uint32_t nfn = static_cast<std::uint32_t>(lib.functions.size());
        os.write(reinterpret_cast<const char*>(&nfn), 4);
        for (const auto& fn : lib.functions) {
            writeStr(os, fn.name);
            std::uint32_t np = static_cast<std::uint32_t>(fn.paramTypes.size());
            os.write(reinterpret_cast<const char*>(&np), 4);
            for (const auto& pt : fn.paramTypes) writeStr(os, pt);
            writeStr(os, fn.returnType);
        }
    }
    return os.str();
}

/* Write bytes to `path` atomically (write tmp, rename). The cache is
   rebuildable, so a lost/partial write just forces a recompile. */
static bool writeFileAtomic(const std::string& path, const std::string& bytes) {
    const std::string tmp = path + ".tmp";
    {
        std::ofstream os(tmp, std::ios::binary);
        if (!os) return false;
        os.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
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

bool saveModuleCache(const std::string& path, const ir::Module& module,
                     std::uint64_t hash) {
    return writeFileAtomic(path, serializeModuleToBytes(module, hash));
}

AsyncModuleCacheWriter::AsyncModuleCacheWriter() = default;
AsyncModuleCacheWriter::~AsyncModuleCacheWriter() { finish(); }

void AsyncModuleCacheWriter::submit(std::string path, std::string bytes) {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (!started_) {
            started_ = true;
            thread_ = std::thread(&AsyncModuleCacheWriter::run, this);
        }
        queue_.push_back(Job{std::move(path), std::move(bytes)});
    }
    cv_.notify_one();
}

void AsyncModuleCacheWriter::finish() {
    if (!started_) return;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void AsyncModuleCacheWriter::run() {
    for (;;) {
        std::deque<Job> batch;
        {
            std::unique_lock<std::mutex> lk(mutex_);
            cv_.wait(lk, [this] { return stop_ || !queue_.empty(); });
            if (queue_.empty()) {
                if (stop_) return;
                continue;
            }
            batch = std::move(queue_);
            queue_.clear();
        }
        for (auto& job : batch) (void)writeFileAtomic(job.path, job.bytes);
    }
}

bool readExact(std::istream& is, void* dst, std::size_t n) {
    return is.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(n)) &&
           is.good();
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
        if (!readExact(is, &op, 1) || !readExact(is, &dst, 4) ||
            !readExact(is, &s1, 4) || !readExact(is, &s2, 4) ||
            !readExact(is, &imm, 4)) return false;
        if (!readConstant(is, e.constant)) return false;
        if (!readStr(is, e.name) || !readStr(is, e.elemType)) return false;
        std::uint32_t na = 0;
        if (!readExact(is, &na, 4)) return false;
        e.args.resize(na);
        for (auto& a : e.args) if (!readExact(is, &a, 4)) return false;
        e.opcode = static_cast<ir::Opcode>(op);
        e.dst = dst;
        e.src1 = s1;
        e.src2 = s2;
        e.imm = imm;
    }
    return true;
}

bool readConstant(std::istream& is, ir::Constant& c) {
    std::uint8_t tag = 0;
    if (!readExact(is, &tag, 1)) return false;
    switch (tag) {
    case 0: c = ir::Constant{std::monostate{}}; break;
    case 1: {
        bool v;
        if (!readExact(is, &v, 1)) return false;
        c = v;
        break;
    }
    case 2: {
        std::int64_t v;
        if (!readExact(is, &v, 8)) return false;
        c = v;
        break;
    }
    case 3: {
        double v;
        if (!readExact(is, &v, 8)) return false;
        c = v;
        break;
    }
    case 4: {
        std::string v;
        if (!readStr(is, v)) return false;
        c = std::move(v);
        break;
    }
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

bool loadModuleCache(const std::string& path, std::uint64_t hash,
                     ir::Module& out) {
    std::ifstream is(path, std::ios::binary);
    if (!is) return false;
    char magic[4];
    std::uint32_t ver = 0;
    std::uint64_t stored = 0;
    if (!readExact(is, magic, 4) ||
        !std::equal(magic, magic + 4, kCacheMagic)) return false;
    if (!readExact(is, &ver, 4) || ver != kCacheVersion) return false;
    if (!readExact(is, &stored, 8) || stored != hash) return false;
    try {
        std::uint32_t n = 0;
        if (!readExact(is, &n, 4) || n > 1000000) return false;  // sanity cap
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
            if (!readExact(is, &ih, 1) || !readExact(is, &p, 1) ||
                !readExact(is, &e, 1)) return false;
            fn.paramCount = pc;
            fn.localCount = lc;
            fn.inlineHint = ih != 0;
            fn.pure = p != 0;
            fn.exported = e != 0;
            std::uint32_t nc = 0;
            if (!readExact(is, &nc, 4) || nc > 1000000) return false;
            fn.constants.resize(nc);
            for (auto& c : fn.constants)
                if (!readConstant(is, c)) return false;
            std::uint32_t nu = 0;
            if (!readExact(is, &nu, 4) || nu > 1000000) return false;
            fn.upvalues.resize(nu);
            for (auto& u : fn.upvalues) {
                if (!readExact(is, &u.index, 4) ||
                    !readExact(is, &u.isLocal, 1) ||
                    !readExact(is, &u.regOrSlot, 4) ||
                    !readExact(is, &u.typeKind, 4)) return false;
            }
            if (!readVec(is, fn.code)) return false;
            out.functions.push_back(std::move(fn));
        }
        /* External C libraries (cache format v2). */
        std::uint32_t nlib = 0;
        if (!readExact(is, &nlib, 4) || nlib > 100000) return false;
        for (std::uint32_t li = 0; li < nlib; ++li) {
            ir::ExternLib lib;
            if (!readStr(is, lib.path)) return false;
            std::uint32_t nfn = 0;
            if (!readExact(is, &nfn, 4) || nfn > 1000000) return false;
            for (std::uint32_t fi = 0; fi < nfn; ++fi) {
                ir::ExternLib::Fn fn;
                if (!readStr(is, fn.name)) return false;
                std::uint32_t np = 0;
                if (!readExact(is, &np, 4) || np > 1000000) return false;
                fn.paramTypes.resize(np);
                for (auto& pt : fn.paramTypes) if (!readStr(is, pt)) return false;
                if (!readStr(is, fn.returnType)) return false;
                lib.functions.push_back(std::move(fn));
            }
            out.externLibs.push_back(std::move(lib));
        }
        return is.good();
    } catch (...) {
        return false;  // corrupt cache must never crash the compiler
    }
}

bool retargetCalls(ir::Module& module,
                   const std::unordered_map<std::string, int>& indexByName,
                   std::string& error) {
    for (ir::Function& fn : module.functions) {
        for (ir::Inst& inst : fn.code) {
            if (inst.opcode == ir::Opcode::Closure && !inst.name.empty()) {
                const auto found = indexByName.find(inst.name);
                if (found == indexByName.end()) {
                    error = "undefined function '" + inst.name +
                            "' referenced from '" + fn.name + "'";
                    return false;
                }
                inst.imm = found->second;
                continue;
            }
            if (inst.opcode != ir::Opcode::Call) continue;
            const auto found = indexByName.find(inst.name);
            if (found == indexByName.end()) {
                error = "undefined function '" + inst.name +
                        "' called from '" + fn.name + "'";
                return false;
            }
            inst.imm = found->second;
        }
    }
    return true;
}

}  // namespace vyx