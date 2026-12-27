// SPDX-License-Identifier: GPL-3.0-only
// From the engine's 44100 Hz to the output's rate: asks for as much sound as a block of the output needs, and says when each
// piece of it is heard. No Android in here, so that native/tests can listen to it.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "../android/usb/resampler.h"

namespace tp::host {

class Feeder
{
public:
    static constexpr int kMax = 1024;   // frames of the engine at once
    Feeder() : eng_(2 * kMax) {}
    void init(int from, int to)
    {
        from_ = from, to_ = to;
        if (from == to) rs_.off();
        else rs_.init(from, to, kMax);
    }
    bool converts() const { return rs_.active(); }
    double delayMs() const { return rs_.active() ? rs_.delay() * 1000.0 / from_ : 0; }

    // `play(out, frames, ns)`: that many frames of the engine, the first of them heard at `ns`. No allocation, no locks.
    template <class F>
    void feed(float* out, int frames, int64_t ns, F&& play)
    {
        const double per = 1e9 / to_;
        int done = 0;
        while (done < frames)
        {
            const int64_t when = ns + (int64_t)(done * per);
            // (half a block at a time when converting down: from 44100 to 8000 it still fits)
            const int n = std::min(frames - done, rs_.active() ? std::max(1, (int)((int64_t)(kMax - 8) * to_ / std::max(from_, to_) / 2)) : kMax);
            if (!rs_.active())
            {
                play(out + 2 * done, n, when);
                done += n;
                continue;
            }
            const int k = std::min(rs_.need(n), kMax);
            if (k > 0)
            {
                play(eng_.data(), k, when + (int64_t)(rs_.delay() * 1e9 / from_));
                rs_.push(eng_.data(), k);
            }
            const int got = rs_.pull(out + 2 * done, n);
            if (got < n) std::memset(out + 2 * (done + got), 0, (size_t)(n - got) * 2 * sizeof(float));
            done += n;
        }
    }

private:
    usb::Resampler rs_;
    std::vector<float> eng_;
    int from_ = 44100, to_ = 44100;
};

} // namespace tp::host
