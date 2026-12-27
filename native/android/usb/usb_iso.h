// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
// Isochronous transfer rules: packet status, frames per packet, feedback values, ownership of transfer blocks.
#pragma once
#include <cstddef>
#include <initializer_list>
#include <cstdint>
#include "usb_desc.h"

namespace tp::usb {

// The kernel writes Linux errno values into every packet. They are spelled out because this header is also built on
// hosts whose errno.h has other numbers (EOVERFLOW is 75 on Linux and 84 on macOS, where 84 is EILSEQ).
enum { kEnoent = 2, kEio = 5, kEagain = 11, kEbusy = 16, kExdev = 18, kEnodev = 19, kEinval = 22, kEnospc = 28, kEtime = 62, kEproto = 71, kEoverflow = 75, kEilseq = 84, kEconnreset = 104, kEshutdown = 108, kEremoteio = 121 };

enum class Packet { Ok, Missed, Babble, Error, Gone };
inline Packet classify(int status) {
  if (status >= 0) return Packet::Ok;
  switch (-status) {
    case kExdev: return Packet::Missed;                          // the controller did not serve the slot in time
    case kEoverflow: return Packet::Babble;
    case kEnodev: case kEshutdown: case kEconnreset: case kEnoent: return Packet::Gone;
    default: return Packet::Error;                               // a bus hiccup costs a packet, not the stream
  }
}

// Which slot of a ring a reaped block came from, -1 for a stranger. The descriptor outlives a pump, so a block that an
// earlier pump left behind can come back: it must be ignored, never touched.
inline int slotIndex(const void* p, const void* base, size_t bytes, size_t stride) {
  auto a = static_cast<const uint8_t*>(p), b = static_cast<const uint8_t*>(base);
  if (!a || !b || !stride || a < b || a >= b + bytes || size_t(a - b) % stride) return -1;
  return int(size_t(a - b) / stride);
}

// Frames per packet as Q32: exact for every rate, a 60 minute session does not lose a frame.
inline uint64_t nominalStep(int rate, int us) { return (uint64_t(uint32_t(rate)) * uint32_t(us) << 32) / 1000000u; }

// Explicit feedback: frames per (micro)frame, 10.14 in 3 bytes at full speed, 16.16 in 4 bytes at high speed. Devices are
// known to send the other format, so the value is shifted until it is near the nominal rate, as the Linux driver does.
struct Feedback {
  int shift = -99;                                               // found with the first plausible value
  // unit = nominal frames per (micro)frame in Q16. Returns the value in Q16, 0 = unusable.
  uint32_t decode(const uint8_t* p, int len, uint32_t unit) {
    if (len < 3 || !unit) return 0;
    uint32_t f = len >= 4 ? uint32_t(u16(p)) | uint32_t(u16(p + 2)) << 16 : uint32_t(u24(p)); if (len >= 4) f &= 0x0FFFFFFF; if (!f) return 0;
    auto at = [&](int s) { return s >= 0 ? uint64_t(f) << s : uint64_t(f) >> -s; };
    auto ok = [&](uint64_t v) { return v >= unit - unit / 8 && v <= uint64_t(unit) + unit / 8; };
    if (shift != -99 && ok(at(shift))) return uint32_t(at(shift));
    for (int s : {len >= 4 ? 0 : 2, 0, 2, -2, 1, -1, 3, -3, 4, -4}) if (ok(at(s))) { shift = s; return uint32_t(at(s)); }
    return 0;
  }
};

// Spreads n frames over a transfer. `like` holds the packet sizes to repeat (what the input just delivered), or null for an even spread.
inline bool spreadFrames(int n, int packets, int cap, const int* like, int* out) {
  if (n > packets * cap) return false;
  int left = n;
  for (int k = 0; k < packets; ++k) {
    int f = like ? like[k] : int(int64_t(n) * (k + 1) / packets - int64_t(n) * k / packets);
    out[k] = f > cap ? cap : f > left ? left : f; left -= out[k];
  }
  for (int k = 0; k < packets && left > 0; ++k) { int a = cap - out[k]; if (a > left) a = left; out[k] += a; left -= a; }
  return true;
}

}  // namespace tp::usb
