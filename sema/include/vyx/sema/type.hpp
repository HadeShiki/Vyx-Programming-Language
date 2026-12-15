#pragma once

#include <string>
#include <string_view>

namespace vyx {

enum class TypeKind {
    Unknown,
    Nil,
    Bool,
    Int,
    Float,
    String,
    Void,
    Function
};

struct Type {
    TypeKind kind = TypeKind::Unknown;
    std::string name;

    bool operator==(const Type& other) const { return kind == other.kind; }
    bool operator!=(const Type& other) const { return kind != other.kind; }
};

Type typeFromName(std::string_view name);
bool isKnownTypeName(std::string_view name);
std::string typeName(TypeKind kind);
std::string typeName(const Type& type);
bool isNumeric(TypeKind kind);
bool isAssignableTo(const Type& from, const Type& to);

}
