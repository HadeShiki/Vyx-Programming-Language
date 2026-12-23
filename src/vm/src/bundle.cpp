#include "vyx/vm/bundle.hpp"

#include "vyx/vm/validate.hpp"

#include <cstring>
#include <fstream>
#include <vector>

namespace vyx::vm {
namespace {

constexpr char kMagic[4] = {'V', 'Y', 'X', 'B'};
constexpr std::uint32_t kFormatVersion = 2;

void writeU8(std::ofstream& out, std::uint8_t value) {
    out.put(static_cast<char>(value));
}

void writeU32(std::ofstream& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) writeU8(out, static_cast<std::uint8_t>((value >> (i * 8)) & 0xff));
}

void writeI32(std::ofstream& out, std::int32_t value) {
    writeU32(out, static_cast<std::uint32_t>(value));
}

void writeU64(std::ofstream& out, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) writeU8(out, static_cast<std::uint8_t>((value >> (i * 8)) & 0xff));
}

void writeI64(std::ofstream& out, std::int64_t value) {
    writeU64(out, static_cast<std::uint64_t>(value));
}

bool readU8(std::ifstream& in, std::uint8_t& value) {
    int ch = in.get();
    if (ch == EOF) return false;
    value = static_cast<std::uint8_t>(ch);
    return true;
}

bool readU32(std::ifstream& in, std::uint32_t& value) {
    value = 0;
    for (int i = 0; i < 4; ++i) {
        std::uint8_t byte = 0;
        if (!readU8(in, byte)) return false;
        value |= static_cast<std::uint32_t>(byte) << (i * 8);
    }
    return true;
}

bool readI32(std::ifstream& in, std::int32_t& value) {
    std::uint32_t raw = 0;
    if (!readU32(in, raw)) return false;
    value = static_cast<std::int32_t>(raw);
    return true;
}

bool readU64(std::ifstream& in, std::uint64_t& value) {
    value = 0;
    for (int i = 0; i < 8; ++i) {
        std::uint8_t byte = 0;
        if (!readU8(in, byte)) return false;
        value |= static_cast<std::uint64_t>(byte) << (i * 8);
    }
    return true;
}

bool readI64(std::ifstream& in, std::int64_t& value) {
    std::uint64_t raw = 0;
    if (!readU64(in, raw)) return false;
    value = static_cast<std::int64_t>(raw);
    return true;
}

bool readString(std::ifstream& in, std::string& out) {
    std::uint32_t length = 0;
    if (!readU32(in, length)) return false;
    if (length > 16u * 1024u * 1024u) return false;
    out.assign(length, '\0');
    if (length > 0 && !in.read(out.data(), static_cast<std::streamsize>(length))) return false;
    return true;
}

void writeConstant(std::ofstream& out, const ir::Constant& value) {
    if (std::holds_alternative<std::monostate>(value)) {
        writeU8(out, 0);
    } else if (std::holds_alternative<bool>(value)) {
        writeU8(out, 1);
        writeU8(out, std::get<bool>(value) ? 1 : 0);
    } else if (std::holds_alternative<std::int64_t>(value)) {
        writeU8(out, 2);
        writeI64(out, std::get<std::int64_t>(value));
    } else if (std::holds_alternative<double>(value)) {
        writeU8(out, 3);
        std::uint64_t bits = 0;
        double number = std::get<double>(value);
        std::memcpy(&bits, &number, sizeof(bits));
        writeU64(out, bits);
    } else if (std::holds_alternative<std::string>(value)) {
        writeU8(out, 4);
        const std::string& text = std::get<std::string>(value);
        writeU32(out, static_cast<std::uint32_t>(text.size()));
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    } else if (std::holds_alternative<ir::ClosureValue>(value)) {
        writeU8(out, 7);
        const auto& cv = std::get<ir::ClosureValue>(value);
        writeI32(out, cv.fnIndex);
        /* Upvalue cells are runtime-only; a serializable closure constant
           has an empty upvalue vector. */
        writeU32(out, static_cast<std::uint32_t>(cv.upvalues.size()));
    } else if (std::holds_alternative<ir::DictValue>(value)) {
        writeU8(out, 6);
        const auto& dict = std::get<ir::DictValue>(value);
        writeU32(out, static_cast<std::uint32_t>(dict.entries.size()));
        for (std::size_t i = 0; i < dict.entries.size(); ++i) {
            writeU32(out, 0);
            writeU32(out, 0);
        }
    } else {
        writeU8(out, 5);
        const auto& arr = std::get<ir::ArrayValue>(value);
        writeU32(out, static_cast<std::uint32_t>(arr.elements.size()));
        /* Array elements are GC handles at runtime; at bundle-write time
           they are null handles.  Serialize size only; elements default
           to null on load. */
        for (std::size_t i = 0; i < arr.elements.size(); ++i) {
            writeU32(out, 0);  /* null handle placeholder */
        }
    }
}

bool readConstant(std::ifstream& in, ir::Constant& out) {
    std::uint8_t tag = 0;
    if (!readU8(in, tag)) return false;
    if (tag == 0) {
        out = std::monostate{};
    } else if (tag == 1) {
        std::uint8_t v = 0;
        if (!readU8(in, v)) return false;
        out = v != 0;
    } else if (tag == 2) {
        std::int64_t v = 0;
        if (!readI64(in, v)) return false;
        out = v;
    } else if (tag == 3) {
        std::uint64_t bits = 0;
        if (!readU64(in, bits)) return false;
        double number = 0;
        std::memcpy(&number, &bits, sizeof(number));
        out = number;
    } else if (tag == 4) {
        std::string text;
        if (!readString(in, text)) return false;
        out = std::move(text);
    } else if (tag == 5) {
        std::uint32_t count = 0;
        if (!readU32(in, count)) return false;
        if (count > 16u * 1024u * 1024u) return false;
        ir::ArrayValue arr;
        arr.elements.assign(count, ir::kNullHandle);
        /* Skip the null-handle placeholders written by writeConstant. */
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t placeholder = 0;
            if (!readU32(in, placeholder)) return false;
            (void)placeholder;
        }
        out = std::move(arr);
    } else if (tag == 6) {
        std::uint32_t count = 0;
        if (!readU32(in, count)) return false;
        if (count > 16u * 1024u * 1024u) return false;
        ir::DictValue dict;
        dict.entries.assign(count, {ir::kNullHandle, ir::kNullHandle});
        for (std::uint32_t i = 0; i < count * 2; ++i) {
            std::uint32_t placeholder = 0;
            if (!readU32(in, placeholder)) return false;
            (void)placeholder;
        }
        out = std::move(dict);
    } else if (tag == 7) {
        std::int32_t fnIndex = 0;
        if (!readI32(in, fnIndex)) return false;
        std::uint32_t count = 0;
        if (!readU32(in, count)) return false;
        /* Upvalue cells are runtime-only; a serializable closure constant
           has an empty upvalue vector. */
        ir::ClosureValue cv;
        cv.fnIndex = fnIndex;
        cv.upvalues.assign(count, nullptr);
        out = std::move(cv);
    } else {
        return false;
    }
    return true;
}

}

bool saveBundle(const BytecodeModule& module, const std::string& path, std::string& error) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        error = "cannot open '" + path + "' for writing";
        return false;
    }
    out.write(kMagic, 4);
    writeU32(out, kFormatVersion);
    writeU32(out, static_cast<std::uint32_t>(module.functions.size()));
    writeI32(out, module.mainIndex);
    for (const Proto& proto : module.functions) {
        writeU32(out, static_cast<std::uint32_t>(proto.name.size()));
        out.write(proto.name.data(), static_cast<std::streamsize>(proto.name.size()));
        writeI32(out, proto.paramCount);
        writeI32(out, proto.localCount);
        writeI32(out, proto.regCount);
        writeU32(out, static_cast<std::uint32_t>(proto.upvalues.size()));
        for (const ir::Upvalue& uv : proto.upvalues) {
            writeI32(out, uv.index);
            writeU8(out, uv.isLocal ? 1 : 0);
            writeI32(out, uv.regOrSlot);
            writeI32(out, uv.typeKind);
        }
        writeU32(out, static_cast<std::uint32_t>(proto.constants.size()));
        for (const ir::Constant& value : proto.constants) writeConstant(out, value);
        writeU32(out, static_cast<std::uint32_t>(proto.code.size()));
        for (const Inst& inst : proto.code) {
            writeU8(out, static_cast<std::uint8_t>(inst.op));
            writeI32(out, inst.a);
            writeI32(out, inst.b);
            writeI32(out, inst.c);
        }
    }
    return static_cast<bool>(out);
}

bool loadBundle(const std::string& path, BytecodeModule& module, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot open '" + path + "' for reading";
        return false;
    }
    char magic[4] = {0, 0, 0, 0};
    if (!in.read(magic, 4) || std::memcmp(magic, kMagic, 4) != 0) {
        error = "'" + path + "' is not a Vyx bundle";
        return false;
    }
    std::uint32_t version = 0;
    if (!readU32(in, version)) {
        error = "truncated bundle header in '" + path + "'";
        return false;
    }
    if (version != kFormatVersion) {
        error = "'" + path + "' has bundle version " + std::to_string(version) +
                ", expected " + std::to_string(kFormatVersion) + " (rebuild it)";
        return false;
    }
    std::uint32_t fnCount = 0;
    if (!readU32(in, fnCount) || !readI32(in, module.mainIndex)) {
        error = "truncated bundle header in '" + path + "'";
        return false;
    }
    module.functions.clear();
    for (std::uint32_t f = 0; f < fnCount; ++f) {
        Proto proto;
        if (!readString(in, proto.name) || !readI32(in, proto.paramCount) || !readI32(in, proto.localCount) || !readI32(in, proto.regCount)) {
            error = "truncated function in '" + path + "'";
            return false;
        }
        std::uint32_t uvCount = 0;
        if (!readU32(in, uvCount) || uvCount > 16u * 1024u * 1024u) {
            error = "truncated upvalues in '" + path + "'";
            return false;
        }
        for (std::uint32_t i = 0; i < uvCount; ++i) {
            ir::Upvalue uv;
            if (!readI32(in, uv.index)) { error = "truncated upvalue in '" + path + "'"; return false; }
            std::uint8_t isLocal = 0;
            if (!readU8(in, isLocal)) { error = "truncated upvalue in '" + path + "'"; return false; }
            uv.isLocal = isLocal != 0;
            if (!readI32(in, uv.regOrSlot)) { error = "truncated upvalue in '" + path + "'"; return false; }
            if (!readI32(in, uv.typeKind)) { error = "truncated upvalue in '" + path + "'"; return false; }
            proto.upvalues.push_back(std::move(uv));
        }
        std::uint32_t constCount = 0;
        if (!readU32(in, constCount)) { error = "truncated constants in '" + path + "'"; return false; }
        for (std::uint32_t i = 0; i < constCount; ++i) {
            ir::Constant value;
            if (!readConstant(in, value)) { error = "truncated constant in '" + path + "'"; return false; }
            proto.constants.push_back(std::move(value));
        }
        std::uint32_t codeCount = 0;
        if (!readU32(in, codeCount)) { error = "truncated code in '" + path + "'"; return false; }
        for (std::uint32_t i = 0; i < codeCount; ++i) {
            std::uint8_t opByte = 0;
            Inst inst;
            if (!readU8(in, opByte) || !readI32(in, inst.a) || !readI32(in, inst.b) || !readI32(in, inst.c)) {
                error = "truncated instruction in '" + path + "'";
                return false;
            }
            inst.op = static_cast<Op>(opByte);
            proto.code.push_back(inst);
        }
        module.functions.push_back(std::move(proto));
    }

    if (!validateBytecode(module, error)) {
        error = "'" + path + "': " + error;
        module.functions.clear();
        return false;
    }
    return true;
}

}
