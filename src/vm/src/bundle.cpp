#include "vyx/vm/bundle.hpp"

#include "vyx/vm/validate.hpp"

#include <cstring>
#include <fstream>
#include <sstream>
#include <sstream>
#if __has_include(<zstd.h>)
#include <zstd.h>
#define VYX_HAS_ZSTD 1
#endif
#include <vector>

namespace vyx::vm {
namespace {

constexpr char kMagic[4] = {'V', 'Y', 'X', 'B'};
constexpr std::uint32_t kFormatVersion = 3;  /* v3: compact LEB128 encoding */

/* --- LEB128 helpers --- */

void writeUleb128(std::ostream& out, std::uint64_t value) {
    do {
        std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7F);
        value >>= 7;
        if (value != 0) byte |= 0x80;
        out.put(static_cast<char>(byte));
    } while (value != 0);
}

void writeSleb128(std::ostream& out, std::int64_t value) {
    bool more = true;
    while (more) {
        std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7F);
        value >>= 7;
        if ((value == 0 && !(byte & 0x40)) || (value == -1 && (byte & 0x40))) {
            more = false;
        } else {
            byte |= 0x80;
        }
        out.put(static_cast<char>(byte));
    }
}

bool readUleb128(std::istream& in, std::uint64_t& out) {
    out = 0;
    int shift = 0;
    for (int i = 0; i < 10; ++i) {
        int ch = in.get();
        if (ch == EOF) return false;
        std::uint8_t byte = static_cast<std::uint8_t>(ch);
        out |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
        if (!(byte & 0x80)) return true;
        shift += 7;
    }
    return false;
}

bool readSleb128(std::istream& in, std::int64_t& out) {
    out = 0;
    int shift = 0;
    std::uint8_t byte = 0;
    for (int i = 0; i < 10; ++i) {
        int ch = in.get();
        if (ch == EOF) return false;
        byte = static_cast<std::uint8_t>(ch);
        out |= static_cast<std::int64_t>(byte & 0x7F) << shift;
        shift += 7;
        if (!(byte & 0x80)) break;
    }
    if (shift < 63 && (byte & 0x40)) {
        out |= -static_cast<std::int64_t>(1) << shift;
    }
    return true;
}

/* --- Constant serialization (compact) --- */

void writeConstant(std::ostream& out, const ir::Constant& value) {
    if (std::holds_alternative<std::monostate>(value)) {
        out.put(0);
    } else if (std::holds_alternative<bool>(value)) {
        out.put(1);
        out.put(std::get<bool>(value) ? 1 : 0);
    } else if (std::holds_alternative<std::int64_t>(value)) {
        out.put(2);
        writeSleb128(out, std::get<std::int64_t>(value));
    } else if (std::holds_alternative<double>(value)) {
        out.put(3);
        std::uint64_t bits = 0;
        double number = std::get<double>(value);
        std::memcpy(&bits, &number, sizeof(bits));
        for (int i = 0; i < 8; ++i) out.put(static_cast<char>((bits >> (i * 8)) & 0xff));
    } else if (std::holds_alternative<std::string>(value)) {
        out.put(4);
        const std::string& text = std::get<std::string>(value);
        writeUleb128(out, text.size());
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    } else if (std::holds_alternative<ir::ClosureValue>(value)) {
        out.put(7);
        const auto& cv = std::get<ir::ClosureValue>(value);
        writeSleb128(out, cv.fnIndex);
        writeUleb128(out, cv.upvalues.size());
    } else if (std::holds_alternative<ir::DictValue>(value)) {
        out.put(6);
        const auto& dict = std::get<ir::DictValue>(value);
        writeUleb128(out, dict.entries.size());
    } else {
        out.put(5);
        const auto& arr = std::get<ir::ArrayValue>(value);
        writeUleb128(out, arr.elements.size());
    }
}

bool readConstant(std::istream& in, ir::Constant& out) {
    int tagCh = in.get();
    if (tagCh == EOF) return false;
    std::uint8_t tag = static_cast<std::uint8_t>(tagCh);
    if (tag == 0) {
        out = std::monostate{};
    } else if (tag == 1) {
        int v = in.get();
        if (v == EOF) return false;
        out = v != 0;
    } else if (tag == 2) {
        std::int64_t v = 0;
        if (!readSleb128(in, v)) return false;
        out = v;
    } else if (tag == 3) {
        std::uint64_t bits = 0;
        for (int i = 0; i < 8; ++i) {
            int ch = in.get();
            if (ch == EOF) return false;
            bits |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(ch)) << (i * 8);
        }
        double number = 0;
        std::memcpy(&number, &bits, sizeof(number));
        out = number;
    } else if (tag == 4) {
        std::uint64_t len = 0;
        if (!readUleb128(in, len)) return false;
        if (len > 16u * 1024u * 1024u) return false;
        std::string text(len, '\0');
        if (len > 0 && !in.read(text.data(), static_cast<std::streamsize>(len))) return false;
        out = std::move(text);
    } else if (tag == 5) {
        std::uint64_t count = 0;
        if (!readUleb128(in, count)) return false;
        if (count > 16u * 1024u * 1024u) return false;
        ir::ArrayValue arr;
        arr.elements.assign(static_cast<std::size_t>(count), ir::kNullHandle);
        for (std::uint64_t i = 0; i < count; ++i) {
            std::uint32_t placeholder = 0;
            std::uint64_t tmp = 0;
            if (!readUleb128(in, tmp)) return false;
            (void)tmp;
        }
        out = std::move(arr);
    } else if (tag == 6) {
        std::uint64_t count = 0;
        if (!readUleb128(in, count)) return false;
        if (count > 16u * 1024u * 1024u) return false;
        ir::DictValue dict;
        dict.entries.assign(static_cast<std::size_t>(count), {ir::kNullHandle, ir::kNullHandle});
        for (std::uint64_t i = 0; i < count * 2; ++i) {
            std::uint64_t tmp = 0;
            if (!readUleb128(in, tmp)) return false;
            (void)tmp;
        }
        out = std::move(dict);
    } else if (tag == 7) {
        std::int64_t fnIndex = 0;
        if (!readSleb128(in, fnIndex)) return false;
        std::uint64_t count = 0;
        if (!readUleb128(in, count)) return false;
        ir::ClosureValue cv;
        cv.fnIndex = static_cast<int>(fnIndex);
        cv.upvalues.assign(static_cast<std::size_t>(count), nullptr);
        out = std::move(cv);
    } else {
        return false;
    }
    return true;
}

}  // namespace

/* --- Public API --- */

bool saveBundle(const BytecodeModule& module, const std::string& path, std::string& error) {
    std::ostringstream oss(std::ios::binary | std::ios::out);
    // serialize (copy of original logic) into oss
    oss.write(kMagic, 4);
    writeUleb128(oss, kFormatVersion);
    writeUleb128(oss, module.functions.size());
    writeSleb128(oss, module.mainIndex);
    for (const Proto& proto : module.functions) {
        writeUleb128(oss, proto.name.size());
        oss.write(proto.name.data(), static_cast<std::streamsize>(proto.name.size()));
        writeSleb128(oss, proto.paramCount);
        writeSleb128(oss, proto.localCount);
        writeSleb128(oss, proto.regCount);
        writeUleb128(oss, proto.upvalues.size());
        for (const ir::Upvalue& uv : proto.upvalues) {
            writeSleb128(oss, uv.index);
            oss.put(uv.isLocal ? 1 : 0);
            writeSleb128(oss, uv.regOrSlot);
            writeSleb128(oss, uv.typeKind);
        }
        writeUleb128(oss, proto.constants.size());
        for (const ir::Constant& value : proto.constants) writeConstant(oss, value);
        writeUleb128(oss, proto.code.size());
        for (const Inst& inst : proto.code) {
            oss.put(static_cast<char>(inst.op));
            writeSleb128(oss, inst.a);
            writeSleb128(oss, inst.b);
            writeSleb128(oss, inst.c);
        }
    }
    if (!oss) { error = "serialization failed"; return false; }
    std::string raw = oss.str();
    std::ofstream out(path, std::ios::binary);
    if (!out) { error = "cannot open '" + path + "' for writing"; return false; }
    // header magic for compressed/uncompressed
#if defined(VYX_HAS_ZSTD)
    size_t bound = ZSTD_compressBound(raw.size());
    std::vector<char> comp(bound);
    size_t csize = ZSTD_compress(comp.data(), bound, raw.data(), raw.size(), 22);
    if (ZSTD_isError(csize)) { error = "zstd compress failed"; return false; }
    const char magic[4] = {'V','Y','X','Z'};
    out.write(magic,4);
    writeUleb128(out, static_cast<std::uint64_t>(raw.size()));
    writeUleb128(out, static_cast<std::uint64_t>(csize));
    out.write(comp.data(), static_cast<std::streamsize>(csize));
#else
    out.write(kMagic,4);
    writeUleb128(out, kFormatVersion);
    // fallback: write raw uncompressed bundle format not re-implemented here; store raw
    out.write(raw.data(), static_cast<std::streamsize>(raw.size()));
#endif
    return static_cast<bool>(out);
}

bool loadBundle(const std::string& path, BytecodeModule& module, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) { error = "cannot open '" + path + "' for reading"; return false; }
    std::vector<char> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    std::string raw;
    if (file.size() >= 4 && std::memcmp(file.data(), "VYXZ", 4) == 0) {
#if defined(VYX_HAS_ZSTD)
        size_t pos = 4;
        // parse sizes via simple stream
        std::istringstream hdr(std::string(file.data()+pos, file.size()-pos), std::ios::binary);
        std::uint64_t orig=0, csize=0;
        if (!readUleb128(hdr, orig) || !readUleb128(hdr, csize)) { error="bad header"; return false; }
        size_t headerConsumed = static_cast<size_t>(hdr.tellg());
        const char* cdata = file.data() + 4 + headerConsumed;
        raw.resize(orig);
        size_t dsize = ZSTD_decompress(raw.data(), orig, cdata, csize);
        if (ZSTD_isError(dsize) || dsize != orig) { error = "zstd decompress failed"; return false; }
#else
        error = "compressed bundle unsupported (no zstd)"; return false;
#endif
    } else {
        // uncompressed legacy: strip 4 magic + version then rest is raw serialized? Our raw serialization included magic+version originally; here raw file is legacy format. Just parse directly from file stream.
        std::istringstream iss(std::string(file.data(), file.size()), std::ios::binary);
        char magic[4]={0,0,0,0};
        if (!iss.read(magic,4) || std::memcmp(magic,kMagic,4)!=0) { error="not a bundle"; return false; }
        std::uint64_t version=0;
        if (!readUleb128(iss, version) || version != kFormatVersion) { error="version mismatch"; return false; }
        // parse rest like original but from iss
        std::uint64_t fnCount=0;
        if (!readUleb128(iss, fnCount)) { error="truncated"; return false; }
        std::int64_t mainIdx=0;
        if (!readSleb128(iss, mainIdx)) { error="truncated"; return false; }
        module.mainIndex = static_cast<std::int32_t>(mainIdx);
        module.functions.clear();
        for (std::uint64_t f=0; f<fnCount; ++f) {
            Proto proto;
            std::uint64_t nameLen=0;
            if (!readUleb128(iss, nameLen) || nameLen > 16u*1024u*1024u) { error="truncated"; return false; }
            proto.name.assign(nameLen,'\0');
            if (nameLen>0 && !iss.read(proto.name.data(), static_cast<std::streamsize>(nameLen))) { error="truncated"; return false; }
            std::int64_t pc=0,lc=0,rc=0;
            if (!readSleb128(iss,pc)||!readSleb128(iss,lc)||!readSleb128(iss,rc)){error="truncated";return false;}
            proto.paramCount=static_cast<std::int32_t>(pc);
            proto.localCount=static_cast<std::int32_t>(lc);
            proto.regCount=static_cast<std::int32_t>(rc);
            std::uint64_t uvCount=0;
            if (!readUleb128(iss,uvCount)||uvCount>16u*1024u*1024u){error="truncated";return false;}
            for(std::uint64_t i=0;i<uvCount;++i){
                ir::Upvalue uv; std::int64_t idx=0,ror=0,tk=0;
                if(!readSleb128(iss,idx)){error="truncated";return false;}
                int isLocal=iss.get(); if(isLocal==EOF){error="truncated";return false;}
                if(!readSleb128(iss,ror)||!readSleb128(iss,tk)){error="truncated";return false;}
                uv.index=static_cast<int>(idx); uv.isLocal=isLocal!=0; uv.regOrSlot=static_cast<int>(ror); uv.typeKind=static_cast<int>(tk);
                proto.upvalues.push_back(std::move(uv));
            }
            std::uint64_t constCount=0;
            if (!readUleb128(iss,constCount)||constCount>16u*1024u*1024u){error="truncated";return false;}
            for(std::uint64_t i=0;i<constCount;++i){
                ir::Constant value;
                if(!readConstant(iss,value)){error="truncated";return false;}
                proto.constants.push_back(std::move(value));
            }
            std::uint64_t codeCount=0;
            if(!readUleb128(iss,codeCount)||codeCount>16u*1024u*1024u){error="truncated";return false;}
            for(std::uint64_t i=0;i<codeCount;++i){
                int opByte=iss.get(); if(opByte==EOF){error="truncated";return false;}
                Inst inst; inst.op=static_cast<Op>(static_cast<std::uint8_t>(opByte));
                std::int64_t a=0,b=0,c=0;
                if(!readSleb128(iss,a)||!readSleb128(iss,b)||!readSleb128(iss,c)){error="truncated";return false;}
                inst.a=static_cast<std::int32_t>(a); inst.b=static_cast<std::int32_t>(b); inst.c=static_cast<std::int32_t>(c);
                proto.code.push_back(inst);
            }
            module.functions.push_back(std::move(proto));
        }
        if(!validateBytecode(module,error)){ error="'"+path+"': "+error; module.functions.clear(); return false; }
        return true;
    }
    // compressed path: raw now contains uncompressed serialized bundle (with magic+version)
    std::istringstream iss(raw, std::ios::binary);
    char magic[4]={0,0,0,0};
    if(!iss.read(magic,4)||std::memcmp(magic,kMagic,4)!=0){error="not a bundle";return false;}
    std::uint64_t version=0;
    if(!readUleb128(iss,version)||version!=kFormatVersion){error="version mismatch";return false;}
    std::uint64_t fnCount=0;
    if(!readUleb128(iss,fnCount)){error="truncated";return false;}
    std::int64_t mainIdx=0;
    if(!readSleb128(iss,mainIdx)){error="truncated";return false;}
    module.mainIndex=static_cast<std::int32_t>(mainIdx);
    module.functions.clear();
    for(std::uint64_t f=0; f<fnCount; ++f){
        Proto proto;
        std::uint64_t nameLen=0;
        if(!readUleb128(iss,nameLen)||nameLen>16u*1024u*1024u){error="truncated";return false;}
        proto.name.assign(nameLen,'\0');
        if(nameLen>0 && !iss.read(proto.name.data(), static_cast<std::streamsize>(nameLen))){error="truncated";return false;}
        std::int64_t pc=0,lc=0,rc=0;
        if(!readSleb128(iss,pc)||!readSleb128(iss,lc)||!readSleb128(iss,rc)){error="truncated";return false;}
        proto.paramCount=static_cast<std::int32_t>(pc);
        proto.localCount=static_cast<std::int32_t>(lc);
        proto.regCount=static_cast<std::int32_t>(rc);
        std::uint64_t uvCount=0;
        if(!readUleb128(iss,uvCount)||uvCount>16u*1024u*1024u){error="truncated";return false;}
        for(std::uint64_t i=0;i<uvCount;++i){
            ir::Upvalue uv; std::int64_t idx=0,ror=0,tk=0;
            if(!readSleb128(iss,idx)){error="truncated";return false;}
            int isLocal=iss.get(); if(isLocal==EOF){error="truncated";return false;}
            if(!readSleb128(iss,ror)||!readSleb128(iss,tk)){error="truncated";return false;}
            uv.index=static_cast<int>(idx); uv.isLocal=isLocal!=0; uv.regOrSlot=static_cast<int>(ror); uv.typeKind=static_cast<int>(tk);
            proto.upvalues.push_back(std::move(uv));
        }
        std::uint64_t constCount=0;
        if(!readUleb128(iss,constCount)||constCount>16u*1024u*1024u){error="truncated";return false;}
        for(std::uint64_t i=0;i<constCount;++i){
            ir::Constant value;
            if(!readConstant(iss,value)){error="truncated";return false;}
            proto.constants.push_back(std::move(value));
        }
        std::uint64_t codeCount=0;
        if(!readUleb128(iss,codeCount)||codeCount>16u*1024u*1024u){error="truncated";return false;}
        for(std::uint64_t i=0;i<codeCount;++i){
            int opByte=iss.get(); if(opByte==EOF){error="truncated";return false;}
            Inst inst; inst.op=static_cast<Op>(static_cast<std::uint8_t>(opByte));
            std::int64_t a=0,b=0,c=0;
            if(!readSleb128(iss,a)||!readSleb128(iss,b)||!readSleb128(iss,c)){error="truncated";return false;}
            inst.a=static_cast<std::int32_t>(a); inst.b=static_cast<std::int32_t>(b); inst.c=static_cast<std::int32_t>(c);
            proto.code.push_back(inst);
        }
        module.functions.push_back(std::move(proto));
    }
    if(!validateBytecode(module,error)){ error="'"+path+"': "+error; module.functions.clear(); return false; }
    return true;
}

}  // namespace vyx::vm
