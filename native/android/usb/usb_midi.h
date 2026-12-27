// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
// USB-MIDI 1.0: four byte event packets and the MIDIStreaming descriptors. Pure code, ported from the GRAINS app.
#pragma once
#include <cstdint>
#include "usb_desc.h"

namespace tp::usb {

struct MidiPort { int iface = -1, epIn = 0, epOut = 0, maxIn = 0, maxOut = 0, cablesIn = 0, cablesOut = 0; bool valid() const { return iface >= 0 && (epIn || epOut); } };

// The first MIDIStreaming interface with a bulk (or interrupt) endpoint.
inline MidiPort parseMidiPort(const uint8_t* d, int n, int config = 0) {
  MidiPort r; bool in = false, here = true, any = false; int last = 0;
  for (int i = 0; d && i + 1 < n;) {
    int len = d[i]; if (len < 2 || i + len > n) break;
    const uint8_t* p = d + i; i += len;
    if (p[1] == 0x02 && len >= 6) { here = config ? p[5] == config : !any; any = true; }
    if (!here) continue;
    if (p[1] == 0x04) { if (r.valid()) break; in = len >= 9 && p[5] == 1 && p[6] == 3 && p[3] == 0; r = MidiPort(); if (in) r.iface = p[2]; last = 0; }
    else if (in && p[1] == 0x05 && len >= 7 && (p[3] & 3) >= 2) {
      last = p[2]; int m = u16(p + 4) & 0x7FF;
      if (last & 0x80) { if (!r.epIn) { r.epIn = last; r.maxIn = m; r.cablesIn = 1; } else last = 0; } else if (!r.epOut) { r.epOut = last; r.maxOut = m; r.cablesOut = 1; } else last = 0;
    } else if (in && p[1] == 0x25 && len >= 4 && p[2] == 1 && last && p[3] > 0) (last & 0x80 ? r.cablesIn : r.cablesOut) = p[3] > 16 ? 16 : p[3];
  }
  return r.valid() ? r : MidiPort();
}

inline int midiPacketBytes(int cin) { static const uint8_t k[16] = {0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1}; return k[cin & 15]; }

// sink(cable, bytes, count) for every packet. A partial packet at the end is dropped.
template <class F> inline int decodeMidi(const uint8_t* b, int n, F&& sink) {
  int k = 0; for (int i = 0; i + 4 <= n; i += 4) { int c = midiPacketBytes(b[i] & 15); if (c) { sink(b[i] >> 4, b + i + 1, c); ++k; } } return k;
}

// MIDI bytes -> packets of one cable. Keeps its state between calls, so a long SysEx may arrive in pieces.
class MidiEncoder {
  uint8_t st_ = 0, d_[3] = {0, 0, 0}; int have_ = 0, need_ = 0; bool syx_ = false;
 public:
  // out must hold 4 bytes per input byte. Returns the bytes written.
  int encode(int cable, const uint8_t* b, int n, uint8_t* out) {
    int w = 0; auto put = [&](int cin, int x, int y, int z) { out[w++] = uint8_t(cable << 4 | cin); out[w++] = uint8_t(x); out[w++] = uint8_t(y); out[w++] = uint8_t(z); };
    for (int i = 0; i < n; ++i) {
      uint8_t c = b[i];
      if (c >= 0xF8) { put(15, c, 0, 0); continue; }
      if (syx_) {
        if (c < 0x80 || c == 0xF7) { d_[have_++] = c; if (c == 0xF7) { put(4 + have_, d_[0], have_ > 1 ? d_[1] : 0, have_ > 2 ? d_[2] : 0); syx_ = false; have_ = 0; st_ = 0; } else if (have_ == 3) { put(4, d_[0], d_[1], d_[2]); have_ = 0; } continue; }
        syx_ = false; have_ = 0;                                   // another status ends an unfinished SysEx
      }
      if (c & 0x80) {
        have_ = 0; st_ = c;
        if (c == 0xF0) { syx_ = true; d_[have_++] = c; } else if (c == 0xF6) { put(5, c, 0, 0); st_ = 0; }
        else if (c >= 0xF0) { need_ = c == 0xF2 ? 2 : c == 0xF1 || c == 0xF3 ? 1 : 0; if (!need_) st_ = 0; } else need_ = (c & 0xE0) == 0xC0 ? 1 : 2;
        continue;
      }
      if (!st_) continue;
      d_[have_++] = c;
      if (have_ == need_) { put(st_ >= 0xF0 ? (need_ == 1 ? 2 : 3) : st_ >> 4, st_, d_[0], need_ > 1 ? d_[1] : 0); have_ = 0; if (st_ >= 0xF0) st_ = 0; }      // channel messages keep the running status
    }
    return w;
  }
};

}  // namespace tp::usb
