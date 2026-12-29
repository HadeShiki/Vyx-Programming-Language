#include "vyx/sema/type.hpp"

namespace vyx {

Type typeFromName(std::string_view name) {
    if (name == "i8" || name == "i16" || name == "i32" || name == "i64" || name == "u8" || name == "u16" || name == "u32" || name == "u64" || name == "int" || name == "isize" || name == "usize") {
        return Type{TypeKind::Int, std::string(name)};
    }
    if (name == "f32" || name == "f64" || name == "float" || name == "double") {
        return Type{TypeKind::Float, std::string(name)};
    }
    if (name == "bool") return Type{TypeKind::Bool, "bool"};
    if (name == "string" || name == "str") return Type{TypeKind::String, "string"};
    if (name == "void") return Type{TypeKind::Void, "void"};
    if (name == "dict") return Type{TypeKind::Dict, "dict"};
    if (name == "channel") return Type{TypeKind::Channel, "channel"};
    if (name == "auto" || name.empty()) return Type{TypeKind::Unknown, "auto"};
    return Type{TypeKind::Unknown, std::string(name)};
}

bool isKnownTypeName(std::string_view name, const std::unordered_set<std::string>& knownStructs) {
    if (knownStructs.find(std::string(name)) != knownStructs.end()) return true;
    auto t = typeFromName(name);
    return t.kind != TypeKind::Unknown || name == "auto";
}

std::string typeName(TypeKind kind) {
    switch (kind) {
    case TypeKind::Unknown: return "auto";
    case TypeKind::Nil: return "nil";
    case TypeKind::Bool: return "bool";
    case TypeKind::Int: return "i64";
    case TypeKind::Float: return "f64";
    case TypeKind::String: return "string";
    case TypeKind::Void: return "void";
    case TypeKind::Function: return "fn";
    case TypeKind::Struct: return "struct";
    case TypeKind::Array: return "array";
    case TypeKind::Enum: return "enum";
    case TypeKind::Dict: return "dict";
    case TypeKind::Channel: return "channel";
    }
    return "?";
}

std::string typeName(const Type& type) {
    const std::string base = type.name.empty() ? typeName(type.kind) : type.name;
    return type.optional ? base + "?" : base;
}

bool isNumeric(TypeKind kind) {
    return kind == TypeKind::Int || kind == TypeKind::Float;
}

bool isAssignableTo(const Type& from, const Type& to) {
    if (to.kind == TypeKind::Unknown) return true;
    if (from.kind == TypeKind::Unknown) return true;
    if (to.optional) {
        if (from.kind == TypeKind::Nil) return true;
        Type bareFrom = from;
        bareFrom.optional = false;
        Type bareTo = to;
        bareTo.optional = false;
        return isAssignableTo(bareFrom, bareTo);
    }
    if (from.optional) return false;
    if (from.kind == to.kind) return true;
    if (from.kind == TypeKind::Int && to.kind == TypeKind::Float) return true;
    if (from.kind == TypeKind::Nil && (to.kind == TypeKind::Struct || to.kind == TypeKind::Enum)) return true;
    return false;
}

}
