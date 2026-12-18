#pragma once

#include <iostream>
#include <string>

namespace testutil {

inline int& failureCount() {
    static int count = 0;
    return count;
}

inline void check(bool condition, const std::string& message) {
    if (!condition) {
        ++failureCount();
        std::cout << "FAIL: " << message << "\n";
    }
}

}  // namespace testutil