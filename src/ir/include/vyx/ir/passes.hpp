#pragma once

#include "vyx/ir/ir.hpp"

#include <cstddef>
#include <string>
#include <unordered_set>

namespace vyx::ir {

/* Target-independent middle-end passes.
 *
 * The IR is register-based and every temporary register is assigned exactly
 * once (lowering allocates a fresh register per expression), which keeps these
 * passes small and cheap:
 *
 *   constant folding      evaluate arithmetic/comparisons on known constants
 *   copy propagation      fold `Store r, s; Load d, s` into uses of r
 *   branch folding        turn conditional jumps on known values into jumps
 *                         or fallthroughs
 *   jump threading        retarget jumps that land on other jumps
 *   dead code elimination remove pure instructions with no readers
 *   unreachable removal   drop code that no path can enter
 *
 * Every pass is a single linear scan; iteration stops when a round produces no
 * change, so cost is O(instructions) per round with a small constant. */
struct PassStats {
    std::size_t instructionsBefore = 0;
    std::size_t instructionsAfter = 0;
    std::size_t constantsFolded = 0;
    std::size_t copiesPropagated = 0;
    std::size_t deadInstructions = 0;
    std::size_t branchesFolded = 0;
    std::size_t jumpsThreaded = 0;
    std::size_t unreachableRemoved = 0;
    std::size_t passes = 0;

    std::size_t removed() const { return instructionsBefore - instructionsAfter; }
};

/* Optimization level:
   0 = none, 1 = default fixpoint passes, 2 = more aggressive iterations. */
PassStats optimizeFunction(Function& function, int maxIterations = 8,
                           const std::unordered_set<int>* pureFunctions = nullptr);
PassStats optimizeModule(Module& module, int optLevel = 1);

/* Structural verification. Returns false and fills `error` (when non-null)
   with a description of the first inconsistency. */
bool verifyModule(const Module& module, std::string* error = nullptr);

}  // namespace vyx::ir
