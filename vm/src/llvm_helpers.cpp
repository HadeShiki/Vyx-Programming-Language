#include "vyx/gc.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {

/* Allocate an array of `size` boxed i64 cells. The length is stored at
   elements[-1]; the returned pointer points at the first element so that
   generated code can index with a plain offset. All cells start as 0 (nil). */
void* vyxrt_new_array(std::int64_t size) {
    if (size < 0) size = 0;
    std::size_t bytes = sizeof(std::int64_t) + static_cast<std::size_t>(size) * sizeof(std::int64_t);
    void* raw = std::malloc(bytes);
    if (!raw) return nullptr;
    std::int64_t* p = static_cast<std::int64_t*>(raw);
    p[0] = size;
    for (std::int64_t i = 0; i < size; ++i) p[1 + i] = 0;
    return p + 1;
}

/* Bounds-checked element read. Returns 0 (nil) on out-of-range. */
std::int64_t vyxrt_array_get(void* arr, std::int64_t idx) {
    std::int64_t* elems = static_cast<std::int64_t*>(arr);
    std::int64_t len = elems[-1];
    if (idx < 0 || idx >= len) return 0;
    return elems[1 + idx];
}

/* Bounds-checked element write. No-op on out-of-range. */
void vyxrt_array_set(void* arr, std::int64_t idx, std::int64_t cell) {
    std::int64_t* elems = static_cast<std::int64_t*>(arr);
    std::int64_t len = elems[-1];
    if (idx < 0 || idx >= len) return;
    elems[1 + idx] = cell;
}

/* Element count. */
std::int64_t vyxrt_array_len(void* arr) {
    return static_cast<std::int64_t*>(arr)[-1];
}

/* Format array as a Vyx source literal. Cells are printed as integers;
   doubles/pointers render as their bit pattern. Returns a pointer to a
   thread-local buffer (not thread-safe across calls). */
const char* vyxrt_array_format(void* arr) {
    static thread_local std::string out;
    out.clear();
    out.reserve(64);
    out.push_back('[');
    std::int64_t* elems = static_cast<std::int64_t*>(arr);
    std::int64_t len = elems[-1];
    for (std::int64_t i = 0; i < len; ++i) {
        if (i) {
            out.push_back(',');
            out.push_back(' ');
        }
        out += std::to_string(elems[1 + i]);
    }
    out.push_back(']');
    return out.c_str();
}

}  // extern "C"
