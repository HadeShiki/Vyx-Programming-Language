#pragma once

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace vyx {

enum class TypeKind {
    Unknown,
    Nil,
    Bool,
    Int,
    Float,
    String,
    Void,
    Function,
    Struct,
    Array,
    Enum,
    Dict,
    Channel
};

struct Type {
    TypeKind kind = TypeKind::Unknown;
    std::string name;
    bool optional = false;

    bool operator==(const Type& other) const { return kind == other.kind && name == other.name && optional == other.optional; }
    bool operator!=(const Type& other) const { return !(*this == other); }
};

struct StructField {
    std::string name;
    Type type;
    int index = -1;
};

struct StructType {
    std::string name;
    std::vector<StructField> fields;
};

struct EnumVariant {
    std::string name;
    int index = -1;
};

struct EnumType {
    std::string name;
    std::vector<EnumVariant> variants;
};

Type typeFromName(std::string_view name);
bool isKnownTypeName(std::string_view name, const std::unordered_set<std::string>& knownStructs = {});
std::string typeName(TypeKind kind);
std::string typeName(const Type& type);
bool isNumeric(TypeKind kind);
bool isAssignableTo(const Type& from, const Type& to);

}
