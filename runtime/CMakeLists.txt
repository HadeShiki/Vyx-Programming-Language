cmake_minimum_required(VERSION 3.28)
project(vyx-runtime LANGUAGES C)

add_library(vyxrt STATIC
    alloc.c
    os.c
)
target_include_directories(vyxrt PUBLIC .)
target_compile_features(vyxrt PUBLIC c_std_17)
