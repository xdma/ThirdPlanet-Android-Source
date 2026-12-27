// SPDX-License-Identifier: GPL-3.0-only
// The feedback guard. A device or an app that hands on what it hears sends the layers' notes back, and the Lead would play
// them again. The MPC port's guard (midi_out.h) counts from when a note was made; here a note leaves when it is heard, a
// whole output buffer later, so this one compares times: an echo comes in no sooner than the note was made (an app may hand it on
// before its time) and not much later than it was heard. The rules are the port's: a note-on is an echo if channel, note and velocity are those of one just sent, each once; a note-off only
// after such a note-on, and only if a note-off was sent too: any other is a player's and gets through. The audio thread's.
#pragma once
#include <cstdint>

namespace tp::host {

class EchoGuard
{
public:
    static constexpr int64_t kLate = 80000000;   // ns after the time it was heard at

    void sent(int64_t made, int64_t ns, uint8_t st, uint8_t note, uint8_t velocity)
    {
        const uint8_t type = st & 0xF0;
        if (type != 0x90 && type != 0x80) return;
        const bool on = type == 0x90 && velocity != 0;
        slot_[next_++ % kSlots] = Slot{made, ns, (uint8_t)((on ? 0x90 : 0x80) | (st & 15)), note, on ? velocity : (uint8_t)0};
        last_ = ns;
    }
    bool isEcho(int64_t ns, uint8_t st, uint8_t note, uint8_t velocity)
    {
        const uint8_t type = st & 0xF0, ch = st & 15;
        if ((type != 0x90 && type != 0x80) || ch > 3 || note > 127) return false;
        const bool on = type == 0x90 && velocity != 0;
        if (!on)
        {
            if (!dropped_[ch][note]) return false;
            --dropped_[ch][note];   // (it uses that note-on up, echo or not)
        }
        if (ns - last_ > kLate) return false;
        for (Slot& s : slot_)
            if (s.st == ((on ? 0x90 : 0x80) | ch) && s.note == note && (!on || s.velocity == velocity) && ns >= s.made && ns <= s.ns + kLate)
            {
                s.st = 0;
                if (on && dropped_[ch][note] < 255) ++dropped_[ch][note];
                return true;
            }
        return false;
    }
    // The note-offs still to come are forgotten: the one that comes now is a player's.
    void forget()
    {
        for (auto& c : dropped_)
            for (uint8_t& n : c) n = 0;
    }

private:
    static constexpr uint32_t kSlots = 256;
    struct Slot { int64_t made, ns; uint8_t st, note, velocity; } slot_[kSlots] = {};
    uint32_t next_ = 0;
    int64_t last_ = INT64_MIN / 2;
    uint8_t dropped_[4][128] = {};
};

} // namespace tp::host
