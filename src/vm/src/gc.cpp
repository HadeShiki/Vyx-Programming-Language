#include "vyx/gc.h"

#include <cstdint>
#include <cstdlib>
#include <new>
#include <vector>

namespace {

constexpr std::size_t kChunkSize = 64 * 1024;
constexpr std::size_t kMinBlockSize = 16;
constexpr std::size_t kClassCount = 9;
constexpr std::uint8_t kLargeClass = static_cast<std::uint8_t>(kClassCount);

struct FreeBlock {
    FreeBlock* next = nullptr;
};

struct Slot {
    VyxGCType type = VYX_GC_TYPE_NONE;
    std::uint32_t generation = 1;
    bool marked = false;
    std::uint8_t sizeClass = 0;
    std::uint32_t size = 0;
    void* payload = nullptr;
    VyxGCFinalizer finalizer = nullptr;
};

struct GCImpl {
    std::vector<Slot> slots;
    std::vector<std::size_t> freeSlots;
    FreeBlock* classFree[kClassCount]{};
    std::vector<void*> chunks;
    VyxGCFinalizer finalizers[256]{};
    std::size_t allocated_bytes = 0;
    std::size_t reserved_bytes = 0;
    std::size_t live_count = 0;
};

constexpr std::uint32_t kSlotMask = 0x003FFFFFu;
constexpr std::uint32_t kGenMask = 0x000003FFu;
constexpr int kGenShift = 22;

inline std::uint32_t nextGeneration(std::uint32_t gen) {
    gen = (gen + 1) & kGenMask;
    return gen == 0 ? 1u : gen;
}

bool decodeHandle(VyxGCHandle handle, std::size_t& outIdx, std::uint32_t& outGen) {
    const std::uint32_t slotPart = handle & kSlotMask;
    const std::uint32_t genPart = (handle >> kGenShift) & kGenMask;
    if (slotPart == 0 || genPart == 0) return false;
    outIdx = static_cast<std::size_t>(slotPart - 1);
    outGen = genPart;
    return true;
}

Slot* liveSlot(GCImpl& impl, VyxGCHandle handle) {
    std::size_t idx = 0;
    std::uint32_t gen = 0;
    if (!decodeHandle(handle, idx, gen) || idx >= impl.slots.size()) return nullptr;
    Slot& slot = impl.slots[idx];
    if (slot.type == VYX_GC_TYPE_NONE || slot.generation != gen) return nullptr;
    return &slot;
}

std::uint8_t sizeClassFor(std::size_t byteSize) {
    std::size_t blockSize = kMinBlockSize;
    for (std::uint8_t index = 0; index < kClassCount; ++index) {
        if (byteSize <= blockSize) return index;
        blockSize <<= 1;
    }
    return kLargeClass;
}

void* allocatePayload(GCImpl& impl, std::uint8_t sizeClass, std::size_t byteSize) {
    if (sizeClass == kLargeClass) {
        void* payload = std::malloc(byteSize == 0 ? 1 : byteSize);
        if (!payload) return nullptr;
        impl.reserved_bytes += byteSize;
        return payload;
    }
    FreeBlock*& head = impl.classFree[sizeClass];
    if (!head) {
        auto* chunk = static_cast<unsigned char*>(::operator new(kChunkSize, std::nothrow));
        if (!chunk) return nullptr;
        impl.chunks.push_back(chunk);
        impl.reserved_bytes += kChunkSize;
        const std::size_t blockSize = kMinBlockSize << sizeClass;
        const std::size_t count = kChunkSize / blockSize;
        for (std::size_t i = 0; i < count; ++i) {
            auto* block = reinterpret_cast<FreeBlock*>(chunk + i * blockSize);
            block->next = head;
            head = block;
        }
    }
    FreeBlock* block = head;
    head = head->next;
    return block;
}

void releasePayload(GCImpl& impl, Slot& slot) {
    if (!slot.payload) return;
    if (slot.sizeClass == kLargeClass) {
        impl.reserved_bytes -= slot.size;
        std::free(slot.payload);
    } else {
        auto* block = static_cast<FreeBlock*>(slot.payload);
        block->next = impl.classFree[slot.sizeClass];
        impl.classFree[slot.sizeClass] = block;
    }
    slot.payload = nullptr;
}

void clearSlot(GCImpl& impl, Slot& slot) {
    impl.allocated_bytes -= slot.size;
    --impl.live_count;
    slot.type = VYX_GC_TYPE_NONE;
    slot.finalizer = nullptr;
    slot.generation = nextGeneration(slot.generation);
    slot.size = 0;
    slot.marked = false;
}

}

extern "C" {

VyxGC* vyx_gc_create(void) {
    return reinterpret_cast<VyxGC*>(new (std::nothrow) GCImpl());
}

void vyx_gc_destroy(VyxGC* gc) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return;
    for (Slot& slot : impl->slots) {
        if (slot.type == VYX_GC_TYPE_NONE) continue;
        if (slot.finalizer) slot.finalizer(slot.payload, slot.size);
        if (slot.sizeClass == kLargeClass) std::free(slot.payload);
    }
    for (void* chunk : impl->chunks) ::operator delete(chunk);
    delete impl;
}

void vyx_gc_set_finalizer(VyxGC* gc, VyxGCType type, VyxGCFinalizer fn) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (type < 256) impl->finalizers[type] = fn;
}

VyxGCHandle vyx_gc_alloc(VyxGC* gc, VyxGCType type, size_t byte_size) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl || type == VYX_GC_TYPE_NONE || byte_size > 0xFFFFFFFFu) return VYX_GC_HANDLE_NULL;

    const std::uint8_t sizeClass = sizeClassFor(byte_size);
    void* payload = allocatePayload(*impl, sizeClass, byte_size);
    if (!payload) return VYX_GC_HANDLE_NULL;

    std::size_t idx = 0;
    if (!impl->freeSlots.empty()) {
        idx = impl->freeSlots.back();
        impl->freeSlots.pop_back();
    } else {
        idx = impl->slots.size();
        impl->slots.emplace_back();
    }
    Slot& slot = impl->slots[idx];
    slot.type = type;
    slot.generation = nextGeneration(slot.generation);
    slot.marked = false;
    slot.sizeClass = sizeClass;
    slot.size = static_cast<std::uint32_t>(byte_size);
    slot.payload = payload;
    slot.finalizer = impl->finalizers[type];
    impl->allocated_bytes += byte_size;
    ++impl->live_count;

    const std::uint32_t handle =
        static_cast<std::uint32_t>((idx + 1) & kSlotMask) |
        (slot.generation << kGenShift);
    return static_cast<VyxGCHandle>(handle);
}

void vyx_gc_release(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return;
    Slot* slot = liveSlot(*impl, handle);
    if (!slot) return;
    if (slot->finalizer) slot->finalizer(slot->payload, slot->size);
    releasePayload(*impl, *slot);
    clearSlot(*impl, *slot);
    impl->freeSlots.push_back(static_cast<std::size_t>(slot - impl->slots.data()));
}

void* vyx_gc_payload(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return nullptr;
    Slot* slot = liveSlot(*impl, handle);
    return slot ? slot->payload : nullptr;
}

VyxGCType vyx_gc_type(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return VYX_GC_TYPE_NONE;
    Slot* slot = liveSlot(*impl, handle);
    return slot ? slot->type : VYX_GC_TYPE_NONE;
}

size_t vyx_gc_size(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return 0;
    Slot* slot = liveSlot(*impl, handle);
    return slot ? slot->size : 0;
}

int vyx_gc_is_valid(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return 0;
    return liveSlot(*impl, handle) ? 1 : 0;
}

int vyx_gc_mark(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return 0;
    Slot* slot = liveSlot(*impl, handle);
    if (!slot || slot->marked) return 0;
    slot->marked = true;
    return 1;
}

void vyx_gc_collect(VyxGC* gc) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return;
    for (std::size_t i = 0; i < impl->slots.size(); ++i) {
        Slot& slot = impl->slots[i];
        if (slot.type == VYX_GC_TYPE_NONE) continue;
        if (slot.marked) {
            slot.marked = false;
            continue;
        }
        if (slot.finalizer) slot.finalizer(slot.payload, slot.size);
        releasePayload(*impl, slot);
        clearSlot(*impl, slot);
        impl->freeSlots.push_back(i);
    }
}

size_t vyx_gc_allocated(const VyxGC* gc) {
    auto* impl = reinterpret_cast<const GCImpl*>(gc);
    return impl ? impl->allocated_bytes : 0;
}

size_t vyx_gc_reserved(const VyxGC* gc) {
    auto* impl = reinterpret_cast<const GCImpl*>(gc);
    return impl ? impl->reserved_bytes : 0;
}

size_t vyx_gc_count(const VyxGC* gc) {
    auto* impl = reinterpret_cast<const GCImpl*>(gc);
    return impl ? impl->live_count : 0;
}

size_t vyx_gc_capacity(const VyxGC* gc) {
    auto* impl = reinterpret_cast<const GCImpl*>(gc);
    return impl ? impl->slots.size() : 0;
}

}
