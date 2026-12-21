#pragma once

#include <map>
#include <string>
#include <variant>
#include <vector>

namespace vyx {

/* Minimal JSON value sufficient for LSP / DAP message framing.
   Supports null, bool, integer, double, string, array, object. */
struct JsonValue {
    enum class Type { Null, Bool, Int, Double, String, Array, Object };

    Type type = Type::Null;
    bool boolVal = false;
    long long intVal = 0;
    double doubleVal = 0.0;
    std::string stringVal;
    std::vector<JsonValue> arrayVal;
    std::map<std::string, JsonValue> objectVal;

    static JsonValue null() { JsonValue v; v.type = Type::Null; return v; }
    static JsonValue bool_(bool b) { JsonValue v; v.type = Type::Bool; v.boolVal = b; return v; }
    static JsonValue int_(long long n) { JsonValue v; v.type = Type::Int; v.intVal = n; return v; }
    static JsonValue double_(double d) { JsonValue v; v.type = Type::Double; v.doubleVal = d; return v; }
    static JsonValue string_(std::string s) { JsonValue v; v.type = Type::String; v.stringVal = std::move(s); return v; }
    static JsonValue array_(std::vector<JsonValue> a) { JsonValue v; v.type = Type::Array; v.arrayVal = std::move(a); return v; }
    static JsonValue object_(std::map<std::string, JsonValue> o) { JsonValue v; v.type = Type::Object; v.objectVal = std::move(o); return v; }

    bool isObject() const { return type == Type::Object; }
    bool isArray() const { return type == Type::Array; }
    bool isString() const { return type == Type::String; }
    bool isInt() const { return type == Type::Int; }
    bool isDouble() const { return type == Type::Double; }
    bool isBool() const { return type == Type::Bool; }
    bool isNull() const { return type == Type::Null; }

    const JsonValue* find(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = objectVal.find(key);
        return it == objectVal.end() ? nullptr : &it->second;
    }

    const std::string& asString() const { return stringVal; }
    long long asInt() const { return intVal; }
    double asDouble() const { return doubleVal; }
    bool asBool() const { return boolVal; }
    const std::vector<JsonValue>& asArray() const { return arrayVal; }
    const std::map<std::string, JsonValue>& asObject() const { return objectVal; }
};

/* Serialize a JsonValue to a compact JSON string. */
std::string jsonSerialize(const JsonValue& v);

/* Parse a JSON string into a JsonValue. Returns false on error. */
bool jsonParse(const std::string& text, JsonValue& out, std::string* error = nullptr);

}  // namespace vyx
