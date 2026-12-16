#include "vyx/gc.h"

#include <cstdint>
#include <new>
#include <utility>
#include <vector>

namespace {

struct GCObject {
    VyxGCType type = VYX_GC_TYPE_NONE;
    std::uint32_t generation = 1;   /* 0 => null handle; bumped on reclaim */
    bool marked = false;
    std::vector<std::byte> payload;
    VyxGCFinalizer finalizer = nullptr;
};

struct GCImpl {
    std::vector<GCObject> objects;   /* handle = (slot+1) | (generation << 22) */
    std::vector<std::size_t> free;   /* reusable slot indices */
    VyxGCFinalizer finalizers[256] = {};
    size_t allocated_bytes = 0;      /* live + dead, pre-sweep */
    size_t reserved_bytes = 0;       /* capacity booked by vector */
};

constexpr std::uint32_t kSlotMask = 0x003FFFFFu;   /* bits 0..21: slot index + 1 */
constexpr std::uint32_t kGenMask  = 0x000003FFu;   /* bits 22..31: generation */
constexpr int kGenShift = 22;

/* Bump a generation, keeping it in 1..1023 (0 is reserved for null). */
inline std::uint32_t nextGeneration(std::uint32_t gen) {
    gen = (gen + 1) & kGenMask;
    return gen == 0 ? 1u : gen;
}

/* Split a handle into (slot index, generation). False for null/malformed. */
bool decodeHandle(VyxGCHandle handle, std::size_t& outIdx, std::uint32_t& outGen) {
    const std::uint32_t slotPart = handle & kSlotMask;   /* idx + 1 */
    const std::uint32_t genPart  = (handle >> kGenShift) & kGenMask;
    if (slotPart == 0 || genPart == 0) return false;
    outIdx = static_cast<std::size_t>(slotPart - 1);
    outGen = genPart;
    return true;
}

bool slotLive(const GCImpl& impl, std::size_t idx, std::uint32_t gen) {
    return idx < impl.objects.size()
        && impl.objects[idx].type != VYX_GC_TYPE_NONE
        && impl.objects[idx].generation == gen;
}

}  // namespace

extern "C" {

VyxGC* vyx_gc_create(void) {
    return reinterpret_cast<VyxGC*>(new GCImpl());
}

void vyx_gc_destroy(VyxGC* gc) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    for (auto& obj : impl->objects) {
        if (obj.type != VYX_GC_TYPE_NONE && obj.finalizer) {
            obj.finalizer(obj.payload.data(), obj.payload.size());
        }
    }
    delete impl;
}

void vyx_gc_set_finalizer(VyxGC* gc, VyxGCType type, VyxGCFinalizer fn) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (type < 256) impl->finalizers[type] = fn;
}

VyxGCHandle vyx_gc_alloc(VyxGC* gc, VyxGCType type, size_t byte_size) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    GCObject obj;
    obj.type = type;
    obj.generation = 1;
    obj.payload.resize(byte_size);
    obj.finalizer = impl->finalizers[type];

    std::size_t idx;
    if (!impl->free.empty()) {
        idx = impl->free.back();
        impl->free.pop_back();
        obj.generation = nextGeneration(impl->objects[idx].generation);
        impl->objects[idx] = std::move(obj);
    } else {
        idx = impl->objects.size();
        impl->objects.push_back(std::move(obj));
    }
    impl->allocated_bytes += byte_size;
    impl->reserved_bytes = impl->objects.capacity() * (sizeof(GCObject) + sizeof(std::byte*) * 2);
    const std::uint32_t handle =
        static_cast<std::uint32_t>((idx + 1) & kSlotMask) |
        (obj.generation << kGenShift);
    return static_cast<VyxGCHandle>(handle);
}

void vyx_gc_release(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    std::size_t idx = 0;
    std::uint32_t gen = 0;
    if (!decodeHandle(handle, idx, gen)) return;
    if (!slotLive(*impl, idx, gen)) return;  /* already dead or stale */

    GCObject& obj = impl->objects[idx];
    if (obj.finalizer) {
        obj.finalizer(obj.payload.data(), obj.payload.size());
    }
    impl->allocated_bytes -= obj.payload.size();
    obj.type = VYX_GC_TYPE_NONE;
    obj.finalizer = nullptr;
    obj.payload.clear();
    obj.payload.shrink_to_fit();
    obj.generation = nextGeneration(obj.generation);  /* invalidate stale copies */
    impl->free.push_back(idx);
}

void* vyx_gc_payload(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    std::size_t idx = 0;
    std::uint32_t gen = 0;
    if (!decodeHandle(handle, idx, gen) || !slotLive(*impl, idx, gen))
        return nullptr;
    return impl->objects[idx].payload.data();
}

VyxGCType vyx_gc_type(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    std::size_t idx = 0;
    std::uint32_t gen = 0;
    if (!decodeHandle(handle, idx, gen) || !slotLive(*impl, idx, gen))
        return VYX_GC_TYPE_NONE;
    return impl->objects[idx].type;
}

size_t vyx_gc_size(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    std::size_t idx = 0;
    std::uint32_t gen = 0;
    if (!decodeHandle(handle, idx, gen) || !slotLive(*impl, idx, gen))
        return 0;
    return impl->objects[idx].payload.size();
}

int vyx_gc_is_valid(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    std::size_t idx = 0;
    std::uint32_t gen = 0;
    if (!decodeHandle(handle, idx, gen)) return 0;
    return slotLive(*impl, idx, gen) ? 1 : 0;
}

/* Returns 1 if the object was newly marked, 0 if already marked or
   invalid.  Cycles terminate because re-marked objects are skipped. */
int vyx_gc_mark(VyxGC* gc, VyxGCHandle handle) {
    if (handle == VYX_GC_HANDLE_NULL) return 0;
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    std::size_t idx = 0;
    std::uint32_t gen = 0;
    if (!decodeHandle(handle, idx, gen) || !slotLive(*impl, idx, gen))
        return 0;
    GCObject& obj = impl->objects[idx];
    if (obj.marked) return 0;
    obj.marked = true;
    return 1;
}

void vyx_gc_collect(VyxGC* gc) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);

    size_t freed_bytes = 0;
    for (std::size_t i = 0; i < impl->objects.size(); ++i) {
        GCObject& obj = impl->objects[i];
        if (obj.marked) {
            obj.marked = false;  /* reset for next cycle; object stays alive */
            continue;
        }
        if (obj.type != VYX_GC_TYPE_NONE) {
            if (obj.finalizer) {
                obj.finalizer(obj.payload.data(), obj.payload.size());
            }
            freed_bytes += obj.payload.size();
            obj.type = VYX_GC_TYPE_NONE;
            obj.finalizer = nullptr;
            obj.payload.clear();
            obj.payload.shrink_to_fit();
            obj.generation = nextGeneration(obj.generation);  /* invalidate stale handles */
            impl->free.push_back(i);
        }
    }
    impl->allocated_bytes -= freed_bytes;
}

size_t vyx_gc_allocated(const VyxGC* gc) {
    auto* impl = reinterpret_cast<const GCImpl*>(gc);
    return impl->allocated_bytes;
}

size_t vyx_gc_reserved(const VyxGC* gc) {
    auto* impl = reinterpret_cast<const GCImpl*>(gc);
    return impl->reserved_bytes;
}

size_t vyx_gc_count(const VyxGC* gc) {
    auto* impl = reinterpret_cast<const GCImpl*>(gc);
    size_t live = 0;
    for (const auto& obj : impl->objects)
        if (obj.type != VYX_GC_TYPE_NONE) ++live;
    return live;
}

size_t vyx_gc_capacity(const VyxGC* gc) {
    auto* impl = reinterpret_cast<const GCImpl*>(gc);
    return impl->objects.size();
}

}  // extern "C"
