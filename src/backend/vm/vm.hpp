#pragma once

#include "backend/vm/bytecode.hpp"

#include <string>

namespace vyx::vm {

class Vm {
public:
    bool run(const BytecodeModule& module, std::string& error);

private:
    static std::string format(const ir::Constant& value);
};

}
