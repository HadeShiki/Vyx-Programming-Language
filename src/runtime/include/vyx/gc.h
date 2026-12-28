#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

/*
 * Vyx garbage collector — compact mark & sweep with stable handles.
 *
 * Design notes
 * ------------
 *  - Handles are 32-bit and pack a 22-bit slot index with a 10-bit
 *    generation:
 *
 *        bits  0..21   slot index + 1   (0 => null handle)
 *        bits 22..31   generation       (0 => null handle)
 *
 *    The generation is bumped whenever a slot is reclaimed, so a handle to
 *    a dead object cannot alias an object that later reuses the slot (no
 *    ABA) for up to 1023 reuses of that slot. Every accessor validates the
 *    generation and reports "not found" for stale handles.
 *
 *  - Payload storage lives outside the slot table, so growing the table
 *    never invalidates pointers previously returned by vyx_gc_payload().
 *    A payload pointer stays valid until the object is reclaimed.
 *
 *  - Small payloads are served from per-size-class free lists carved out of
 *    64 KiB chunks, which keeps allocation to a handful of instructions and
 *    avoids a malloc/free pair per object. Payloads above 4 KiB fall back to
 *    malloc.
 *
 *  - Sweep rebuilds the free-slot list from scratch, so a slot can never be
 *    pushed twice, and no "marked but dead" state can survive a cycle.
 *
 *  - GC can be unlocked (disabled) for system-level manual memory
 *    management. While unlocked, collections are no-ops and nothing is
 *    reclaimed automatically; use vyx_gc_alloc_raw/vyx_gc_free_raw for
 *    fully manual memory. Locking re-enables collection and reclamation.
 *
 *  - Not thread-safe. A VyxGC must be confined to one thread at a time.
 */

typedef struct VyxGC VyxGC;

typedef uint32_t VyxGCHandle;

#define VYX_GC_HANDLE_NULL ((VyxGCHandle)0)

/* GC mode: tracing (mark-and-sweep, automatic) or manual (deterministic
 * free, no collector cycle — like C/C++/Rust ownership). */
typedef enum {
    VYX_GC_MODE_TRACING = 0,  /* mark-and-sweep collector runs automatically */
    VYX_GC_MODE_MANUAL = 1,   /* no collection; caller frees every object explicitly */
} VyxGCMode;

/* Maximum number of simultaneously live objects (22-bit slot index). */
#define VYX_GC_MAX_OBJECTS ((uint32_t)0x003FFFFFu)

/* Object type tags. The GC itself is type-agnostic; tags are used by the
 * embedder / VM to interpret object payloads and to dispatch finalizers. */
typedef enum {
    VYX_GC_TYPE_NONE = 0,     /* null / free slot — never valid for alloc */
    VYX_GC_TYPE_CONSTANT = 1, /* object holds a single ir::Constant */
    VYX_GC_TYPE_ARRAY = 2,    /* object holds an array of VyxGCHandle */
} VyxGCType;

/* Called immediately before a payload is released (sweep, explicit release
 * or collector destruction). Use it to run C++ destructors on the payload. */
typedef void (*VyxGCFinalizer)(void* payload, size_t byte_size);

/* GC lifecycle. */
VyxGC* vyx_gc_create(void);

/* Create a collector in `mode`. `vyx_gc_create()` defaults to tracing mode. */
VyxGC* vyx_gc_create_with_mode(VyxGCMode mode);

void vyx_gc_destroy(VyxGC* gc);

/* Query the collector's mode. */
VyxGCMode vyx_gc_mode(const VyxGC* gc);

/* Returns a process-wide default GC instance, created lazily.
 * Used by the LLVM native backend which does not thread a VyxGC* through
 * every call. */
VyxGC* vyx_gc_default(void);

/* No-arg wrappers around the default GC, convenient for the LLVM backend. */
int vyx_gc_unlock_default(void);
int vyx_gc_lock_default(void);
int vyx_gc_is_unlocked_default(void);
void vyx_gc_collect_default(void);
void vyx_gc_collect_force_default(void);
int vyx_gc_verify_default(void);
void* vyx_gc_alloc_raw_default(size_t byte_size);
void vyx_gc_free_raw_default(void* ptr);

/* Register (or clear, with NULL) the finalizer for a type tag. */
void vyx_gc_set_finalizer(VyxGC* gc, VyxGCType type, VyxGCFinalizer fn);

/* Allocate an object with `byte_size` bytes of uninitialized payload.
 * `type` must not be VYX_GC_TYPE_NONE. Returns VYX_GC_HANDLE_NULL when the
 * request cannot be satisfied (out of memory, or slot table exhausted). */
VyxGCHandle vyx_gc_alloc(VyxGC* gc, VyxGCType type, size_t byte_size);

/* Release an object immediately. The handle and every copy of it become
 * invalid. Safe to call with NULL / stale / null handles. In manual mode this
 * is the deterministic free (like `delete`/`free`/`drop`); in tracing mode it
 * is an explicit early reclamation. */
void vyx_gc_release(VyxGC* gc, VyxGCHandle handle);

/* Deterministic free of a GC object. Identical to vyx_gc_release; provided
 * as a clearer name for manual-mode callers. Safe to call with NULL / stale /
 * null handles. */
static inline void vyx_gc_free(VyxGC* gc, VyxGCHandle handle) {
    vyx_gc_release(gc, handle);
}

/* Payload pointer, or NULL when the handle is null, stale or collected. */
void* vyx_gc_payload(VyxGC* gc, VyxGCHandle handle);

/* Type tag, or VYX_GC_TYPE_NONE when the handle is not live. */
VyxGCType vyx_gc_type(VyxGC* gc, VyxGCHandle handle);

/* Payload byte size, or 0 when the handle is not live. */
size_t vyx_gc_size(VyxGC* gc, VyxGCHandle handle);

/* 1 when the handle refers to a live object, otherwise 0. */
int vyx_gc_is_valid(VyxGC* gc, VyxGCHandle handle);

/* Mark an object as reachable. Returns 1 when the object was newly marked
 * and therefore still needs its children traced, 0 when it was already
 * marked, stale or dead. Callers should use the return value to keep their
 * own traversal stack cycle-safe. */
int vyx_gc_mark(VyxGC* gc, VyxGCHandle handle);

/* Callback supplied by the VM/embedder to mark additional GC roots
 * (stacks, registers, upvalues, globals, ...) immediately before a
 * collection sweeps. `user_data` is the value passed to
 * vyx_gc_set_mark_roots. The collector holds its lock while the callback
 * runs, so the callback must not call any GC function that acquires the
 * lock (use vyx_gc_mark only). */
typedef void (*VyxGCMarkRootFn)(VyxGC* gc, void* user_data);

/* Register a mark-roots callback. The collector invokes it at the start of
 * every vyx_gc_collect / vyx_gc_collect_force, before marking its own
 * root table and before sweeping. Passing NULL clears the callback. */
void vyx_gc_set_mark_roots(VyxGC* gc, VyxGCMarkRootFn fn, void* user_data);

/* Run a mark-and-sweep collection. All roots must already be marked.
 * Unmarked objects are finalized, their payloads released, and their
 * handles invalidated. When GC is unlocked this is a no-op. In manual mode
 * this is always a no-op; use vyx_gc_release/vyx_gc_free to reclaim. */
void vyx_gc_collect(VyxGC* gc);

/* Lock / unlock the collector. While unlocked, vyx_gc_collect() is a
 * no-op and allocations return untracked raw memory. Locking re-enables
 * collection and tracking. Returns the previous lock state (1 = locked). */
int vyx_gc_unlock(VyxGC* gc);
int vyx_gc_lock(VyxGC* gc);

/* 1 when the collector is currently unlocked (collections disabled). */
int vyx_gc_is_unlocked(const VyxGC* gc);

/* Allocate `byte_size` bytes of raw, untracked memory. The caller owns the
 * pointer and must free it with vyx_gc_free_raw(). The memory is not
 * scanned by the collector. Returns NULL on failure. */
void* vyx_gc_alloc_raw(VyxGC* gc, size_t byte_size);

/* Free memory allocated with vyx_gc_alloc_raw(). Safe to call with NULL. */
void vyx_gc_free_raw(VyxGC* gc, void* ptr);

/* Force an immediate collection regardless of lock state. */
void vyx_gc_collect_force(VyxGC* gc);

/* Live payload bytes (the sum of the byte sizes requested by alloc). */
size_t vyx_gc_allocated(const VyxGC* gc);

/* Bytes currently held from the system allocator: chunks plus large blocks.
 * Never smaller than vyx_gc_allocated(). */
size_t vyx_gc_reserved(const VyxGC* gc);

/* Number of live objects. */
size_t vyx_gc_count(const VyxGC* gc);

/* Number of slots in the handle table (high-water mark of live + free). */
size_t vyx_gc_capacity(const VyxGC* gc);

/* Verify internal consistency. Returns 1 when the heap is consistent, 0
 * when corruption is detected. Intended for debugging / stress testing. */
int vyx_gc_verify(const VyxGC* gc);

#ifdef __cplusplus
}
#endif
