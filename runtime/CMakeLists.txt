add_library(vyxrt STATIC
    alloc.c
    os.c
)
target_include_directories(vyxrt PUBLIC .)
target_compile_features(vyxrt PUBLIC c_std_17)
