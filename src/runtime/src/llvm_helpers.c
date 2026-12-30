#include "os.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void* vyxrt_new_array(int64_t size) {
    if (size < 0) size = 0;
    if ((uint64_t)size > ((uint64_t)SIZE_MAX - sizeof(int64_t)) / sizeof(int64_t)) {
        vyxrt_raise("out of memory");
    }
    size_t bytes = sizeof(int64_t) + (size_t)size * sizeof(int64_t);
    void* raw = malloc(bytes);
    if (!raw) vyxrt_raise("out of memory");
    int64_t* p = (int64_t*)raw;
    p[0] = size;
    for (int64_t i = 0; i < size; ++i) p[1 + i] = VYX_NIL_INT;
    return p + 1;
}

int64_t vyxrt_array_get(void* arr, int64_t idx) {
    if (!arr) vyxrt_raise("index a non-array value");
    int64_t* elems = (int64_t*)arr;
    int64_t len = elems[-1];
    if (idx < 0 || idx >= len) vyxrt_raise("array index out of bounds");
    return elems[idx];
}

void vyxrt_array_set(void* arr, int64_t idx, int64_t cell) {
    if (!arr) vyxrt_raise("index a non-array value");
    int64_t* elems = (int64_t*)arr;
    int64_t len = elems[-1];
    if (idx < 0 || idx >= len) vyxrt_raise("array index out of bounds");
    elems[idx] = cell;
}

int64_t vyxrt_array_len(void* arr) {
    if (!arr) vyxrt_raise("length of a non-array value");
    return ((int64_t*)arr)[-1];
}

void* vyxrt_array_slice(void* arr, int64_t new_len) {
    if (!arr) vyxrt_raise("index a non-array value");
    int64_t* elems = (int64_t*)arr;
    int64_t len = elems[-1];
    if (new_len < 0) new_len = 0;
    if (new_len > len) new_len = len;
    size_t bytes = sizeof(int64_t) + (size_t)new_len * sizeof(int64_t);
    void* raw = malloc(bytes);
    if (!raw) return NULL;
    int64_t* p = (int64_t*)raw;
    p[0] = new_len;
    for (int64_t i = 0; i < new_len; ++i) p[1 + i] = elems[i];
    return p + 1;
}

typedef struct TextBuffer {
    char* data;
    size_t length;
    size_t capacity;
} TextBuffer;

static int buffer_reserve(TextBuffer* buffer, size_t extra) {
    if (buffer->length + extra + 1 <= buffer->capacity) return 1;
    size_t capacity = buffer->capacity ? buffer->capacity : 64;
    while (capacity < buffer->length + extra + 1) {
        if (capacity > SIZE_MAX / 2) return 0;
        capacity *= 2;
    }
    char* grown = (char*)realloc(buffer->data, capacity);
    if (!grown) return 0;
    buffer->data = grown;
    buffer->capacity = capacity;
    return 1;
}

static void buffer_append_n(TextBuffer* buffer, const char* text, size_t length) {
    if (!buffer_reserve(buffer, length)) return;
    memcpy(buffer->data + buffer->length, text, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
}

static void buffer_append(TextBuffer* buffer, const char* text) {
    buffer_append_n(buffer, text, strlen(text));
}

static void buffer_append_char(TextBuffer* buffer, char value) {
    if (!buffer_reserve(buffer, 1)) return;
    buffer->data[buffer->length++] = value;
    buffer->data[buffer->length] = '\0';
}

static void buffer_append_int(TextBuffer* buffer, int64_t value) {
    char digits[32];
    int length = snprintf(digits, sizeof(digits), "%lld", (long long)value);
    if (length > 0) buffer_append_n(buffer, digits, (size_t)length);
}

const char* vyxrt_array_format(void* arr) {
    if (!arr) return "nil";
    static _Thread_local TextBuffer buffer;
    buffer.length = 0;
    if (!buffer.data) {
        buffer.capacity = 64;
        buffer.data = (char*)malloc(buffer.capacity);
        if (!buffer.data) return "";
    }
    buffer.data[0] = '\0';
    buffer_append_char(&buffer, '[');
    int64_t* elems = (int64_t*)arr;
    int64_t len = elems[-1];
    for (int64_t i = 0; i < len; ++i) {
        if (i) buffer_append(&buffer, ", ");
        if (elems[i] == VYX_NIL_INT) buffer_append(&buffer, "nil");
        else buffer_append_int(&buffer, elems[i]);
    }
    buffer_append_char(&buffer, ']');
    return buffer.data;
}

void* vyxrt_str_split(const char* text, const char* sep) {
    const char* source = text ? text : "";
    const char* delimiter = sep ? sep : "";
    size_t delimiter_length = strlen(delimiter);
    size_t count = 1;
    if (delimiter_length > 0) {
        const char* cursor = source;
        while ((cursor = strstr(cursor, delimiter)) != NULL) {
            ++count;
            cursor += delimiter_length;
        }
    }
    size_t bytes = sizeof(int64_t) + count * sizeof(int64_t);
    void* raw = malloc(bytes);
    if (!raw) return NULL;
    int64_t* p = (int64_t*)raw;
    p[0] = (int64_t)count;
    size_t part_index = 0;
    const char* start = source;
    if (delimiter_length == 0) {
        size_t length = strlen(source);
        char* copy = (char*)malloc(length + 1);
        if (copy) {
            memcpy(copy, source, length);
            copy[length] = '\0';
        }
        p[1] = (int64_t)(intptr_t)copy;
        return p + 1;
    }
    for (;;) {
        const char* found = strstr(start, delimiter);
        size_t length = found ? (size_t)(found - start) : strlen(start);
        char* copy = (char*)malloc(length + 1);
        if (copy) {
            memcpy(copy, start, length);
            copy[length] = '\0';
        }
        p[1 + (int64_t)part_index] = (int64_t)(intptr_t)copy;
        ++part_index;
        if (!found) break;
        start = found + delimiter_length;
    }
    return p + 1;
}

static int dict_key_matches(int64_t entry_tag, int64_t entry_key, int64_t tag, int64_t key) {
    if (entry_tag != tag) return 0;
    if (tag == 3) {
        const char* a = (const char*)(intptr_t)entry_key;
        const char* b = (const char*)(intptr_t)key;
        return a && b && strcmp(a, b) == 0;
    }
    return entry_key == key;
}

static int64_t* dict_entries(int64_t* header) {
    return (int64_t*)(intptr_t)header[2];
}

static int64_t* dict_find_entry(int64_t* entries, int64_t count, int64_t tag, int64_t key) {
    for (int64_t i = 0; i < count; ++i) {
        int64_t* entry = entries + i * 4;
        if (dict_key_matches(entry[0], entry[1], tag, key)) return entry;
    }
    return NULL;
}

void* vyxrt_dict_new(void) {
    int64_t* header = (int64_t*)calloc(3, sizeof(int64_t));
    if (!header) return NULL;
    header[0] = 0;
    header[1] = 8;
    header[2] = (int64_t)(intptr_t)calloc(8 * 4, sizeof(int64_t));
    return header;
}

int64_t vyxrt_dict_get(void* dict, int64_t tag, int64_t key) {
    int64_t* header = (int64_t*)dict;
    if (!header) return VYX_NIL_INT;
    int64_t* entry = dict_find_entry(dict_entries(header), header[0], tag, key);
    return entry ? entry[3] : VYX_NIL_INT;
}

int32_t vyxrt_dict_has(void* dict, int64_t tag, int64_t key) {
    int64_t* header = (int64_t*)dict;
    if (!header) return 0;
    return dict_find_entry(dict_entries(header), header[0], tag, key) ? 1 : 0;
}

int64_t vyxrt_dict_len(void* dict) {
    return dict ? ((int64_t*)dict)[0] : 0;
}

void* vyxrt_dict_set(void* dict, int64_t tag, int64_t key, int64_t valueTag, int64_t value) {
    int64_t* header = (int64_t*)dict;
    if (!header) return dict;
    int64_t* entries = dict_entries(header);
    int64_t* existing = dict_find_entry(entries, header[0], tag, key);
    if (existing) {
        existing[2] = valueTag;
        existing[3] = value;
        return dict;
    }
    int64_t count = header[0];
    int64_t capacity = header[1];
    if (count >= capacity) {
        if (capacity > 0 && capacity > INT64_MAX / 2) vyxrt_raise("out of memory");
        int64_t new_capacity = capacity > 0 ? capacity * 2 : 8;
        if ((uint64_t)new_capacity > (uint64_t)SIZE_MAX / (4 * sizeof(int64_t))) {
            vyxrt_raise("out of memory");
        }
        void* grown = realloc(entries, (size_t)new_capacity * 4 * sizeof(int64_t));
        if (!grown) vyxrt_raise("out of memory");
        entries = (int64_t*)grown;
        header[1] = new_capacity;
        header[2] = (int64_t)(intptr_t)entries;
    }
    entries[count * 4 + 0] = tag;
    entries[count * 4 + 1] = key;
    entries[count * 4 + 2] = valueTag;
    entries[count * 4 + 3] = value;
    header[0] = count + 1;
    return dict;
}

void* vyxrt_dict_keys(void* dict) {
    int64_t* header = (int64_t*)dict;
    if (!header) return NULL;
    int64_t* entries = dict_entries(header);
    int64_t count = header[0];
    size_t bytes = sizeof(int64_t) + (size_t)count * sizeof(int64_t);
    void* raw = malloc(bytes);
    if (!raw) return NULL;
    int64_t* p = (int64_t*)raw;
    p[0] = count;
    for (int64_t i = 0; i < count; ++i) p[1 + i] = entries[i * 4 + 1];
    return p + 1;
}

static void append_cell(TextBuffer* buffer, int64_t tag, int64_t cell) {
    if (tag == 3) {
        const char* text = (const char*)(intptr_t)cell;
        buffer_append(buffer, text ? text : "nil");
    } else if (tag == 1) {
        if ((uint64_t)cell == VYX_NIL_DOUBLE_BITS) {
            buffer_append(buffer, "nil");
            return;
        }
        double value = 0.0;
        memcpy(&value, &cell, sizeof(value));
        char digits[64];
        int length = snprintf(digits, sizeof(digits), "%g", value);
        if (length > 0) buffer_append_n(buffer, digits, (size_t)length);
    } else if (tag == 2) {
        buffer_append(buffer, cell ? "true" : "false");
    } else if (cell == VYX_NIL_INT) {
        buffer_append(buffer, "nil");
    } else {
        buffer_append_int(buffer, cell);
    }
}

const char* vyxrt_dict_format(void* dict) {
    if (!dict) return "nil";
    static _Thread_local TextBuffer buffer;
    buffer.length = 0;
    if (!buffer.data) {
        buffer.capacity = 64;
        buffer.data = (char*)malloc(buffer.capacity);
        if (!buffer.data) return "";
    }
    buffer.data[0] = '\0';
    buffer_append_char(&buffer, '{');
    int64_t* header = (int64_t*)dict;
    if (header) {
        int64_t* entries = dict_entries(header);
        int64_t count = header[0];
        for (int64_t i = 0; i < count; ++i) {
            if (i) buffer_append(&buffer, ", ");
            append_cell(&buffer, entries[i * 4 + 0], entries[i * 4 + 1]);
            buffer_append(&buffer, ": ");
            append_cell(&buffer, entries[i * 4 + 2], entries[i * 4 + 3]);
        }
    }
    buffer_append_char(&buffer, '}');
    return buffer.data;
}
/* ---- Concurrency runtime ---- */

#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#endif

static volatile int registered_atexit = 0;

#if defined(_WIN32)
static volatile LONG active_threads = 0;
#else
static volatile int active_threads = 0;
static pthread_mutex_t active_lock = PTHREAD_MUTEX_INITIALIZER;
#endif

static int64_t next_thread_id = 0;

#if defined(_WIN32)
static void wait_all_threads(void) {
    while (InterlockedCompareExchange(&active_threads, 0, 0) > 0) {
        Sleep(1);
    }
}
#else
static void wait_all_threads(void) {
    for (;;) {
        pthread_mutex_lock(&active_lock);
        int n = active_threads;
        pthread_mutex_unlock(&active_lock);
        if (n <= 0) break;
        usleep(1000);
    }
}
#endif

typedef struct SpawnArgs {
    void* fn;
    int64_t a[8];
} SpawnArgs;

#if defined(_WIN32)
static DWORD WINAPI spawn_thread_proc(LPVOID param) {
    SpawnArgs* args = (SpawnArgs*)param;
    typedef int64_t (*Fn)(void*, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);
    Fn fn = (Fn)args->fn;
    fn(NULL, args->a[0], args->a[1], args->a[2], args->a[3], args->a[4], args->a[5], args->a[6], args->a[7]);
    free(args);
    InterlockedDecrement(&active_threads);
    return 0;
}
#else
static void* spawn_thread_proc(void* param) {
    SpawnArgs* args = (SpawnArgs*)param;
    typedef int64_t (*Fn)(void*, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t);
    Fn fn = (Fn)args->fn;
    fn(NULL, args->a[0], args->a[1], args->a[2], args->a[3], args->a[4], args->a[5], args->a[6], args->a[7]);
    free(args);
    pthread_mutex_lock(&active_lock);
    active_threads--;
    pthread_mutex_unlock(&active_lock);
    return NULL;
}
#endif

int64_t vyxrt_spawn(int64_t fn_index,
                     int64_t a0, int64_t a1, int64_t a2, int64_t a3,
                     int64_t a4, int64_t a5, int64_t a6, int64_t a7) {
    if (!registered_atexit) {
        registered_atexit = 1;
        atexit(wait_all_threads);
    }
    if (fn_index < 0 || fn_index >= vyxrt_fn_table_count) return -1;
    void* fn = vyxrt_fn_table[fn_index];
    if (!fn) return -1;

    SpawnArgs* args = (SpawnArgs*)malloc(sizeof(SpawnArgs));
    if (!args) return -1;
    args->fn = fn;
    args->a[0] = a0; args->a[1] = a1; args->a[2] = a2; args->a[3] = a3;
    args->a[4] = a4; args->a[5] = a5; args->a[6] = a6; args->a[7] = a7;

#if defined(_WIN32)
    InterlockedIncrement(&active_threads);
    HANDLE h = CreateThread(NULL, 0, spawn_thread_proc, args, 0, NULL);
    if (!h) {
        free(args);
        InterlockedDecrement(&active_threads);
        return -1;
    }
    CloseHandle(h);
#else
    pthread_mutex_lock(&active_lock);
    active_threads++;
    pthread_mutex_unlock(&active_lock);
    pthread_t t;
    if (pthread_create(&t, NULL, spawn_thread_proc, args) != 0) {
        free(args);
        pthread_mutex_lock(&active_lock);
        active_threads--;
        pthread_mutex_unlock(&active_lock);
        return -1;
    }
    pthread_detach(t);
#endif

    int64_t id = ++next_thread_id;
    return id;
}

void vyxrt_yield(void) {
#if defined(_WIN32)
    Sleep(0);
#else
    sched_yield();
#endif
}

typedef struct RecvWaiter {
    int64_t* resultSlot;
    volatile int done;
#if defined(_WIN32)
    CONDITION_VARIABLE cond;
#else
    pthread_cond_t cond;
#endif
    struct RecvWaiter* next;
} RecvWaiter;

typedef struct SendWaiter {
    int64_t value;
    volatile int done;
#if defined(_WIN32)
    CONDITION_VARIABLE cond;
#else
    pthread_cond_t cond;
#endif
    struct SendWaiter* next;
} SendWaiter;

typedef struct VyxChan {
    int64_t capacity;
    int64_t* buf;
    int64_t head;
    int64_t tail;
    int64_t count;
    int closed;
#if defined(_WIN32)
    CRITICAL_SECTION lock;
#else
    pthread_mutex_t lock;
#endif
    RecvWaiter* recvWaiters;
    SendWaiter* sendWaiters;
} VyxChan;

void* vyxrt_chan_new(int64_t capacity) {
    if (capacity < 0) capacity = 0;
    if (capacity > 1000000) capacity = 1000000;
    VyxChan* ch = (VyxChan*)calloc(1, sizeof(VyxChan));
    if (!ch) return NULL;
    ch->capacity = capacity;
    if (capacity > 0) {
        ch->buf = (int64_t*)malloc((size_t)capacity * sizeof(int64_t));
        if (!ch->buf) { free(ch); return NULL; }
    }
    ch->head = 0; ch->tail = 0; ch->count = 0;
    ch->closed = 0;
    ch->recvWaiters = NULL;
    ch->sendWaiters = NULL;
#if defined(_WIN32)
    InitializeCriticalSection(&ch->lock);
#else
    pthread_mutex_init(&ch->lock, NULL);
#endif
    return ch;
}

void vyxrt_chan_send(void* chan, int64_t value) {
    VyxChan* ch = (VyxChan*)chan;
    if (!ch) return;

#if defined(_WIN32)
    EnterCriticalSection(&ch->lock);
#else
    pthread_mutex_lock(&ch->lock);
#endif

    for (;;) {
        if (ch->closed) break;

        if (ch->recvWaiters) {
            RecvWaiter* rw = ch->recvWaiters;
            ch->recvWaiters = rw->next;
            *(rw->resultSlot) = value;
            rw->done = 1;
#if defined(_WIN32)
            WakeConditionVariable(&rw->cond);
#else
            pthread_cond_signal(&rw->cond);
#endif
            break;
        }

        if (ch->capacity > 0 && ch->count < ch->capacity) {
            ch->buf[ch->tail] = value;
            ch->tail = (ch->tail + 1) % ch->capacity;
            ch->count++;
            break;
        }

        if (ch->capacity == 0 || ch->count == ch->capacity) {
            SendWaiter sw;
            sw.value = value;
            sw.done = 0;
#if defined(_WIN32)
            InitializeConditionVariable(&sw.cond);
#else
            pthread_cond_init(&sw.cond, NULL);
#endif
            sw.next = ch->sendWaiters;
            ch->sendWaiters = &sw;

#if defined(_WIN32)
            SleepConditionVariableCS(&sw.cond, &ch->lock, INFINITE);
#else
            pthread_cond_wait(&sw.cond, &ch->lock);
#endif
            SendWaiter** pp = &ch->sendWaiters;
            while (*pp) {
                if (*pp == &sw) { *pp = sw.next; break; }
                pp = &(*pp)->next;
            }
#if defined(_WIN32)
#else
            pthread_cond_destroy(&sw.cond);
#endif
            continue;
        }
        break;
    }

#if defined(_WIN32)
    LeaveCriticalSection(&ch->lock);
#else
    pthread_mutex_unlock(&ch->lock);
#endif
}

int64_t vyxrt_chan_recv(void* chan) {
    VyxChan* ch = (VyxChan*)chan;
    if (!ch) return VYX_NIL_INT;

#if defined(_WIN32)
    EnterCriticalSection(&ch->lock);
#else
    pthread_mutex_lock(&ch->lock);
#endif

    int64_t result = VYX_NIL_INT;
    for (;;) {
        if (ch->count > 0) {
            result = ch->buf[ch->head];
            ch->head = (ch->head + 1) % ch->capacity;
            ch->count--;
            if (ch->sendWaiters) {
                SendWaiter* sw = ch->sendWaiters;
                ch->sendWaiters = sw->next;
                if (ch->capacity > 0 && ch->count < ch->capacity) {
                    ch->buf[ch->tail] = sw->value;
                    ch->tail = (ch->tail + 1) % ch->capacity;
                    ch->count++;
                    sw->done = 1;
#if defined(_WIN32)
                    WakeConditionVariable(&sw->cond);
#else
                    pthread_cond_signal(&sw->cond);
#endif
                } else if (ch->capacity == 0) {
                    /* rendezvous: hand directly to a future receiver not possible here;
                       instead treat sender's value as delivered to this recv? Already got buffered value.
                       Just unblock sender. */
                    sw->done = 1;
#if defined(_WIN32)
                    WakeConditionVariable(&sw->cond);
#else
                    pthread_cond_signal(&sw->cond);
#endif
                }
            }
            break;
        }

        if (ch->sendWaiters) {
            SendWaiter* sw = ch->sendWaiters;
            ch->sendWaiters = sw->next;
            result = sw->value;
            sw->done = 1;
#if defined(_WIN32)
            WakeConditionVariable(&sw->cond);
#else
            pthread_cond_signal(&sw->cond);
#endif
            break;
        }

        if (ch->closed) {
            result = VYX_NIL_INT;
            break;
        }

        int64_t slot = VYX_NIL_INT;
        RecvWaiter rw;
        rw.resultSlot = &slot;
        rw.done = 0;
#if defined(_WIN32)
        InitializeConditionVariable(&rw.cond);
#else
        pthread_cond_init(&rw.cond, NULL);
#endif
        rw.next = ch->recvWaiters;
        ch->recvWaiters = &rw;

#if defined(_WIN32)
        SleepConditionVariableCS(&rw.cond, &ch->lock, INFINITE);
#else
        pthread_cond_wait(&rw.cond, &ch->lock);
#endif

        RecvWaiter** pp = &ch->recvWaiters;
        while (*pp) {
            if (*pp == &rw) { *pp = rw.next; break; }
            pp = &(*pp)->next;
        }
#if defined(_WIN32)
#else
        pthread_cond_destroy(&rw.cond);
#endif

        if (rw.done) {
            result = slot;
            break;
        }
    }

#if defined(_WIN32)
    LeaveCriticalSection(&ch->lock);
#else
    pthread_mutex_unlock(&ch->lock);
#endif

    return result;
}

void vyxrt_chan_close(void* chan) {
    VyxChan* ch = (VyxChan*)chan;
    if (!ch) return;

#if defined(_WIN32)
    EnterCriticalSection(&ch->lock);
#else
    pthread_mutex_lock(&ch->lock);
#endif

    ch->closed = 1;

    while (ch->recvWaiters) {
        RecvWaiter* rw = ch->recvWaiters;
        ch->recvWaiters = rw->next;
        *(rw->resultSlot) = VYX_NIL_INT;
        rw->done = 1;
#if defined(_WIN32)
        WakeConditionVariable(&rw->cond);
#else
        pthread_cond_signal(&rw->cond);
#endif
    }

    while (ch->sendWaiters) {
        SendWaiter* sw = ch->sendWaiters;
        ch->sendWaiters = sw->next;
        sw->done = 1;
#if defined(_WIN32)
        WakeConditionVariable(&sw->cond);
#else
        pthread_cond_signal(&sw->cond);
#endif
    }

#if defined(_WIN32)
    LeaveCriticalSection(&ch->lock);
#else
    pthread_mutex_unlock(&ch->lock);
#endif
}
