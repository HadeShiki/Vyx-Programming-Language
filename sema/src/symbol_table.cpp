#include "vyx/sema/symbol_table.hpp"

namespace vyx {

void SymbolTable::pushScope() {
    scopes_.emplace_back();
}

void SymbolTable::popScope() {
    if (!scopes_.empty()) scopes_.pop_back();
}

bool SymbolTable::visibleInCurrentScope(const std::string& name) const {
    if (scopes_.empty()) return false;
    return scopes_.back().find(name) != scopes_.back().end();
}

int SymbolTable::declare(const std::string& name, Type type, SourceLocation location, bool isConst) {
    if (scopes_.empty()) pushScope();
    int slot = nextSlot_++;
    if (slot + 1 > maxSlots_) maxSlots_ = slot + 1;
    scopes_.back()[name] = Symbol{name, type, slot, isConst, location};
    return slot;
}

bool SymbolTable::updateType(const std::string& name, const Type& type) {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto found = it->find(name);
        if (found != it->end()) {
            found->second.type = type;
            return true;
        }
    }
    return false;
}

std::optional<Symbol> SymbolTable::lookup(const std::string& name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto found = it->find(name);
        if (found != it->end()) return found->second;
    }
    return std::nullopt;
}

std::optional<int> SymbolTable::lookupDepth(const std::string& name) const {
    int depth = 0;
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        if (it->find(name) != it->end()) return depth;
        ++depth;
    }
    return std::nullopt;
}

void SymbolTable::setSlot(const std::string& name, int slot) {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto found = it->find(name);
        if (found != it->end()) {
            found->second.slot = slot;
            return;
        }
    }
}

}
