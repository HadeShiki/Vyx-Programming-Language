#include "vyx/support/version.hpp"
#include "vyx/vyx.h"
#include "vyx/vyx.hpp"

#include "vyx/driver/driver.hpp"

namespace vyx {

const char* version() {
    return kVersion;
}

}

extern "C" const char* vyx_version(void) {
    return vyx::version();
}

extern "C" int vyx_run_file(const char* path) {
    if (!path) return 1;
    return vyx::runDriver({std::string("vyx"), "run", path});
}
