#include "vyx/gc.h"

#include <cstdint>
#include <new>
#include <utility>
#include <vector>

namespace {

struct GCObject {
    VyxGCType type = VYX_GC_TYPE_NONE;
    bool marked = false;
    std::vector<std::byte> payload;
    VyxGCFinalizer finalizer = nullptr;
};

struct GCImpl {
    std::vector<GCObject> objects;   /* handle = index + 1 (0 = null) */
    std::vector<std::size_t> free;   /* reusable slot indices */
    VyxGCFinalizer finalizers[256] = {};
    size_t allocated_bytes = 0;      /* live + dead, pre-sweep */
    size_t reserved_bytes = 0;       /* capacity booked by vector */
};

}  // namespace

extern "C" {

VyxGC* vyx_gc_create(void) {
    return reinterpret_cast<VyxGC*>(new GCImpl());
}

void vyx_gc_destroy(VyxGC* gc) {
    delete reinterpret_cast<GCImpl*>(gc);
}

void vyx_gc_set_finalizer(VyxGC* gc, VyxGCType type, VyxGCFinalizer fn) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (type < 256) impl->finalizers[type] = fn;
}

VyxGCHandle vyx_gc_alloc(VyxGC* gc, VyxGCType type, size_t byte_size) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    GCObject obj;
    obj.type = type;
    obj.payload.resize(byte_size);

    std::size_t idx;
    if (!impl->free.empty()) {
        idx = impl->free.back();
        impl->free.pop_back();
        impl->objects[idx] = std::move(obj);
    } else {
        idx = impl->objects.size();
        impl->objects.push_back(std::move(obj));
    }
    impl->allocated_bytes += byte_size + sizeof(GCObject);
    impl->reserved_bytes = impl->objects.capacity() * (sizeof(GCObject) + sizeof(std::byte*) * 2);
    return static_cast<VyxGCHandle>(idx + 1);  /* 1-based */
}

void vyx_gc_release(VyxGC* gc, VyxGCHandle handle) {
    /* Explicit release is optional; the collector reclaims unreachable
       objects on its own.  This is a no-op kept for API symmetry. */
    (void)gc;
    (void)handle;
}

void* vyx_gc_payload(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (handle == VYX_GC_HANDLE_NULL ||
        handle > static_cast<VyxGCHandle>(impl->objects.size()))
        return nullptr;
    GCObject& obj = impl->objects[static_cast<std::size_t>(handle) - 1];
    if (obj.type == VYX_GC_TYPE_NONE) return nullptr;
    return obj.payload.data();
}

VyxGCType vyx_gc_type(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (handle == VYX_GC_HANDLE_NULL ||
        handle > static_cast<VyxGCHandle>(impl->objects.size()))
        return VYX_GC_TYPE_NONE;
    return impl->objects[static_cast<std::size_t>(handle) - 1].type;
}

size_t vyx_gc_size(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (handle == VYX_GC_HANDLE_NULL ||
        handle > static_cast<VyxGCHandle>(impl->objects.size()))
        return 0;
    return impl->objects[static_cast<std::size_t>(handle) - 1].payload.size();
}

int vyx_gc_is_valid(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (handle == VYX_GC_HANDLE_NULL ||
        handle > static_cast<VyxGCHandle>(impl->objects.size()))
        return 0;
    return impl->objects[static_cast<std::size_t>(handle) - 1].type != VYX_GC_TYPE_NONE
               ? 1
               : 0;
}

/* Returns 1 if the object was newly marked, 0 if already marked or
   invalid.  Cycles terminate because re-marked objects are skipped. */
int vyx_gc_mark(VyxGC* gc, VyxGCHandle handle) {
    if (handle == VYX_GC_HANDLE_NULL) return 0;
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (handle > static_cast<VyxGCHandle>(impl->objects.size())) return 0;
    GCObject& obj = impl->objects[static_cast<std::size_t>(handle) - 1];
    if (obj.type == VYX_GC_TYPE_NONE || obj.marked) return 0;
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
        if (obj.type != VYX_GC_TYPE_NONE && obj.finalizer) {
            obj.finalizer(obj.payload.data(), obj.payload.size());
        }
        freed_bytes += obj.payload.size() + sizeof(GCObject);
        obj.type = VYX_GC_TYPE_NONE;
        obj.finalizer = nullptr;
        obj.payload.clear();
        obj.payload.shrink_to_fit();
        impl->free.push_back(i);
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
