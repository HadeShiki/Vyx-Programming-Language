#include "os.h"
#include "vyx/gc.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" {

/* Allocate an array of `size` boxed i64 cells. The length is stored at
   elements[-1]; the returned pointer points at the first element so that
   generated code can index with a plain offset. All cells start as 0 (nil). */
void* vyxrt_new_array(std::int64_t size) {
    if (size < 0) size = 0;
    if (static_cast<std::uint64_t>(size) >
        (static_cast<std::uint64_t>(SIZE_MAX) - sizeof(std::int64_t)) / sizeof(std::int64_t))
        vyxrt_raise("out of memory");
    std::size_t bytes = sizeof(std::int64_t) + static_cast<std::size_t>(size) * sizeof(std::int64_t);
    void* raw = std::malloc(bytes);
    if (!raw) vyxrt_raise("out of memory");
    std::int64_t* p = static_cast<std::int64_t*>(raw);
    p[0] = size;
    for (std::int64_t i = 0; i < size; ++i) p[1 + i] = 0;
    return p + 1;
}

/* Bounds-checked element read. Returns 0 (nil) on out-of-range. */
std::int64_t vyxrt_array_get(void* arr, std::int64_t idx) {
    if (!arr) vyxrt_raise("index a non-array value");
    std::int64_t* elems = static_cast<std::int64_t*>(arr);
    std::int64_t len = elems[-1];
    if (idx < 0 || idx >= len) vyxrt_raise("array index out of bounds");
    return elems[idx];
}

/* Bounds-checked element write. Raises on out-of-range. */
void vyxrt_array_set(void* arr, std::int64_t idx, std::int64_t cell) {
    if (!arr) vyxrt_raise("index a non-array value");
    std::int64_t* elems = static_cast<std::int64_t*>(arr);
    std::int64_t len = elems[-1];
    if (idx < 0 || idx >= len) vyxrt_raise("array index out of bounds");
    elems[idx] = cell;
}

/* Element count. */
std::int64_t vyxrt_array_len(void* arr) {
    if (!arr) vyxrt_raise("length of a non-array value");
    return static_cast<std::int64_t*>(arr)[-1];
}

void* vyxrt_array_slice(void* arr, std::int64_t new_len) {
    std::int64_t* elems = static_cast<std::int64_t*>(arr);
    std::int64_t len = elems[-1];
    if (new_len < 0) new_len = 0;
    if (new_len > len) new_len = len;
    std::size_t bytes = sizeof(std::int64_t) + static_cast<std::size_t>(new_len) * sizeof(std::int64_t);
    void* raw = std::malloc(bytes);
    if (!raw) return nullptr;
    std::int64_t* p = static_cast<std::int64_t*>(raw);
    p[0] = new_len;
    for (std::int64_t i = 0; i < new_len; ++i) p[1 + i] = elems[i];
    return p + 1;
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
        out += std::to_string(elems[i]);
    }
    out.push_back(']');
    return out.c_str();
}

void* vyxrt_str_split(const char* text, const char* sep) {
    std::string s = text ? text : "";
    std::string d = sep ? sep : "";
    std::vector<std::string> parts;
    if (d.empty()) {
        parts.push_back(s);
    } else {
        std::size_t pos = 0;
        for (;;) {
            std::size_t found = s.find(d, pos);
            if (found == std::string::npos) {
                parts.push_back(s.substr(pos));
                break;
            }
            parts.push_back(s.substr(pos, found - pos));
            pos = found + d.size();
        }
    }
    std::size_t bytes = sizeof(std::int64_t) + parts.size() * sizeof(std::int64_t);
    void* raw = std::malloc(bytes);
    if (!raw) return nullptr;
    std::int64_t* p = static_cast<std::int64_t*>(raw);
    p[0] = static_cast<std::int64_t>(parts.size());
    for (std::size_t i = 0; i < parts.size(); ++i) {
        std::size_t n = parts[i].size();
        char* copy = static_cast<char*>(std::malloc(n + 1));
        if (copy) {
            std::memcpy(copy, parts[i].data(), n);
            copy[n] = '\0';
        }
        p[1 + i] = reinterpret_cast<std::int64_t>(copy);
    }
    return p + 1;
}

namespace {

bool dictKeyMatches(std::int64_t entryTag, std::int64_t entryKey, std::int64_t tag,
                    std::int64_t key) {
    if (entryTag != tag) return false;
    if (tag == 3) {
        const char* a = reinterpret_cast<const char*>(entryKey);
        const char* b = reinterpret_cast<const char*>(key);
        return a && b && std::strcmp(a, b) == 0;
    }
    return entryKey == key;
}

std::int64_t* dictEntries(std::int64_t* header) {
    return reinterpret_cast<std::int64_t*>(header[2]);
}

std::int64_t* dictFindEntry(std::int64_t* entries, std::int64_t count, std::int64_t tag,
                            std::int64_t key) {
    for (std::int64_t i = 0; i < count; ++i) {
        std::int64_t* entry = entries + i * 4;
        if (dictKeyMatches(entry[0], entry[1], tag, key)) return entry;
    }
    return nullptr;
}

}  // namespace

void* vyxrt_dict_new(void) {
    std::int64_t* header = static_cast<std::int64_t*>(std::calloc(3, sizeof(std::int64_t)));
    if (!header) return nullptr;
    header[0] = 0;
    header[1] = 8;
    header[2] = reinterpret_cast<std::int64_t>(
        std::calloc(8 * 4, sizeof(std::int64_t)));
    return header;
}

std::int64_t vyxrt_dict_get(void* dict, std::int64_t tag, std::int64_t key) {
    std::int64_t* header = static_cast<std::int64_t*>(dict);
    std::int64_t* entry = dictFindEntry(dictEntries(header), header[0], tag, key);
    return entry ? entry[3] : 0;
}

std::int32_t vyxrt_dict_has(void* dict, std::int64_t tag, std::int64_t key) {
    std::int64_t* header = static_cast<std::int64_t*>(dict);
    return dictFindEntry(dictEntries(header), header[0], tag, key) ? 1 : 0;
}

std::int64_t vyxrt_dict_len(void* dict) {
    return static_cast<std::int64_t*>(dict)[0];
}

void* vyxrt_dict_set(void* dict, std::int64_t tag, std::int64_t key, std::int64_t valueTag,
                     std::int64_t value) {
    std::int64_t* header = static_cast<std::int64_t*>(dict);
    std::int64_t* entries = dictEntries(header);
    std::int64_t* existing = dictFindEntry(entries, header[0], tag, key);
    if (existing) {
        existing[2] = valueTag;
        existing[3] = value;
        return dict;
    }
    std::int64_t count = header[0];
    std::int64_t capacity = header[1];
    if (count >= capacity) {
        if (capacity > 0 && capacity > INT64_MAX / 2) vyxrt_raise("out of memory");
        std::int64_t newCapacity = capacity > 0 ? capacity * 2 : 8;
        if (static_cast<std::uint64_t>(newCapacity) >
            static_cast<std::uint64_t>(SIZE_MAX) / (4 * sizeof(std::int64_t)))
            vyxrt_raise("out of memory");
        void* grown = std::realloc(entries, static_cast<std::size_t>(newCapacity) * 4 *
                                                sizeof(std::int64_t));
        if (!grown) vyxrt_raise("out of memory");
        entries = static_cast<std::int64_t*>(grown);
        header[1] = newCapacity;
        header[2] = reinterpret_cast<std::int64_t>(entries);
    }
    entries[count * 4 + 0] = tag;
    entries[count * 4 + 1] = key;
    entries[count * 4 + 2] = valueTag;
    entries[count * 4 + 3] = value;
    header[0] = count + 1;
    return dict;
}

void* vyxrt_dict_keys(void* dict) {
    std::int64_t* header = static_cast<std::int64_t*>(dict);
    std::int64_t* entries = dictEntries(header);
    std::int64_t count = header[0];
    std::size_t bytes = sizeof(std::int64_t) + static_cast<std::size_t>(count) * sizeof(std::int64_t);
    void* raw = std::malloc(bytes);
    if (!raw) return nullptr;
    std::int64_t* p = static_cast<std::int64_t*>(raw);
    p[0] = count;
    for (std::int64_t i = 0; i < count; ++i) p[1 + i] = entries[i * 4 + 1];
    return p + 1;
}

const char* vyxrt_dict_format(void* dict) {
    static thread_local std::string out;
    out.clear();
    out.push_back('{');
    std::int64_t* header = static_cast<std::int64_t*>(dict);
    std::int64_t* entries = dictEntries(header);
    std::int64_t count = header[0];
    auto appendCell = [&](std::int64_t tag, std::int64_t cell) {
        if (tag == 3) {
            const char* s = reinterpret_cast<const char*>(cell);
            out += s ? s : "nil";
        } else if (tag == 1) {
            double value = 0;
            std::memcpy(&value, &cell, sizeof(value));
            char buffer[64];
            std::snprintf(buffer, sizeof(buffer), "%g", value);
            out += buffer;
        } else if (tag == 2) {
            out += cell ? "true" : "false";
        } else {
            out += std::to_string(cell);
        }
    };
    for (std::int64_t i = 0; i < count; ++i) {
        if (i) out += ", ";
        appendCell(entries[i * 4 + 0], entries[i * 4 + 1]);
        out += ": ";
        appendCell(entries[i * 4 + 2], entries[i * 4 + 3]);
    }
    out.push_back('}');
    return out.c_str();
}

}  // extern "C"
