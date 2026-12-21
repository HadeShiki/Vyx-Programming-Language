#pragma once

#include "vyx/sema/type.hpp"
#include "vyx/support/source.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vyx {

struct Symbol {
    std::string name;
    Type type;
    int slot = -1;
    bool isConst = false;
    SourceLocation location;
};

class SymbolTable {
public:
    void pushScope();
    void popScope();
    int declare(const std::string& name, Type type, SourceLocation location, bool isConst = false);
    bool updateType(const std::string& name, const Type& type);
    std::optional<Symbol> lookup(const std::string& name) const;
    /* Returns the scope depth at which `name` is found (0 = current scope,
       1 = parent, ...), or nullopt if not found anywhere. */
    std::optional<int> lookupDepth(const std::string& name) const;
    int nextSlot() const { return nextSlot_; }
    int maxSlots() const { return maxSlots_; }
    void setSlot(const std::string& name, int slot);

private:
    bool visibleInCurrentScope(const std::string& name) const;

    std::vector<std::unordered_map<std::string, Symbol>> scopes_;
    int nextSlot_ = 0;
    int maxSlots_ = 0;
};

}
