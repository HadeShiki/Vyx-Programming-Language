#define _POSIX_C_SOURCE 200809L

#include "os.h"

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <time.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#endif

static char* copyRange(const char* text, size_t length) {
    char* out = (char*)malloc(length + 1);
    if (!out) return NULL;
    if (length) memcpy(out, text, length);
    out[length] = '\0';
    return out;
}

char* vyxrt_read_file(const char* path) {
    if (!path) return copyRange("", 0);
    FILE* file = fopen(path, "rb");
    if (!file) return copyRange("", 0);
    size_t capacity = 256;
    size_t length = 0;
    char* buffer = (char*)malloc(capacity);
    if (!buffer) {
        fclose(file);
        return copyRange("", 0);
    }
    for (;;) {
        if (length + 1 >= capacity) {
            capacity *= 2;
            char* next = (char*)realloc(buffer, capacity);
            if (!next) break;
            buffer = next;
        }
        size_t got = fread(buffer + length, 1, capacity - length - 1, file);
        if (got == 0) break;
        length += got;
    }
    fclose(file);
    buffer[length] = '\0';
    return buffer;
}

int vyxrt_write_file_n(const char* path, const char* data, size_t length) {
    if (!path || !data) return 0;
    FILE* file = fopen(path, "wb");
    if (!file) return 0;
    int ok = fwrite(data, 1, length, file) == length;
    if (fclose(file) != 0) ok = 0;
    return ok;
}

int vyxrt_write_file(const char* path, const char* text) {
    if (!path || !text) return 0;
    return vyxrt_write_file_n(path, text, strlen(text));
}

static VyxHandler* vyxrt_top_handler = NULL;
static char vyxrt_error_buffer[256];

VyxHandler* vyxrt_handler_new(void) {
    return (VyxHandler*)calloc(1, sizeof(VyxHandler));
}

void vyxrt_handler_free(VyxHandler* handler) {
    free(handler);
}

void vyxrt_handler_link(VyxHandler* handler) {
    handler->prev = vyxrt_top_handler;
    vyxrt_top_handler = handler;
}

void vyxrt_handler_pop(VyxHandler* handler) {
    if (vyxrt_top_handler == handler) vyxrt_top_handler = handler->prev;
}

void vyxrt_raise(const char* message) {
    const char* text = message ? message : "runtime error";
    size_t i = 0;
    while (text[i] && i + 1 < sizeof(vyxrt_error_buffer)) {
        vyxrt_error_buffer[i] = text[i];
        ++i;
    }
    vyxrt_error_buffer[i] = '\0';
    if (!vyxrt_top_handler) {
        fprintf(stderr, "runtime error: %s\n", vyxrt_error_buffer);
        exit(1);
    }
    VyxHandler* handler = vyxrt_top_handler;
    vyxrt_top_handler = handler->prev;
    longjmp(handler->buf, 1);
}

const char* vyxrt_last_error(void) {
    return vyxrt_error_buffer;
}

#if defined(_WIN32)
static int collectDirectoryEntries(const char* dir, char*** namesOut, size_t* countOut) {
    const size_t dirLength = strlen(dir);
    const int trailingSeparator = dirLength > 0 && (dir[dirLength - 1] == '\\' || dir[dirLength - 1] == '/');
    char* pattern = (char*)malloc(dirLength + (trailingSeparator ? 0 : 1) + 2);
    if (!pattern) return 0;
    memcpy(pattern, dir, dirLength);
    size_t offset = dirLength;
    if (!trailingSeparator) pattern[offset++] = '\\';
    pattern[offset++] = '*';
    pattern[offset] = '\0';

    WIN32_FIND_DATAA findData;
    HANDLE handle = FindFirstFileA(pattern, &findData);
    free(pattern);
    if (handle == INVALID_HANDLE_VALUE) return 0;

    size_t count = 0;
    size_t capacity = 0;
    char** names = NULL;
    int failed = 0;
    do {
        if (strcmp(findData.cFileName, ".") != 0 && strcmp(findData.cFileName, "..") != 0) {
            if (count == capacity) {
                const size_t nextCapacity = capacity ? capacity * 2 : 16;
                char** resized = (char**)realloc(names, nextCapacity * sizeof(char*));
                if (!resized) { failed = 1; break; }
                names = resized;
                capacity = nextCapacity;
            }
            names[count] = copyRange(findData.cFileName, strlen(findData.cFileName));
            if (!names[count]) { failed = 1; break; }
            ++count;
        }
    } while (FindNextFileA(handle, &findData));
    FindClose(handle);

    if (failed) {
        for (size_t i = 0; i < count; ++i) free(names[i]);
        free(names);
        return 0;
    }
    *namesOut = names;
    *countOut = count;
    return 1;
}
#else
static int collectDirectoryEntries(const char* dir, char*** namesOut, size_t* countOut) {
    DIR* directory = opendir(dir);
    if (!directory) return 0;

    size_t count = 0;
    size_t capacity = 0;
    char** names = NULL;
    int failed = 0;
    struct dirent* entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        if (count == capacity) {
            const size_t nextCapacity = capacity ? capacity * 2 : 16;
            char** resized = (char**)realloc(names, nextCapacity * sizeof(char*));
            if (!resized) { failed = 1; break; }
            names = resized;
            capacity = nextCapacity;
        }
        names[count] = copyRange(entry->d_name, strlen(entry->d_name));
        if (!names[count]) { failed = 1; break; }
        ++count;
    }
    closedir(directory);

    if (failed) {
        for (size_t i = 0; i < count; ++i) free(names[i]);
        free(names);
        return 0;
    }
    *namesOut = names;
    *countOut = count;
    return 1;
}
#endif

static int compareNames(const void* left, const void* right) {
    return strcmp(*(const char* const*)left, *(const char* const*)right);
}

char* vyxrt_fs_list_dir(const char* path) {
    typedef struct { char* data; size_t length; size_t capacity; } StringBuilder;
    StringBuilder builder;
    builder.data = NULL;
    builder.length = 0;
    builder.capacity = 0;
    char** names = NULL;
    size_t count = 0;
    int ok = 1;
    if (ok) {
        size_t needed = 2;
        if (builder.capacity < needed) {
            builder.capacity = needed;
            builder.data = (char*)malloc(builder.capacity);
            if (!builder.data) ok = 0;
        }
        if (ok) { builder.data[0] = '['; builder.data[1] = '\0'; builder.length = 1; }
    }

    if (ok && path) ok = collectDirectoryEntries(path, &names, &count);

    if (ok && count > 1) qsort(names, count, sizeof(char*), compareNames);

    for (size_t i = 0; i < count && ok; ++i) {
        if (i > 0) {
            const char* comma = ",";
            size_t clen = 1;
            if (builder.length + clen + 1 > builder.capacity) {
                size_t nc = builder.capacity ? builder.capacity : 32;
                while (nc < builder.length + clen + 1) nc *= 2;
                char* nd = (char*)realloc(builder.data, nc);
                if (!nd) { ok = 0; break; }
                builder.data = nd; builder.capacity = nc;
            }
            memcpy(builder.data + builder.length, comma, clen);
            builder.length += clen;
            builder.data[builder.length] = '\0';
        }
        const char* name = names[i];
        size_t nlen = strlen(name);
        size_t need = 2 + nlen;
        for (size_t j = 0; j < nlen; ++j) {
            unsigned char c = (unsigned char)name[j];
            if (c == '"' || c == '\\' || c < 0x20) need += 5;
        }
        if (builder.length + need + 1 > builder.capacity) {
            size_t nc = builder.capacity ? builder.capacity : 32;
            while (nc < builder.length + need + 1) nc *= 2;
            char* nd = (char*)realloc(builder.data, nc);
            if (!nd) { ok = 0; break; }
            builder.data = nd; builder.capacity = nc;
        }
        builder.data[builder.length++] = '"';
        builder.data[builder.length] = '\0';
        for (size_t j = 0; j < nlen; ++j) {
            unsigned char c = (unsigned char)name[j];
            if (c == '"') { memcpy(builder.data + builder.length, "\\\"", 2); builder.length += 2; builder.data[builder.length] = '\0'; }
            else if (c == '\\') { memcpy(builder.data + builder.length, "\\\\", 2); builder.length += 2; builder.data[builder.length] = '\0'; }
            else if (c == '\b') { memcpy(builder.data + builder.length, "\\b", 2); builder.length += 2; builder.data[builder.length] = '\0'; }
            else if (c == '\f') { memcpy(builder.data + builder.length, "\\f", 2); builder.length += 2; builder.data[builder.length] = '\0'; }
            else if (c == '\n') { memcpy(builder.data + builder.length, "\\n", 2); builder.length += 2; builder.data[builder.length] = '\0'; }
            else if (c == '\r') { memcpy(builder.data + builder.length, "\\r", 2); builder.length += 2; builder.data[builder.length] = '\0'; }
            else if (c == '\t') { memcpy(builder.data + builder.length, "\\t", 2); builder.length += 2; builder.data[builder.length] = '\0'; }
            else if (c < 0x20) {
                char esc[7];
                int w = snprintf(esc, sizeof(esc), "\\u%04x", c);
                memcpy(builder.data + builder.length, esc, (size_t)w);
                builder.length += (size_t)w;
                builder.data[builder.length] = '\0';
            } else {
                builder.data[builder.length++] = (char)c;
                builder.data[builder.length] = '\0';
            }
        }
        builder.data[builder.length++] = '"';
        builder.data[builder.length] = '\0';
    }

    if (ok) {
        if (builder.length + 1 + 1 > builder.capacity) {
            size_t nc = builder.capacity ? builder.capacity : 32;
            while (nc < builder.length + 2) nc *= 2;
            char* nd = (char*)realloc(builder.data, nc);
            if (!nd) ok = 0;
            else { builder.data = nd; builder.capacity = nc; }
        }
        if (ok) { builder.data[builder.length++] = ']'; builder.data[builder.length] = '\0'; }
    }

    for (size_t i = 0; i < count; ++i) free(names[i]);
    free(names);
    if (!ok) {
        free(builder.data);
        return copyRange("[]", 2);
    }
    return builder.data;
}

int vyxrt_fs_remove(const char* path) {
    if (!path) return 0;
    return remove(path) == 0 ? 1 : 0;
}

int vyxrt_fs_exists(const char* path) {
#if defined(_WIN32)
    DWORD attrs = GetFileAttributesA(path);
    return attrs != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return stat(path, &st) == 0;
#endif
}

void vyxrt_sleep_ms(int ms) {
    if (ms <= 0) return;
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000);
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

double vyxrt_time_now(void) {
#if defined(_WIN32)
    return (double)GetTickCount64() / 1000.0;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
#endif
}

void vyxrt_time_sleep_ms(int ms) {
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec req = { .tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000L };
    nanosleep(&req, NULL);
#endif
}
