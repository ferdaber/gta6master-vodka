#pragma once

#include <cstddef>
#include <cstdint>
#include <algorithm>

// The companions of a ped (Drunk applies to them too), read with 0xABF64623D443A26C. That Native
// allocates a script array, so it can only run in the story domain with the VM lock held
// (script_call::invoke_scope), and it is cached here so it is not called, and does not allocate,
// every tick. Pure logic over injectable memory and a fetch callback, so it is tested without a game.
namespace group_members {

// The array reference the Native fills: count at +8, element size at +0x10, flags at +0x14
// (bit 0 = pointer elements), elements from +0x28. The array can move with the GC, so this is only
// called inside the VM lock, and the handles are copied out.
inline constexpr std::uintptr_t kCountOffset = 0x08;
inline constexpr std::uintptr_t kElementSizeOffset = 0x10;
inline constexpr std::uintptr_t kFlagsOffset = 0x14;
inline constexpr std::uintptr_t kElementsOffset = 0x28;

// `read(address, dst, size)` returns true when all bytes were read. Returns the number of handles
// copied into `out` (at most `capacity` and `reported`), or 0 when the array does not look as expected.
template <typename Entity, typename Reader>
std::int32_t copy_members(Reader&& read, std::uintptr_t array, std::int32_t reported, Entity* out,
                          std::size_t capacity) noexcept {
    if (!array || reported <= 0) return 0;
    std::uint32_t count = 0, element_size = 0;
    std::uint8_t flags = 0;
    if (!read(array + kCountOffset, &count, sizeof(count)) ||
        !read(array + kElementSizeOffset, &element_size, sizeof(element_size)) ||
        !read(array + kFlagsOffset, &flags, sizeof(flags)))
        return 0;
    if (element_size != sizeof(Entity) || (flags & 1) != 0) return 0;
    count = (std::min)({count, static_cast<std::uint32_t>(reported), static_cast<std::uint32_t>(capacity)});
    if (!count) return 0;
    if (!read(array + kElementsOffset, out, count * sizeof(Entity))) return 0;
    return static_cast<std::int32_t>(count);
}

enum class Fetch {
    Ok,       // the list was read (it may be empty)
    Faulted,  // the Native faulted: it is never called again this session
    Failed,   // the scope could not be entered, so nothing ran: try again later
};

enum class Event { None, BecameDead, Failed };

// The cached companion list of one ped. Single thread (the game script thread).
template <typename Entity, typename Key, std::size_t N>
class Roster {
public:
    static constexpr std::uint64_t kRefreshMs = 500;      // how stale the list may be while it is used
    static constexpr std::uint64_t kRetryMs = 10000;      // wait after a failed refresh

    // Copies the companions of `key` into `out` and returns how many. `fetch(Entity (&)[N], int32&)`
    // reads them (with the Native) and returns a Fetch. It runs when the list is older than
    // kRefreshMs, the key changed, or `force`; never after a fault. `event` reports what to log once.
    template <typename FetchFn>
    std::int32_t get(const Key& key, std::uint64_t now_ms, bool force, FetchFn&& fetch, Entity (&out)[N],
                     Event& event) noexcept {
        event = Event::None;
        if (dead_) { failed_ = true; return 0; }
        const bool same = valid_ && key == key_;
        // A force (enable, disable) also overrides the back-off after a failed refresh.
        const bool due = !same || force || now_ms >= next_ms_;
        if (due) {
            std::int32_t count = 0;
            Entity fresh[N]{};
            const Fetch r = fetch(fresh, count);
            if (r == Fetch::Faulted) { kill(); event = Event::BecameDead; return 0; }
            key_ = key; valid_ = true;
            failed_ = r != Fetch::Ok;
            if (r == Fetch::Ok) {
                count_ = (std::max)(0, (std::min)(count, static_cast<std::int32_t>(N)));
                std::copy(fresh, fresh + count_, members_);
                next_ms_ = now_ms + kRefreshMs;
            } else {
                count_ = 0;
                next_ms_ = now_ms + kRetryMs;
                event = Event::Failed;
            }
        }
        std::copy(members_, members_ + count_, out);
        return count_;
    }
    // The cached list for `key` without fetching (0 for another key): what an effect was applied to.
    std::int32_t peek(const Key& key, Entity (&out)[N]) const noexcept {
        if (!valid_ || !(key == key_)) return 0;
        std::copy(members_, members_ + count_, out);
        return count_;
    }
    // The Native is not called again.
    void kill() noexcept { dead_ = true; valid_ = false; count_ = 0; }
    bool dead() const noexcept { return dead_; }
    // True when the last refresh failed (the list is empty because it is unavailable, not because
    // there are no companions).
    bool unavailable() const noexcept { return dead_ || failed_; }
    void forget() noexcept { valid_ = false; count_ = 0; }

private:
    bool dead_{};
    bool failed_{};
    bool valid_{};
    Key key_{};
    Entity members_[N]{};
    std::int32_t count_{};
    std::uint64_t next_ms_{};
};

}  // namespace group_members
