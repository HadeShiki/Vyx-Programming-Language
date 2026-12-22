#include "vyx/gc.h"
#include "gc_layout.generated.hpp"

#include <cstdint>
#include <cstdlib>
#include <new>
#include <vector>

#if defined(VYX_X86_64_ASM)
extern "C" void* vyx_build_freelist(void* chunk, std::size_t block_size, std::size_t count);
#endif

namespace {

using namespace vyx::generated;

struct FreeBlock {
    FreeBlock* next = nullptr;
};

union SlotData {
    void* payload;
    std::size_t nextFree;
    SlotData() : payload(nullptr) {}
};

struct Slot {
    SlotData data;
    VyxGCFinalizer finalizer = nullptr;
    std::uint32_t meta = 0;
    std::uint32_t size = 0;
};

static_assert(sizeof(Slot) == 24);

struct GCImpl {
    std::vector<Slot> slots;
    FreeBlock* classFree[kClassCount]{};
    std::vector<void*> chunks;
    VyxGCFinalizer finalizers[256]{};
    std::size_t freeHead = 0;
    std::size_t allocated_bytes = 0;
    std::size_t reserved_bytes = 0;
    std::size_t live_count = 0;
};

constexpr std::uint32_t kSlotMask = 0x003FFFFFu;
constexpr std::uint32_t kGenMask = 0x000003FFu;
constexpr int kGenShift = 22;
constexpr std::uint32_t kTypeShift = 10;
constexpr std::uint32_t kTypeMask = 0xFu;
constexpr std::uint32_t kClassShift = 14;
constexpr std::uint32_t kClassMask = 0x1Fu;
constexpr std::uint32_t kMarkedBit = 1u << 19;

inline std::uint32_t generationOf(const Slot& slot) {
    return slot.meta & kGenMask;
}

inline VyxGCType typeOf(const Slot& slot) {
    return static_cast<VyxGCType>((slot.meta >> kTypeShift) & kTypeMask);
}

inline std::uint8_t classOf(const Slot& slot) {
    return static_cast<std::uint8_t>((slot.meta >> kClassShift) & kClassMask);
}

inline bool markedOf(const Slot& slot) {
    return (slot.meta & kMarkedBit) != 0;
}

inline void setGeneration(Slot& slot, std::uint32_t generation) {
    slot.meta = (slot.meta & ~kGenMask) | (generation & kGenMask);
}

inline void setType(Slot& slot, VyxGCType type) {
    slot.meta = (slot.meta & ~(kTypeMask << kTypeShift)) |
                ((static_cast<std::uint32_t>(type) & kTypeMask) << kTypeShift);
}

inline void setClass(Slot& slot, std::uint8_t sizeClass) {
    slot.meta = (slot.meta & ~(kClassMask << kClassShift)) |
                ((static_cast<std::uint32_t>(sizeClass) & kClassMask) << kClassShift);
}

inline void setMarked(Slot& slot, bool marked) {
    if (marked) slot.meta |= kMarkedBit;
    else slot.meta &= ~kMarkedBit;
}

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
    if (typeOf(slot) == VYX_GC_TYPE_NONE || generationOf(slot) != gen) return nullptr;
    return &slot;
}

std::uint8_t sizeClassFor(std::size_t byteSize) {
    if (byteSize > kMaxSmallSize) return kLargeClass;
    return kSizeClassLookup[byteSize];
}

FreeBlock* buildFreelist(unsigned char* chunk, std::size_t blockSize, std::size_t count) {
#if defined(VYX_X86_64_ASM)
    return static_cast<FreeBlock*>(vyx_build_freelist(chunk, blockSize, count));
#else
    FreeBlock* head = nullptr;
    for (std::size_t i = 0; i < count; ++i) {
        auto* block = reinterpret_cast<FreeBlock*>(chunk + i * blockSize);
        block->next = head;
        head = block;
    }
    return head;
#endif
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
        const std::size_t blockSize = kBlockSizes[sizeClass];
        head = buildFreelist(chunk, blockSize, kChunkSize / blockSize);
    }
    FreeBlock* block = head;
    head = head->next;
    return block;
}

void releasePayload(GCImpl& impl, Slot& slot) {
    void* payload = slot.data.payload;
    if (!payload) return;
    if (classOf(slot) == kLargeClass) {
        impl.reserved_bytes -= slot.size;
        std::free(payload);
    } else {
        auto* block = static_cast<FreeBlock*>(payload);
        const std::size_t sizeClass = classOf(slot);
        block->next = impl.classFree[sizeClass];
        impl.classFree[sizeClass] = block;
    }
    slot.data.payload = nullptr;
}

void clearSlot(GCImpl& impl, Slot& slot) {
    impl.allocated_bytes -= slot.size;
    --impl.live_count;
    setGeneration(slot, nextGeneration(generationOf(slot)));
    setType(slot, VYX_GC_TYPE_NONE);
    setClass(slot, 0);
    setMarked(slot, false);
    slot.finalizer = nullptr;
    slot.size = 0;
    slot.data.payload = nullptr;
}

void pushFreeSlot(GCImpl& impl, std::size_t idx) {
    impl.slots[idx].data.nextFree = impl.freeHead;
    impl.freeHead = idx + 1;
}

std::size_t popFreeSlot(GCImpl& impl) {
    if (impl.freeHead == 0) {
        const std::size_t idx = impl.slots.size();
        impl.slots.emplace_back();
        return idx;
    }
    const std::size_t idx = impl.freeHead - 1;
    impl.freeHead = impl.slots[idx].data.nextFree;
    return idx;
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
        if (typeOf(slot) == VYX_GC_TYPE_NONE) continue;
        if (slot.finalizer) slot.finalizer(slot.data.payload, slot.size);
        if (classOf(slot) == kLargeClass) std::free(slot.data.payload);
    }
    for (void* chunk : impl->chunks) ::operator delete(chunk);
    delete impl;
}

void vyx_gc_set_finalizer(VyxGC* gc, VyxGCType type, VyxGCFinalizer fn) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (static_cast<std::uint32_t>(type) < 256) impl->finalizers[type] = fn;
}

VyxGCHandle vyx_gc_alloc(VyxGC* gc, VyxGCType type, size_t byte_size) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl || type == VYX_GC_TYPE_NONE || byte_size > 0xFFFFFFFFu ||
        static_cast<std::uint32_t>(type) > kTypeMask) {
        return VYX_GC_HANDLE_NULL;
    }

    const std::uint8_t sizeClass = sizeClassFor(byte_size);
    void* payload = allocatePayload(*impl, sizeClass, byte_size);
    if (!payload) return VYX_GC_HANDLE_NULL;

    const std::size_t idx = popFreeSlot(*impl);
    Slot& slot = impl->slots[idx];
    setGeneration(slot, nextGeneration(generationOf(slot)));
    setType(slot, type);
    setClass(slot, sizeClass);
    setMarked(slot, false);
    slot.size = static_cast<std::uint32_t>(byte_size);
    slot.data.payload = payload;
    slot.finalizer = impl->finalizers[type];
    impl->allocated_bytes += byte_size;
    ++impl->live_count;

    const std::uint32_t handle =
        static_cast<std::uint32_t>((idx + 1) & kSlotMask) |
        (generationOf(slot) << kGenShift);
    return static_cast<VyxGCHandle>(handle);
}

void vyx_gc_release(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return;
    Slot* slot = liveSlot(*impl, handle);
    if (!slot) return;
    if (slot->finalizer) slot->finalizer(slot->data.payload, slot->size);
    releasePayload(*impl, *slot);
    clearSlot(*impl, *slot);
    pushFreeSlot(*impl, static_cast<std::size_t>(slot - impl->slots.data()));
}

void* vyx_gc_payload(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return nullptr;
    Slot* slot = liveSlot(*impl, handle);
    return slot ? slot->data.payload : nullptr;
}

VyxGCType vyx_gc_type(VyxGC* gc, VyxGCHandle handle) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return VYX_GC_TYPE_NONE;
    Slot* slot = liveSlot(*impl, handle);
    return slot ? typeOf(*slot) : VYX_GC_TYPE_NONE;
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
    if (!slot || markedOf(*slot)) return 0;
    setMarked(*slot, true);
    return 1;
}

void vyx_gc_collect(VyxGC* gc) {
    auto* impl = reinterpret_cast<GCImpl*>(gc);
    if (!impl) return;
    for (std::size_t i = 0; i < impl->slots.size(); ++i) {
        Slot& slot = impl->slots[i];
        if (typeOf(slot) == VYX_GC_TYPE_NONE) continue;
        if (markedOf(slot)) {
            setMarked(slot, false);
            continue;
        }
        if (slot.finalizer) slot.finalizer(slot.data.payload, slot.size);
        releasePayload(*impl, slot);
        clearSlot(*impl, slot);
        pushFreeSlot(*impl, i);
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
