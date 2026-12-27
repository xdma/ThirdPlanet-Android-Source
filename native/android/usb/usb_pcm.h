// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
// Samples on the wire <-> float. UAC stores samples left-justified in the subslot, so the scale depends on the subslot
// size only: a 24 bit sample in a 4 byte subslot is already scaled like a 32 bit one (UAC2 2.3.1.5).
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include "usb_desc.h"

namespace tp::usb {

inline int32_t readSubslot(const uint8_t* p, int bytes) { uint32_t r = 0; for (int b = 0; b < bytes; ++b) r |= uint32_t(p[b]) << (8 * b + 32 - 8 * bytes); return int32_t(r); }      // full 32 bit scale
inline void writeSubslot(uint8_t* p, int bytes, int32_t v) { uint32_t r = uint32_t(v); for (int b = 0; b < bytes; ++b) p[b] = uint8_t(r >> (8 * b)); }
inline int32_t toCode(float v, int bytes) {
  if (!(v == v)) return 0;                                       // NaN is silence, not full scale
  double full = double(1LL << (8 * bytes - 1)), x = std::nearbyint(double(v) * full); return int32_t(x > full - 1 ? full - 1 : x < -full ? -full : x);
}
// First channel of a pair. A mono stream has only channel 0, a pair outside the device falls back to the first one.
inline int pairStart(int pair, int ch) { return pair > 0 && 2 * pair + 1 < ch ? 2 * pair : 0; }

// Reads one pair of `frames` interleaved device frames.
inline void unpackPair(const uint8_t* src, int frames, const Stream& s, int pair, float* dst) {
  int a = pairStart(pair, s.ch), b = s.ch > 1 ? a + 1 : a, fb = s.frameBytes(); const float k = 1.0f / 2147483648.0f;
  for (int i = 0; i < frames; ++i, src += fb) { dst[2 * i] = float(readSubslot(src + a * s.sub, s.sub)) * k; dst[2 * i + 1] = float(readSubslot(src + b * s.sub, s.sub)) * k; }
}
// Writes a pair and silence to every other channel: the buffers are reused, an untouched channel would repeat old audio forever.
inline void packPair(const float* src, int frames, const Stream& s, int pair, uint8_t* dst) {
  int a = pairStart(pair, s.ch) * s.sub, fb = s.frameBytes(); memset(dst, 0, size_t(frames) * size_t(fb));
  for (int i = 0; i < frames; ++i, dst += fb) {
    if (s.ch == 1) { writeSubslot(dst, s.sub, toCode(0.5f * (src[2 * i] + src[2 * i + 1]), s.sub)); continue; }
    writeSubslot(dst + a, s.sub, toCode(src[2 * i], s.sub)); writeSubslot(dst + a + s.sub, s.sub, toCode(src[2 * i + 1], s.sub));
  }
}

}  // namespace tp::usb
