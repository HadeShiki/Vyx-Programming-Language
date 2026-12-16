# Runtime Architecture

**Status:** Documented current state (verified) + target model markers.  
**Audience:** Runtime engineers, embedders.

---

## 1. Runtime Responsibilities

The Vyx runtime (`runtime/`, C17, C-compatible ABI) provides services used by the VM and generated code:

| Service | Function | Header | State |
|---------|----------|--------|-------|
| Memory allocation | `vyxrt_alloc(size_t)`, `vyxrt_free(void*)`, `vyxrt_reset()` | `alloc.h` | Bump pool (1 MiB); `free` is a no-op |
| Integer output | `vyxrt_print_int(long long)` | `os.h` | Implemented (Windows `printf`) |
| String output | `vyxrt_print_str(const char*)` | `os.h` | Implemented (Windows `fputs`+`putchar`) |
| Sleep | `vyxrt_sleep_ms(int)` | `os.h` | Implemented (Windows `Sleep`) |

All runtime functions are `extern "C"` for C/C++ embedding compatibility.

---

## 2. Memory Management — Current (verified)

### 2.1 Bump allocator (`alloc.c`)

```c
static char pool[1 << 20];   // 1 MiB fixed pool
static size_t used = 0;

void* vyxrt_alloc(size_t size) {
    if (used + size > sizeof(pool)) return NULL;
    void* p = pool + used;
    used += size;
    return p;
}
void vyxrt_free(void* ptr) { (void)ptr; }       // no-op
void vyxrt_reset(void) { used = 0; }
```

**Properties:**
- Single 1 MiB pool; allocation is a pointer bump.
- No reclamation; memory grows monotonically until pool exhaustion.
- `vyxrt_free` does nothing; `vyxrt_reset` rewinds to zero.
- Not thread-safe (no locks).
- Pool is process-global (`static`).

### 2.2 Value representation

VM values are `ir::Constant` = `std::variant<std::monostate, bool, int64_t, double, std::string, ArrayValue>`. Array elements are `std::shared_ptr<ir::Constant>`. Values are copied into locals/regs/stack on each operation.

### 2.3 String handling

No string interning. Each string literal and result is an independent `std::string` allocation. Concatenation creates a new string.

### 2.4 Table / collection support

No runtime hash-map or table type. Arrays and structs (arrays of fields) exist at runtime via `ArrayValue`.

---

## 3. Memory Management — Target Model (proposed)

Per the master prompt (Section 8), the target memory model should be:

| Concern | Recommendation | Status |
|---------|---------------|--------|
| Default model | RAII-style deterministic cleanup | Not implemented |
| Cyclic structures | Optional tracing GC (decision pending) | Not implemented |
| Manual memory | Not exposed to Vyx programs | N/A |
| Native resources | Explicit lifetime by embedding host | Not implemented |
| String interning | Consider for interned identifiers/literals | Not implemented |
| Thread safety | Host controls concurrency; runtime not thread-safe | Not implemented |

**Decision pending:** Whether to add a tracing GC, keep bump allocator with reset, or adopt region/arena allocation. This must be decided before long-running programs or game-loop embedding are supported.

---

## 4. Runtime — VM Boundary

The VM (`vm/src/vm.cpp`) calls runtime functions only for `print`:
- `vyxrt_print_str(c_str)` for strings
- `vyxrt_print_int(value)` for integers/booleans

All other operations (arithmetic, array access, control flow) are implemented entirely in C++ inside the VM; the runtime is not involved.

---

## 5. Platform Support

`os.c` uses `<windows.h>` and `Sleep(DWORD)` — **Windows-only**. No POSIX fallback (`unistd.h`, `usleep`/`nanosleep`). Any cross-platform embedding requires a POSIX `os.c` variant or abstraction layer.

---

## 6. Embedding Contract

The embedding host is responsible for:

- Providing the runtime library (`vyxrt`) linked into the application.
- Implementing or supplying platform-specific `os.c` functions.
- Managing native resource lifetimes (file handles, sockets, etc.) outside the Vyx heap.
- Calling `vyxrt_reset()` between VM runs if reusing the bump-allocator process-global pool.

The C ABI is stable (`extern "C"` functions in `alloc.h`/`os.h`), but no versioning or compatibility guarantees are documented yet.

---

## 7. Gaps

1. **No garbage collector** — long-running programs exhaust the 1 MiB pool.
2. **`vyxrt_free` is a no-op** — no way to free individual allocations.
3. **Windows-only runtime** — no POSIX/macOS/Linux `os.c`.
4. **No string interning** — duplicate strings allocate independently.
5. **No table/hash-map runtime** — only arrays exist at runtime.
6. **No memory profiling or allocation hooks** — cannot track Vyx memory usage from the host.
7. **No thread-safety** — runtime is not safe for concurrent access.
