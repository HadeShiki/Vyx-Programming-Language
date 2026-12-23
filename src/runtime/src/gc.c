#include "vyx/gc.h"
#include "gc_layout.generated.h"

#include <stdlib.h>
#include <string.h>

#if defined(VYX_X86_64_ASM)
extern void* vyx_build_freelist(void* chunk, size_t block_size, size_t count);
#endif

typedef struct FreeBlock {
    struct FreeBlock* next;
} FreeBlock;

typedef union SlotData {
    void* payload;
    size_t next_free;
} SlotData;

typedef struct Slot {
    SlotData data;
    VyxGCFinalizer finalizer;
    uint32_t meta;
    uint32_t size;
} Slot;

typedef char slot_size_check[(sizeof(Slot) == 24) ? 1 : -1];

typedef struct GCImpl {
    Slot* slots;
    size_t slot_count;
    size_t slot_capacity;
    FreeBlock* class_free[kClassCount];
    void** chunks;
    size_t chunk_count;
    size_t chunk_capacity;
    VyxGCFinalizer finalizers[256];
    size_t free_head;
    size_t allocated_bytes;
    size_t reserved_bytes;
    size_t live_count;
    int gc_disabled;
    VyxGCMode mode;
    VyxGCHandle* roots;
    size_t root_count;
    size_t root_capacity;
    void** raw_allocs;
    size_t raw_count;
    size_t raw_capacity;
} GCImpl;

static const uint32_t kSlotMask = 0x003FFFFFu;
static const uint32_t kGenMask = 0x000003FFu;
static const int kGenShift = 22;
static const uint32_t kTypeShift = 10;
static const uint32_t kTypeMask = 0xFu;
static const uint32_t kClassShift = 14;
static const uint32_t kClassMask = 0x1Fu;
static const uint32_t kMarkedBit = 1u << 19;

static uint32_t generation_of(const Slot* slot) {
    return slot->meta & kGenMask;
}

static VyxGCType type_of(const Slot* slot) {
    return (VyxGCType)((slot->meta >> kTypeShift) & kTypeMask);
}

static uint8_t class_of(const Slot* slot) {
    return (uint8_t)((slot->meta >> kClassShift) & kClassMask);
}

static int marked_of(const Slot* slot) {
    return (slot->meta & kMarkedBit) != 0;
}

static void set_generation(Slot* slot, uint32_t generation) {
    slot->meta = (slot->meta & ~kGenMask) | (generation & kGenMask);
}

static void set_type(Slot* slot, VyxGCType type) {
    slot->meta = (slot->meta & ~(kTypeMask << kTypeShift)) |
                 (((uint32_t)type & kTypeMask) << kTypeShift);
}

static void set_class(Slot* slot, uint8_t size_class) {
    slot->meta = (slot->meta & ~(kClassMask << kClassShift)) |
                 (((uint32_t)size_class & kClassMask) << kClassShift);
}

static void set_marked(Slot* slot, int marked) {
    if (marked) slot->meta |= kMarkedBit;
    else slot->meta &= ~kMarkedBit;
}

static uint32_t next_generation(uint32_t gen) {
    gen = (gen + 1) & kGenMask;
    return gen == 0 ? 1u : gen;
}

static int decode_handle(VyxGCHandle handle, size_t* out_idx, uint32_t* out_gen) {
    const uint32_t slot_part = handle & kSlotMask;
    const uint32_t gen_part = (handle >> kGenShift) & kGenMask;
    if (slot_part == 0 || gen_part == 0) return 0;
    *out_idx = (size_t)(slot_part - 1);
    *out_gen = gen_part;
    return 1;
}

static int raw_alloc_track(GCImpl* impl, void* ptr);
static int raw_alloc_untrack(GCImpl* impl, void* ptr);

static Slot* live_slot(GCImpl* impl, VyxGCHandle handle) {
    size_t idx = 0;
    uint32_t gen = 0;
    if (!decode_handle(handle, &idx, &gen) || idx >= impl->slot_count) return NULL;
    Slot* slot = &impl->slots[idx];
    if (type_of(slot) == VYX_GC_TYPE_NONE || generation_of(slot) != gen) return NULL;
    return slot;
}

static uint8_t size_class_for(size_t byte_size) {
    if (byte_size > kMaxSmallSize) return kLargeClass;
    return kSizeClassLookup[byte_size];
}

static FreeBlock* build_freelist(unsigned char* chunk, size_t block_size, size_t count) {
#if defined(VYX_X86_64_ASM)
    return (FreeBlock*)vyx_build_freelist(chunk, block_size, count);
#else
    FreeBlock* head = NULL;
    for (size_t i = 0; i < count; ++i) {
        FreeBlock* block = (FreeBlock*)(chunk + i * block_size);
        block->next = head;
        head = block;
    }
    return head;
#endif
}

static int push_chunk(GCImpl* impl, void* chunk) {
    if (impl->chunk_count == impl->chunk_capacity) {
        size_t capacity = impl->chunk_capacity ? impl->chunk_capacity * 2 : 8;
        void** grown = (void**)realloc(impl->chunks, capacity * sizeof(void*));
        if (!grown) return 0;
        impl->chunks = grown;
        impl->chunk_capacity = capacity;
    }
    impl->chunks[impl->chunk_count++] = chunk;
    return 1;
}

static void* allocate_payload(GCImpl* impl, uint8_t size_class, size_t byte_size) {
    if (size_class == kLargeClass) {
        void* payload = malloc(byte_size == 0 ? 1 : byte_size);
        if (!payload) return NULL;
        impl->reserved_bytes += byte_size;
        return payload;
    }
    FreeBlock* head = impl->class_free[size_class];
    if (!head) {
        unsigned char* chunk = (unsigned char*)malloc(kChunkSize);
        if (!chunk) return NULL;
        if (!push_chunk(impl, chunk)) {
            free(chunk);
            return NULL;
        }
        impl->reserved_bytes += kChunkSize;
        head = build_freelist(chunk, kBlockSizes[size_class], kChunkSize / kBlockSizes[size_class]);
    }
    FreeBlock* block = head;
    impl->class_free[size_class] = head->next;
    return block;
}

static void release_payload(GCImpl* impl, Slot* slot) {
    void* payload = slot->data.payload;
    if (!payload) return;
    if (class_of(slot) == kLargeClass) {
        impl->reserved_bytes -= slot->size;
        free(payload);
    } else {
        FreeBlock* block = (FreeBlock*)payload;
        const uint8_t size_class = class_of(slot);
        block->next = impl->class_free[size_class];
        impl->class_free[size_class] = block;
    }
    slot->data.payload = NULL;
}

static void clear_slot(GCImpl* impl, Slot* slot) {
    impl->allocated_bytes -= slot->size;
    --impl->live_count;
    set_generation(slot, next_generation(generation_of(slot)));
    set_type(slot, VYX_GC_TYPE_NONE);
    set_class(slot, 0);
    set_marked(slot, 0);
    slot->finalizer = NULL;
    slot->size = 0;
    slot->data.payload = NULL;
}

static void push_free_slot(GCImpl* impl, size_t idx) {
    impl->slots[idx].data.next_free = impl->free_head;
    impl->free_head = idx + 1;
}

static int grow_slots(GCImpl* impl) {
    size_t capacity = impl->slot_capacity ? impl->slot_capacity * 2 : 64;
    Slot* grown = (Slot*)realloc(impl->slots, capacity * sizeof(Slot));
    if (!grown) return 0;
    memset(grown + impl->slot_capacity, 0, (capacity - impl->slot_capacity) * sizeof(Slot));
    impl->slots = grown;
    impl->slot_capacity = capacity;
    return 1;
}

static size_t pop_free_slot(GCImpl* impl) {
    if (impl->free_head == 0) {
        if (impl->slot_count == impl->slot_capacity) {
            if (!grow_slots(impl)) return (size_t)-1;
        }
        size_t idx = impl->slot_count++;
        memset(&impl->slots[idx], 0, sizeof(Slot));
        return idx;
    }
    const size_t idx = impl->free_head - 1;
    impl->free_head = impl->slots[idx].data.next_free;
    return idx;
}

VyxGC* vyx_gc_create(void) {
    return vyx_gc_create_with_mode(VYX_GC_MODE_TRACING);
}

VyxGC* vyx_gc_create_with_mode(VyxGCMode mode) {
    GCImpl* impl = (GCImpl*)calloc(1, sizeof(GCImpl));
    if (!impl) return NULL;
    impl->mode = mode;
    return (VyxGC*)impl;
}

static VyxGC* g_default_gc = NULL;

VyxGC* vyx_gc_default(void) {
    if (!g_default_gc) g_default_gc = vyx_gc_create();
    return g_default_gc;
}

int vyx_gc_unlock_default(void) {
    return vyx_gc_unlock(vyx_gc_default());
}

int vyx_gc_lock_default(void) {
    return vyx_gc_lock(vyx_gc_default());
}

int vyx_gc_is_unlocked_default(void) {
    return vyx_gc_is_unlocked(vyx_gc_default());
}

void vyx_gc_collect_default(void) {
    vyx_gc_collect(vyx_gc_default());
}

void vyx_gc_collect_force_default(void) {
    vyx_gc_collect_force(vyx_gc_default());
}

int vyx_gc_verify_default(void) {
    return vyx_gc_verify(vyx_gc_default());
}

void* vyx_gc_alloc_raw_default(size_t byte_size) {
    return vyx_gc_alloc_raw(vyx_gc_default(), byte_size);
}

void vyx_gc_free_raw_default(void* ptr) {
    vyx_gc_free_raw(vyx_gc_default(), ptr);
}

void vyx_gc_destroy(VyxGC* gc) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return;
    for (size_t i = 0; i < impl->slot_count; ++i) {
        Slot* slot = &impl->slots[i];
        if (type_of(slot) == VYX_GC_TYPE_NONE) continue;
        if (slot->finalizer) slot->finalizer(slot->data.payload, slot->size);
        if (class_of(slot) == kLargeClass) free(slot->data.payload);
    }
    for (size_t i = 0; i < impl->chunk_count; ++i) free(impl->chunks[i]);
    free(impl->chunks);
    free(impl->slots);
    free(impl->roots);
    for (size_t i = 0; i < impl->raw_count; ++i) free(impl->raw_allocs[i]);
    free(impl->raw_allocs);
    free(impl);
}

void vyx_gc_set_finalizer(VyxGC* gc, VyxGCType type, VyxGCFinalizer fn) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return;
    if ((uint32_t)type < 256) impl->finalizers[type] = fn;
}

VyxGCHandle vyx_gc_alloc(VyxGC* gc, VyxGCType type, size_t byte_size) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl || type == VYX_GC_TYPE_NONE || byte_size > 0xFFFFFFFFu ||
        (uint32_t)type > kTypeMask) {
        return VYX_GC_HANDLE_NULL;
    }
    const uint8_t size_class = size_class_for(byte_size);
    void* payload = allocate_payload(impl, size_class, byte_size);
    if (!payload) return VYX_GC_HANDLE_NULL;
    const size_t idx = pop_free_slot(impl);
    if (idx == (size_t)-1) {
        if (size_class == kLargeClass) free(payload);
        return VYX_GC_HANDLE_NULL;
    }
    Slot* slot = &impl->slots[idx];
    set_generation(slot, next_generation(generation_of(slot)));
    set_type(slot, type);
    set_class(slot, size_class);
    set_marked(slot, 0);
    slot->size = (uint32_t)byte_size;
    slot->data.payload = payload;
    slot->finalizer = impl->finalizers[type];
    impl->allocated_bytes += byte_size;
    ++impl->live_count;
    const uint32_t handle = (uint32_t)((idx + 1) & kSlotMask) |
                            (generation_of(slot) << kGenShift);
    return (VyxGCHandle)handle;
}

void vyx_gc_release(VyxGC* gc, VyxGCHandle handle) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return;
    Slot* slot = live_slot(impl, handle);
    if (!slot) return;
    if (slot->finalizer) slot->finalizer(slot->data.payload, slot->size);
    release_payload(impl, slot);
    clear_slot(impl, slot);
    push_free_slot(impl, (size_t)(slot - impl->slots));
}

void* vyx_gc_payload(VyxGC* gc, VyxGCHandle handle) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return NULL;
    Slot* slot = live_slot(impl, handle);
    return slot ? slot->data.payload : NULL;
}

VyxGCType vyx_gc_type(VyxGC* gc, VyxGCHandle handle) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return VYX_GC_TYPE_NONE;
    Slot* slot = live_slot(impl, handle);
    return slot ? type_of(slot) : VYX_GC_TYPE_NONE;
}

size_t vyx_gc_size(VyxGC* gc, VyxGCHandle handle) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return 0;
    Slot* slot = live_slot(impl, handle);
    return slot ? slot->size : 0;
}

int vyx_gc_is_valid(VyxGC* gc, VyxGCHandle handle) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return 0;
    return live_slot(impl, handle) ? 1 : 0;
}

int vyx_gc_mark(VyxGC* gc, VyxGCHandle handle) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return 0;
    Slot* slot = live_slot(impl, handle);
    if (!slot || marked_of(slot)) return 0;
    set_marked(slot, 1);
    return 1;
}

void vyx_gc_collect(VyxGC* gc) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return;
    if (impl->mode == VYX_GC_MODE_MANUAL) return;
    if (impl->gc_disabled) return;
    for (size_t i = 0; i < impl->root_count; ++i) {
        vyx_gc_mark(gc, impl->roots[i]);
    }
    for (size_t i = 0; i < impl->slot_count; ++i) {
        Slot* slot = &impl->slots[i];
        if (type_of(slot) == VYX_GC_TYPE_NONE) continue;
        if (marked_of(slot)) {
            set_marked(slot, 0);
            continue;
        }
        if (slot->finalizer) slot->finalizer(slot->data.payload, slot->size);
        release_payload(impl, slot);
        clear_slot(impl, slot);
        push_free_slot(impl, i);
    }
}

int vyx_gc_unlock(VyxGC* gc) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return 0;
    int was_locked = !impl->gc_disabled;
    impl->gc_disabled = 1;
    return was_locked;
}

int vyx_gc_lock(VyxGC* gc) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return 0;
    int was_unlocked = impl->gc_disabled;
    impl->gc_disabled = 0;
    return was_unlocked;
}

int vyx_gc_is_unlocked(const VyxGC* gc) {
    const GCImpl* impl = (const GCImpl*)gc;
    return impl ? impl->gc_disabled : 0;
}

static int raw_alloc_track(GCImpl* impl, void* ptr) {
    if (impl->raw_count == impl->raw_capacity) {
        size_t capacity = impl->raw_capacity ? impl->raw_capacity * 2 : 16;
        void** grown = (void**)realloc(impl->raw_allocs, capacity * sizeof(void*));
        if (!grown) return 0;
        impl->raw_allocs = grown;
        impl->raw_capacity = capacity;
    }
    impl->raw_allocs[impl->raw_count++] = ptr;
    return 1;
}

static int raw_alloc_untrack(GCImpl* impl, void* ptr) {
    for (size_t i = 0; i < impl->raw_count; ++i) {
        if (impl->raw_allocs[i] == ptr) {
            impl->raw_allocs[i] = impl->raw_allocs[--impl->raw_count];
            return 1;
        }
    }
    return 0;
}

void* vyx_gc_alloc_raw(VyxGC* gc, size_t byte_size) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return NULL;
    void* payload = malloc(byte_size == 0 ? 1 : byte_size);
    if (!payload) return NULL;
    if (!raw_alloc_track(impl, payload)) {
        free(payload);
        return NULL;
    }
    impl->reserved_bytes += byte_size;
    return payload;
}

void vyx_gc_free_raw(VyxGC* gc, void* ptr) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl || !ptr) return;
    if (raw_alloc_untrack(impl, ptr)) {
        free(ptr);
    }
}

void vyx_gc_collect_force(VyxGC* gc) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return;
    if (impl->mode == VYX_GC_MODE_MANUAL) return;
    int was_disabled = impl->gc_disabled;
    impl->gc_disabled = 0;
    vyx_gc_collect(gc);
    impl->gc_disabled = was_disabled;
}

int vyx_gc_verify(const VyxGC* gc) {
    const GCImpl* impl = (const GCImpl*)gc;
    if (!impl) return 0;
    for (size_t i = 0; i < impl->root_count; ++i) {
        VyxGCHandle h = impl->roots[i];
        size_t idx = 0;
        uint32_t gen = 0;
        if (!decode_handle(h, &idx, &gen)) return 0;
        if (idx >= impl->slot_count) return 0;
        const Slot* slot = &impl->slots[idx];
        if (type_of(slot) == VYX_GC_TYPE_NONE) return 0;
        if (generation_of(slot) != gen) return 0;
    }
    size_t head = impl->free_head;
    size_t seen = 0;
    while (head != 0) {
        if (seen++ > impl->slot_count) return 0;
        size_t idx = head - 1;
        if (idx >= impl->slot_count) return 0;
        head = impl->slots[idx].data.next_free;
    }
    return 1;
}

int vyx_gc_push_root(VyxGC* gc, VyxGCHandle handle) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return 0;
    if (impl->root_count == impl->root_capacity) {
        size_t capacity = impl->root_capacity ? impl->root_capacity * 2 : 64;
        VyxGCHandle* grown = (VyxGCHandle*)realloc(impl->roots, capacity * sizeof(VyxGCHandle));
        if (!grown) return 0;
        impl->roots = grown;
        impl->root_capacity = capacity;
    }
    impl->roots[impl->root_count++] = handle;
    return 1;
}

int vyx_gc_pop_root(VyxGC* gc, VyxGCHandle handle) {
    GCImpl* impl = (GCImpl*)gc;
    if (!impl) return 0;
    for (size_t i = 0; i < impl->root_count; ++i) {
        if (impl->roots[i] == handle) {
            impl->roots[i] = impl->roots[--impl->root_count];
            return 1;
        }
    }
    return 0;
}

size_t vyx_gc_allocated(const VyxGC* gc) {
    const GCImpl* impl = (const GCImpl*)gc;
    return impl ? impl->allocated_bytes : 0;
}

size_t vyx_gc_reserved(const VyxGC* gc) {
    const GCImpl* impl = (const GCImpl*)gc;
    return impl ? impl->reserved_bytes : 0;
}

size_t vyx_gc_count(const VyxGC* gc) {
    const GCImpl* impl = (const GCImpl*)gc;
    return impl ? impl->live_count : 0;
}

size_t vyx_gc_capacity(const VyxGC* gc) {
    const GCImpl* impl = (const GCImpl*)gc;
    return impl ? impl->slot_count : 0;
}

VyxGCMode vyx_gc_mode(const VyxGC* gc) {
    const GCImpl* impl = (const GCImpl*)gc;
    return impl ? impl->mode : VYX_GC_MODE_TRACING;
}
