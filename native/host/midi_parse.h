// SPDX-License-Identifier: GPL-3.0-only
// A MIDI byte stream as whole messages: running status, realtime bytes inside other messages, SysEx skipped.
#pragma once
#include <cstdint>

namespace tp::host {

class MidiParser
{
public:
    template <class F>   // f(status, d1, d2)
    void feed(const uint8_t* b, int n, F&& f)
    {
        for (int i = 0; i < n; ++i)
        {
            const uint8_t c = b[i];
            if (c >= 0xF8) { if (c != 0xF9 && c != 0xFD) f(c, 0, 0); continue; }
            if (c & 0x80)
            {
                have_ = 0;
                st_ = c == 0xF0 || c == 0xF4 || c == 0xF5 || c == 0xF7 ? 0 : c;
                if (c == 0xF6) f(c, 0, 0), st_ = 0;
                continue;
            }
            if (!st_) continue;   // (SysEx, or data without a status)
            d_[have_++] = c;
            if (have_ < need(st_)) continue;
            f(st_, d_[0], have_ > 1 ? d_[1] : 0);
            have_ = 0;
            if (st_ >= 0xF0) st_ = 0;   // (system common: no running status)
        }
    }
    void reset() { st_ = 0, have_ = 0; }

private:
    static int need(uint8_t s) { return s >= 0xF0 ? (s == 0xF2 ? 2 : 1) : (s & 0xE0) == 0xC0 ? 1 : 2; }
    uint8_t st_ = 0, d_[2] = {0, 0};
    int have_ = 0;
};

} // namespace tp::host
