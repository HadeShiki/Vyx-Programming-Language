#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace vyx::support {

/* Monotonic bump allocator for compile-time scratch data. Allocations are
   never individually freed; the arena is reclaimed wholesale. */
class Arena {
public:
    explicit Arena(std::size_t chunk = 64 * 1024) : chunk_(chunk ? chunk : 1) {}

    ~Arena() = default;

    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;

    void* allocate(std::size_t size, std::size_t align = alignof(std::max_align_t)) {
        if (size == 0) return nullptr;
        const std::size_t effective = (align < sizeof(std::max_align_t)) ? sizeof(std::max_align_t) : align;
        if (effective < 2 || (effective & (effective - 1)) != 0) return nullptr;
        const std::size_t padded = (size + effective - 1) & ~(effective - 1);
        if (padded < size) return nullptr;
        if (current_ && current_->size - current_->used >= padded) {
            void* p = current_->data.get() + current_->used;
            current_->used += padded;
            return p;
        }
        std::size_t need = padded > chunk_ ? padded : chunk_;
        auto chunk = std::make_unique<Chunk>(need);
        if (!chunk) return nullptr;
        current_ = std::move(chunk);
        return allocate(padded, effective);
    }

    template <typename T, typename... Args>
    T* create(Args&&... args) {
        void* mem = allocate(sizeof(T), alignof(T));
        if (!mem) return nullptr;
        return new (mem) T(std::forward<Args>(args)...);
    }

    void reset() { current_.reset(); }

    std::size_t used() const { return current_ ? current_->used : 0; }

private:
    struct Chunk {
        explicit Chunk(std::size_t size)
            : data(std::make_unique<std::byte[]>(size)), size(size) {}
        std::unique_ptr<std::byte[]> data;
        std::size_t size = 0;
        std::size_t used = 0;
    };

    std::unique_ptr<Chunk> current_;
    std::size_t chunk_;
};

template <typename T>
struct ArenaAllocator {
    using value_type = T;

    ArenaAllocator() = default;
    explicit ArenaAllocator(Arena* arena) : arena_(arena) {}

    template <typename U>
    ArenaAllocator(const ArenaAllocator<U>& other) : arena_(other.arena_) {}

    T* allocate(std::size_t n) {
        return static_cast<T*>(arena_->allocate(n * sizeof(T), alignof(T)));
    }

    void deallocate(T*, std::size_t) noexcept {}

    template <typename U>
    bool operator==(const ArenaAllocator<U>& other) const { return arena_ == other.arena_; }

    template <typename U>
    bool operator!=(const ArenaAllocator<U>& other) const { return arena_ != other.arena_; }

    Arena* arena_ = nullptr;
};

}  // namespace vyx::support