// SPDX-License-Identifier: GPL-3.0-only
// Lock-free exchange between the audio thread and the rest of the app.
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>

namespace tp::host {

// One producer, one consumer. Full: the push is refused.
template <class T, uint32_t N>
class Ring
{
    static_assert(N >= 2 && (N & (N - 1)) == 0, "Ring: N a power of two");

public:
    bool push(const T& v)
    {
        const uint32_t h = head_.load(std::memory_order_relaxed);
        if (h - tail_.load(std::memory_order_acquire) >= N) return false;
        items_[h & (N - 1)] = v;
        head_.store(h + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& v)
    {
        const uint32_t t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire)) return false;
        v = items_[t & (N - 1)];
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }

    bool empty() const { return tail_.load(std::memory_order_acquire) == head_.load(std::memory_order_acquire); }

private:
    T items_[N] = {};
    alignas(64) std::atomic<uint32_t> head_{0};
    alignas(64) std::atomic<uint32_t> tail_{0};
};

// Several producers (they take turns on a mutex the audio thread never touches), one consumer: the audio thread.
template <class T, uint32_t N>
class Inbox
{
public:
    bool push(const T& v)
    {
        std::lock_guard<std::mutex> l(mx_);
        return ring_.push(v);
    }
    bool pop(T& v) { return ring_.pop(v); }
    bool empty() const { return ring_.empty(); }

private:
    std::mutex mx_;
    Ring<T, N> ring_;
};

// The latest value of a big struct: one writer, one reader, neither ever waits. The reader sees whole values only.
template <class T>
class Latest
{
public:
    T& back() { return buf_[w_]; }   // the writer fills this ...
    void publish() { w_ = mid_.exchange(w_ | kNew, std::memory_order_acq_rel) & 3u; }   // ... and hands it over
    // The reader's: true if there is a newer one than the last time.
    bool update()
    {
        if (!(mid_.load(std::memory_order_acquire) & kNew)) return false;
        r_ = mid_.exchange(r_, std::memory_order_acq_rel) & 3u;
        return true;
    }
    const T& front() const { return buf_[r_]; }

private:
    static constexpr uint32_t kNew = 4;
    T buf_[3] = {};
    uint32_t w_ = 0, r_ = 1;
    std::atomic<uint32_t> mid_{2};
};

} // namespace tp::host
