#include "vyx/gc.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

int g_finalized = 0;

void countingFinalizer(void* payload, size_t) {
    ++g_finalized;
    *static_cast<std::int64_t*>(payload) = 0;
}

void testAllocAndPayload() {
    VyxGC* gc = vyx_gc_create();
    assert(gc != nullptr);

    const VyxGCHandle handle = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, sizeof(std::int64_t));
    assert(handle != VYX_GC_HANDLE_NULL);
    assert(vyx_gc_is_valid(gc, handle));
    assert(vyx_gc_count(gc) == 1);
    assert(vyx_gc_type(gc, handle) == VYX_GC_TYPE_CONSTANT);
    assert(vyx_gc_size(gc, handle) == sizeof(std::int64_t));
    assert(vyx_gc_allocated(gc) == sizeof(std::int64_t));

    auto* payload = static_cast<std::int64_t*>(vyx_gc_payload(gc, handle));
    assert(payload != nullptr);
    *payload = 0x5EED;
    assert(*static_cast<std::int64_t*>(vyx_gc_payload(gc, handle)) == 0x5EED);

    vyx_gc_destroy(gc);
}

/* Payload pointers must survive table growth: the whole point of keeping
   payloads out of the slot table. */
void testPayloadStableAcrossGrowth() {
    VyxGC* gc = vyx_gc_create();

    const VyxGCHandle first = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 32);
    auto* anchor = static_cast<unsigned char*>(vyx_gc_payload(gc, first));
    assert(anchor != nullptr);
    std::memset(anchor, 0xA5, 32);

    std::vector<VyxGCHandle> handles;
    handles.reserve(4096);
    for (int i = 0; i < 4096; ++i) {
        const VyxGCHandle handle = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 32);
        assert(handle != VYX_GC_HANDLE_NULL);
        handles.push_back(handle);
    }

    assert(vyx_gc_payload(gc, first) == anchor);
    for (int i = 0; i < 32; ++i) assert(anchor[static_cast<std::size_t>(i)] == 0xA5);

    vyx_gc_destroy(gc);
}

void testNullAndStaleHandles() {
    VyxGC* gc = vyx_gc_create();

    assert(vyx_gc_payload(gc, VYX_GC_HANDLE_NULL) == nullptr);
    assert(vyx_gc_payload(gc, 0xDEADBEEF) == nullptr);
    assert(!vyx_gc_is_valid(gc, VYX_GC_HANDLE_NULL));
    assert(vyx_gc_type(gc, VYX_GC_HANDLE_NULL) == VYX_GC_TYPE_NONE);
    assert(vyx_gc_size(gc, VYX_GC_HANDLE_NULL) == 0);
    assert(vyx_gc_mark(gc, 0xDEADBEEF) == 0);

    const VyxGCHandle handle = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 8);
    vyx_gc_release(gc, handle);
    assert(!vyx_gc_is_valid(gc, handle));
    assert(vyx_gc_payload(gc, handle) == nullptr);
    assert(vyx_gc_count(gc) == 0);

    /* Releasing twice, or releasing null, is a no-op. */
    vyx_gc_release(gc, handle);
    vyx_gc_release(gc, VYX_GC_HANDLE_NULL);

    vyx_gc_destroy(gc);
}

/* A recycled slot must not resurrect an old handle. */
void testGenerationsRejectReusedSlots() {
    VyxGC* gc = vyx_gc_create();

    const VyxGCHandle oldHandle = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 16);
    vyx_gc_release(gc, oldHandle);

    const VyxGCHandle newHandle = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 16);
    assert(newHandle != oldHandle);
    assert(vyx_gc_is_valid(gc, newHandle));
    assert(!vyx_gc_is_valid(gc, oldHandle));
    (void)vyx_gc_payload(gc, oldHandle);
    assert(vyx_gc_payload(gc, oldHandle) == nullptr);

    vyx_gc_destroy(gc);
}

void testMarkSweepAndFinalizer() {
    g_finalized = 0;
    VyxGC* gc = vyx_gc_create();
    vyx_gc_set_finalizer(gc, VYX_GC_TYPE_CONSTANT, &countingFinalizer);

    const VyxGCHandle kept = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, sizeof(std::int64_t));
    const VyxGCHandle dropped = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, sizeof(std::int64_t));
    *static_cast<std::int64_t*>(vyx_gc_payload(gc, kept)) = 7;
    *static_cast<std::int64_t*>(vyx_gc_payload(gc, dropped)) = 9;

    assert(vyx_gc_mark(gc, kept) == 1);
    assert(vyx_gc_mark(gc, kept) == 0); /* already marked */

    vyx_gc_collect(gc);

    assert(vyx_gc_is_valid(gc, kept));
    assert(!vyx_gc_is_valid(gc, dropped));
    assert(g_finalized == 1);
    assert(vyx_gc_count(gc) == 1);
    assert(vyx_gc_allocated(gc) == sizeof(std::int64_t));

    /* The live payload is untouched. */
    assert(*static_cast<std::int64_t*>(vyx_gc_payload(gc, kept)) == 7);

    vyx_gc_destroy(gc);
    assert(g_finalized == 2); /* kept released at destroy */
}

/* Mark bits must not survive a collection: an object marked in cycle N and
   unrooted afterwards has to die in cycle N+1. */
void testMarkBitsResetBetweenCycles() {
    VyxGC* gc = vyx_gc_create();

    const VyxGCHandle handle = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 8);
    assert(vyx_gc_mark(gc, handle) == 1);
    vyx_gc_collect(gc);
    assert(vyx_gc_is_valid(gc, handle));

    /* Nothing marked this cycle. */
    vyx_gc_collect(gc);
    assert(!vyx_gc_is_valid(gc, handle));
    assert(vyx_gc_count(gc) == 0);

    vyx_gc_destroy(gc);
}

/* Live counts must be absolute, not incremental. */
void testCountsStayExact() {
    VyxGC* gc = vyx_gc_create();

    std::vector<VyxGCHandle> handles;
    for (int i = 0; i < 100; ++i) handles.push_back(vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 24));
    assert(vyx_gc_count(gc) == 100);
    assert(vyx_gc_allocated(gc) == 2400);

    /* Release every other object explicitly. */
    for (std::size_t i = 0; i < handles.size(); i += 2) vyx_gc_release(gc, handles[i]);
    assert(vyx_gc_count(gc) == 50);
    assert(vyx_gc_allocated(gc) == 1200);

    /* Mark the survivors and collect. */
    for (std::size_t i = 1; i < handles.size(); i += 2) vyx_gc_mark(gc, handles[i]);
    vyx_gc_collect(gc);
    assert(vyx_gc_count(gc) == 50);
    assert(vyx_gc_allocated(gc) == 1200);

    /* Now mark nothing: everything dies and counters return to zero. */
    vyx_gc_collect(gc);
    assert(vyx_gc_count(gc) == 0);
    assert(vyx_gc_allocated(gc) == 0);

    vyx_gc_destroy(gc);
}

/* Free slots must be reusable: allocate, drop, allocate again with the same
   capacity instead of growing forever. */
void testSlotReuseKeepsCapacityBounded() {
    VyxGC* gc = vyx_gc_create();

    std::vector<VyxGCHandle> handles;
    for (int i = 0; i < 64; ++i) handles.push_back(vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 16));
    const std::size_t capacity = vyx_gc_capacity(gc);
    assert(capacity >= 64);

    for (const VyxGCHandle handle : handles) vyx_gc_release(gc, handle);

    for (int i = 0; i < 64; ++i) {
        const VyxGCHandle handle = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 16);
        assert(handle != VYX_GC_HANDLE_NULL);
    }
    assert(vyx_gc_capacity(gc) <= capacity);
    assert(vyx_gc_count(gc) == 64);

    vyx_gc_destroy(gc);
}

/* Large payloads bypass the size classes; both paths must be freed. */
void testLargePayloads() {
    VyxGC* gc = vyx_gc_create();

    const VyxGCHandle small = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 64);
    const VyxGCHandle large = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 100000);
    assert(vyx_gc_is_valid(gc, small));
    assert(vyx_gc_is_valid(gc, large));
    assert(vyx_gc_size(gc, large) == 100000);

    auto* bytes = static_cast<unsigned char*>(vyx_gc_payload(gc, large));
    assert(bytes != nullptr);
    bytes[0] = 1;
    bytes[99999] = 2;
    assert(static_cast<unsigned char*>(vyx_gc_payload(gc, large))[99999] == 2);

    vyx_gc_mark(gc, small);
    vyx_gc_collect(gc);
    assert(vyx_gc_is_valid(gc, small));
    assert(!vyx_gc_is_valid(gc, large));

    vyx_gc_destroy(gc);
}

void testReservedAtLeastAllocated() {
    VyxGC* gc = vyx_gc_create();
    for (int i = 0; i < 32; ++i) (void)vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 48);
    assert(vyx_gc_reserved(gc) >= vyx_gc_allocated(gc));
    vyx_gc_destroy(gc);
}

}  // namespace

void testManualModeCreateAndQuery() {
    VyxGC* gc = vyx_gc_create_with_mode(VYX_GC_MODE_MANUAL);
    assert(gc != nullptr);
    assert(vyx_gc_mode(gc) == VYX_GC_MODE_MANUAL);

    VyxGC* tracing = vyx_gc_create_with_mode(VYX_GC_MODE_TRACING);
    assert(vyx_gc_mode(tracing) == VYX_GC_MODE_TRACING);

    VyxGC* defaultGc = vyx_gc_create();
    assert(vyx_gc_mode(defaultGc) == VYX_GC_MODE_TRACING);

    vyx_gc_destroy(gc);
    vyx_gc_destroy(tracing);
    vyx_gc_destroy(defaultGc);
}

void testManualModeDeterministicFree() {
    VyxGC* gc = vyx_gc_create_with_mode(VYX_GC_MODE_MANUAL);

    const VyxGCHandle h = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, sizeof(std::int64_t));
    assert(h != VYX_GC_HANDLE_NULL);
    assert(vyx_gc_is_valid(gc, h));
    assert(vyx_gc_count(gc) == 1);

    auto* payload = static_cast<std::int64_t*>(vyx_gc_payload(gc, h));
    *payload = 42;

    /* Deterministic free: object is gone immediately, no collection needed. */
    vyx_gc_free(gc, h);
    assert(!vyx_gc_is_valid(gc, h));
    assert(vyx_gc_payload(gc, h) == nullptr);
    assert(vyx_gc_count(gc) == 0);

    /* Collect is a no-op in manual mode: nothing resurrects, nothing changes. */
    vyx_gc_collect(gc);
    vyx_gc_collect_force(gc);
    assert(vyx_gc_count(gc) == 0);

    vyx_gc_destroy(gc);
}

void testManualModeCollectIsNoOp() {
    VyxGC* gc = vyx_gc_create_with_mode(VYX_GC_MODE_MANUAL);

    const VyxGCHandle a = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 16);
    const VyxGCHandle b = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 16);
    assert(vyx_gc_count(gc) == 2);

    /* No roots are marked, but collect must not reclaim anything in manual mode. */
    vyx_gc_collect(gc);
    assert(vyx_gc_is_valid(gc, a));
    assert(vyx_gc_is_valid(gc, b));
    assert(vyx_gc_count(gc) == 2);

    /* Explicit free is the only way to reclaim. */
    vyx_gc_free(gc, a);
    assert(!vyx_gc_is_valid(gc, a));
    assert(vyx_gc_is_valid(gc, b));
    assert(vyx_gc_count(gc) == 1);

    vyx_gc_destroy(gc);
}

void testManualModeFinalizerRunsImmediately() {
    g_finalized = 0;
    VyxGC* gc = vyx_gc_create_with_mode(VYX_GC_MODE_MANUAL);
    vyx_gc_set_finalizer(gc, VYX_GC_TYPE_CONSTANT, &countingFinalizer);

    const VyxGCHandle h = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, sizeof(std::int64_t));
    *static_cast<std::int64_t*>(vyx_gc_payload(gc, h)) = 7;

    assert(g_finalized == 0);

    /* Finalizer runs immediately on free, not deferred to a collection cycle. */
    vyx_gc_free(gc, h);
    assert(g_finalized == 1);
    assert(!vyx_gc_is_valid(gc, h));

    vyx_gc_destroy(gc);
    assert(g_finalized == 1);
}

void testManualModeStaleHandleAfterFree() {
    VyxGC* gc = vyx_gc_create_with_mode(VYX_GC_MODE_MANUAL);

    const VyxGCHandle old = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 16);
    vyx_gc_free(gc, old);

    /* A freed slot's generation is bumped, so the old handle can never alias
       a new object reusing the slot. */
    const VyxGCHandle newer = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 16);
    assert(newer != old);
    assert(vyx_gc_is_valid(gc, newer));
    assert(!vyx_gc_is_valid(gc, old));

    vyx_gc_destroy(gc);
}

void testManualModeReleaseAlias() {
    VyxGC* gc = vyx_gc_create_with_mode(VYX_GC_MODE_MANUAL);

    const VyxGCHandle h = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 8);
    assert(vyx_gc_is_valid(gc, h));

    /* vyx_gc_release is the same as vyx_gc_free. */
    vyx_gc_release(gc, h);
    assert(!vyx_gc_is_valid(gc, h));

    vyx_gc_destroy(gc);
}

void testManualModeNullAndStaleSafe() {
    VyxGC* gc = vyx_gc_create_with_mode(VYX_GC_MODE_MANUAL);

    /* Freeing null or stale handles is safe. */
    vyx_gc_free(gc, VYX_GC_HANDLE_NULL);
    vyx_gc_free(gc, 0xDEADBEEF);
    vyx_gc_release(gc, VYX_GC_HANDLE_NULL);
    vyx_gc_release(gc, 0xDEADBEEF);

    /* Double-free is safe. */
    const VyxGCHandle h = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 8);
    vyx_gc_free(gc, h);
    vyx_gc_free(gc, h);

    vyx_gc_destroy(gc);
}

void runGcTests() {
    testAllocAndPayload();
    testPayloadStableAcrossGrowth();
    testNullAndStaleHandles();
    testGenerationsRejectReusedSlots();
    testMarkSweepAndFinalizer();
    testMarkBitsResetBetweenCycles();
    testCountsStayExact();
    testSlotReuseKeepsCapacityBounded();
    testLargePayloads();
    testReservedAtLeastAllocated();
    testManualModeCreateAndQuery();
    testManualModeDeterministicFree();
    testManualModeCollectIsNoOp();
    testManualModeFinalizerRunsImmediately();
    testManualModeStaleHandleAfterFree();
    testManualModeReleaseAlias();
    testManualModeNullAndStaleSafe();
}
