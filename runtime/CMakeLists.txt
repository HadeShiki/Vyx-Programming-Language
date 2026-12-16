add_library(vyxrt STATIC
    alloc.c
    os.c
)
target_include_directories(vyxrt PUBLIC .)

# MSVC does not expose a `c_std_17` compile feature through CMake, so set the
# C standard through the target property (maps to /std:c11 on MSVC >= 19.28).
set_target_properties(vyxrt PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
)
