# Runtime Architecture

**Status:** Documented current state (verified).  
**Audience:** Runtime engineers, embedders.

---

## 1. Runtime Responsibilities

The Vyx runtime (`src/runtime/`, C17, C-compatible ABI) provides services used by the VM and by
native code emitted by the LLVM backend:

| Service | Function | Header | State |
|---------|----------|--------|-------|
| Line output — integer | `vyxrt_print_int(long long)` | `os.h` | Implemented |
| Line output — double | `vyxrt_print_double(double)` | `os.h` | Implemented (`%g`, matches the VM) |
| Line output — string | `vyxrt_print_str(const char*)` | `os.h` | Implemented, null-safe |
| String building | `vyxrt_concat`, `vyxrt_int_to_str`, `vyxrt_double_to_str` | `os.h` | Implemented (caller-owned buffers) |
| Sleep | `vyxrt_sleep_ms(int)` | `os.h` | Implemented (`Sleep` / `nanosleep`) |
| Bump allocation | `vyxrt_alloc`, `vyxrt_free`, `vyxrt_reset` | `alloc.h` | Legacy helper; unused by the VM |
| Garbage collector | `vyx_gc_*` | `include/vyx/gc.h` | Implemented |
| File exists | `vyxrt_fs_exists(const char*)` | `os.h` | Implemented |
| List directory | `vyxrt_fs_list_dir(const char*)` | `os.h` | Implemented (JSON array) |
| Read file | `vyxrt_read_file(const char*)` | `os.h` | Implemented |
| Write file | `vyxrt_write_file(const char*, const char*)` | `os.h` | Implemented |
| Remove file | `vyxrt_fs_remove(const char*)` | `os.h` | Implemented |
| Math | `vyxrt_math_sqrt/sin/cos/pow/floor/ceil/abs` | `os.h` | Implemented |
| Time | `vyxrt_time_now`, `vyxrt_time_sleep_ms` | `os.h` | Implemented |
| Random | `vyxrt_random_seed/int/double` | `os.h` | Implemented |
| String ops | `vyxrt_str_len/char_at/substr/contains/index_of/equal` | `os.h` | Implemented |
| Input | `vyxrt_read_line/read_int/read_double` | `os.h` | Implemented |
| Upvalue cells | `vyxrt_upvalue_new/get/set/close` | `os.h` | Implemented |
| Closures | `vyxrt_closure_new/fn/upvalue/cells/close_all` | `os.h` | Implemented |
| Handlers | `vyxrt_handler_new/free/link/pop`, `vyxrt_raise` | `os.h` | Implemented |

Every runtime function is `extern "C"`.

All output functions terminate their line. That is deliberate: it is what makes the interpreter
and the LLVM backend produce byte-identical output for the same program.

---

## 2. Garbage Collector

The VM heap is managed by a collector implemented in `src/runtime/src/gc.c` against the C ABI in `src/runtime/include/vyx/gc.h`. The collector supports two modes, selected at creation time:

| Mode | Create with | Behavior |
|------|-------------|----------|
| Tracing (`VYX_GC_MODE_TRACING`) | `vyx_gc_create()` or `vyx_gc_create_with_mode(VYX_GC_MODE_TRACING)` | Mark-and-sweep collector runs automatically when allocations cross a threshold; unreachable objects are reclaimed. |
| Manual (`VYX_GC_MODE_MANUAL`) | `vyx_gc_create_with_mode(VYX_GC_MODE_MANUAL`) | No collector cycle runs. Objects are reclaimed only via explicit `vyx_gc_release()` / `vyx_gc_free()`. `vyx_gc_collect()` is a no-op. Finalizers run immediately on free (deterministic teardown, like C `free` / C++ `delete` / Rust `drop`). |

The collector is fully independent of `ir::Constant`; it moves opaque bytes and defers interpretation to type tags and finalizers.

### 2.1 Handles

Handles are 32-bit and pack a slot index with a generation:

```
bits  0..21   slot index + 1   (0 => null handle)
bits 22..31   generation       (0 => null handle)
```

- 22 bits of index allow **4,194,303** simultaneous objects (`VYX_GC_MAX_OBJECTS`).
- The generation is bumped whenever a slot is reclaimed, so a stale handle cannot alias a
  newly allocated object that reuses the slot (no ABA) for up to **1023 reuses** of that slot.
- Every accessor validates the generation and reports "not found" for a stale handle, so
  `vyx_gc_payload` / `vyx_gc_is_valid` / `vyx_gc_type` / `vyx_gc_size` are safe on any value.

Because a handle is a plain `uint32_t`, it can be stored in a register, in a payload, or on a
native stack frame without pinning anything.

### 2.2 Slot table and payload storage

The slot table and the payloads are separate allocations, which is the key invariant:

```cpp
struct Slot {                 // 16 bytes, packed
    void*         payload;    // points into a chunk, or a malloc block
    std::uint32_t size;
    std::uint32_t type;
    std::uint16_t generation;
    std::uint8_t  marked;
    std::uint8_t  padding;
};
```

Growing the slot table (`std::vector<Slot>`) never moves a payload, so pointers previously
returned by `vyx_gc_payload()` stay valid until the object is reclaimed.

### 2.3 Allocation

| Size | Path |
|------|------|
| 1 B – 4 KiB | 28 segregated free lists, 16-byte aligned, 16 B – 4096 B blocks |
| > 4 KiB | `malloc` |

Chunks are carved per size class as `blockSize * 64`, clamped to `[4 KiB, 64 KiB]`, and every
block is pushed onto that class's intrusive free list. Allocation is one load of the list head,
one read of the next pointer, and one store — no per-object `malloc`/`free` pair unless the class
is empty.

Size classes: `16, 32, 48, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 640, 768,
896, 1024, 1280, 1536, 1792, 2048, 2560, 3072, 3584, 4096`.

### 2.4 Marking

`vyx_gc_mark` returns `int`:

- `1` — the object was newly marked and its children still need tracing.
- `0` — already marked, stale, or dead.

That makes any traversal loop cycle-safe without a separate visited set:

```cpp
if (!vyx_gc_mark(gc, handle)) continue;
```

Mark bits live inside the slot, so marking never touches payload memory.

### 2.5 Sweeping

Sweep is written so that the classic collector bugs cannot happen:

- `freeSlots` is **cleared and rebuilt** from scratch, so a slot can never be pushed twice.
- Mark bits are cleared on live slots during the same pass, so no "marked but dead" state
  survives a cycle.
- `liveBytes` and `liveCount` are **recomputed absolutely** instead of incrementally adjusted,
  so they cannot drift.
- Unmarked slots run their finalizer, release their payload, and bump their generation, which
  invalidates every outstanding handle to them.
- A large free tail (≥ 64 slots **and** ≥ 25 % of the table) is trimmed and then
  `shrink_to_fit()`-ed, so the slot table does not stay at its all-time high-water mark.

Roots are marked by the embedder before `vyx_gc_collect`. In the VM, roots are all constants in
every live frame plus each `Proto::constants` array, plus every upvalue cell (`ref` into frame
locals or `closedValue`) referenced by any live frame.

### 2.6 Finalizers

`vyx_gc_set_finalizer(gc, type, fn)` registers one finalizer per type tag. It runs immediately
before the payload is released — during sweep, explicit `vyx_gc_release`, or
`vyx_gc_destroy`. The VM uses this to run `ir::Constant`'s C++ destructor on heap payloads:

```cpp
void finalizeConstant(void* payload, size_t /*byteSize*/) {
    static_cast<Value*>(payload)->~Constant();
}
// ...
vyx_gc_set_finalizer(gc_, VYX_GC_TYPE_CONSTANT, &finalizeConstant);
```

### 2.7 Introspection

| Function | Meaning |
|----------|---------|
| `vyx_gc_allocated` | Live payload bytes as requested by `alloc` |
| `vyx_gc_reserved` | Bytes held from the system allocator (chunks + large blocks), ≥ allocated |
| `vyx_gc_count` | Live objects |
| `vyx_gc_capacity` | Slots in the handle table |

The VM uses `allocated` and `capacity` to grow its GC threshold adaptively, so a program that
allocates steadily does not collect on every allocation.

### 2.8 Thread safety

**Not thread-safe.** A `VyxGC` must be confined to one thread at a time. Each VM instance owns
its own collector; there is no process-global state.

---

## 3. Runtime — VM Boundary

The interpreter (`vm/src/vm.cpp`) calls runtime functions for `print` (`vyxrt_print_str/int/double`), file I/O (`vyxrt_read_file`, `vyxrt_write_file`), and FS operations (`vyxrt_fs_exists`, `vyxrt_fs_list_dir`, `vyxrt_fs_remove`). Arithmetic, arrays, structs and control flow are implemented entirely inside the VM. The LLVM backend additionally calls `vyxrt_concat`, `vyxrt_int_to_str` and `vyxrt_double_to_str` for string concatenation, since it has no runtime string support of its own.

---

## 4. Platform Support

`os.c` is cross-platform:

| Concern | Windows | POSIX |
|---------|---------|-------|
| Sleep | `Sleep(ms)` | `nanosleep` |
| Output | `fputs` / `printf` | `fputs` / `printf` |

The implementation is selected with `#ifdef _WIN32`. Strings are written with `fputs`; integers
and doubles through `printf` (`%lld`, `%g`).

---

## 5. Embedding Contract

The embedding host is responsible for:

- Linking `vyxrt` into the application (or supplying its own implementations of `os.h`).
- Creating one `VyxGC` per VM instance and registering finalizers for any type tag whose payload
  needs a destructor.
- Marking its own roots before each collection.
- Keeping a collector on a single thread at a time.

The C ABI is stable (`extern "C"` functions in `gc.h`, `os.h`, `alloc.h`); no versioning or
binary-compatibility guarantees are documented yet.

---

## 6. Gaps

1. **No string interning** — duplicate literals allocate independently.
2. **No allocation hooks** — the host can read counters but cannot observe individual
   allocations.
3. **No incremental or generational collection** — each cycle is a full stop-the-world sweep.
4. **`alloc.c` is legacy** — the bump pool is unused by the VM and kept only for embedding
   experiments.
5. **Large payloads use `malloc`** — sizes above 4 KiB bypass the free lists.
6. **Manual GC mode** — `vyx_gc_create_with_mode(VYX_GC_MODE_MANUAL)` provides deterministic
   free (`vyx_gc_release` / `vyx_gc_free`) with no collector cycle; `gc_alloc_raw` /
   `gc_free_raw` remain for fully untracked memory. `gc_unlock`/`gc_lock` still disable/enable
   automatic collection in tracing mode.
