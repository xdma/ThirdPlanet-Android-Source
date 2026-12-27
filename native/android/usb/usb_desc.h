// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
// USB Audio Class descriptors: finds the stream interfaces of a device and plans how to drive it.
// Pure code without Android headers. Ported from the GRAINS app and extended: UAC1, explicit feedback, clock lookup,
// different formats for the two directions, output without input.
#pragma once
#include <cstdint>
#include <cstring>

namespace tp::usb {

enum { kSyncNone = 0, kSyncAsync = 1, kSyncAdaptive = 2, kSyncSync = 3 };

struct Endpoint {
  int address = 0, attributes = 0, maxPacket = 0, interval = 0, synch = 0;       // maxPacket is the real byte count (high bandwidth multiplier applied)
  bool input() const { return address & 0x80; }
  bool iso() const { return (attributes & 3) == 1; }
  int sync() const { return attributes >> 2 & 3; }
  int usage() const { return attributes >> 4 & 3; }                              // 0 data, 1 feedback, 2 implicit feedback data
};

struct Alt {
  int iface = -1, alt = -1, uac = 2, terminal = 0, channels = 0, subslot = 0, bits = 0; bool pcm = false, rateCtl = false;
  int rates[12] = {0}, rateCount = 0, rateMin = 0, rateMax = 0;                  // UAC1 only: a list or a range
  Endpoint ep, fb;
  bool streamable() const { return alt > 0 && channels > 0 && channels <= 64 && subslot >= 1 && subslot <= 4 && bits >= 1 && bits <= subslot * 8 && pcm && ep.address && ep.iso() && ep.maxPacket > 0; }
  bool supports(int rate) const {
    if (uac != 1 || (!rateCount && !rateMax)) return true;
    if (rateMax) return rate >= rateMin && rate <= rateMax;
    for (int i = 0; i < rateCount; ++i) if (rates[i] == rate) return true;
    return false;
  }
};

struct Descriptors {
  static constexpr int kMaxAlts = 48, kMaxEntities = 48;
  bool ok = false; int vendor = 0, product = 0, bcdUsb = 0, ep0 = 0, uac = 1, acIface = -1, alts = 0, entities = 0;
  Alt alt[kMaxAlts];
  // UAC2 clock topology: 'S' source, 'X' selector, 'M' multiplier, 'T' terminal; src = first clock (or the clock of a terminal)
  struct Entity { char kind; int id, src, controls; uint8_t pins[4]; } entity[kMaxEntities];      // pins: of a selector
  const Entity* find(int id, bool clock) const { for (int i = 0; i < entities; ++i) if (entity[i].id == id && (entity[i].kind != 'T') == clock) return &entity[i]; return nullptr; }
  // Clock source behind a terminal, or the first one of the device when the links lead nowhere.
  // sel receives the selector on the way, if there is one: which of its pins is on, only the device knows.
  const Entity* sourceOf(int id, const Entity** sel = nullptr) const {
    for (int k = 0; k < 6 && id; ++k) { const Entity* e = find(id, true); if (!e) break; if (e->kind == 'S') return e; if (e->kind == 'X' && sel && !*sel) *sel = e; id = e->src; }
    return nullptr;
  }
  const Entity* clockOf(int terminal, const Entity** sel = nullptr) const {
    const Entity* t = find(terminal, false); if (const Entity* s = sourceOf(t ? t->src : 0, sel)) return s;
    for (int i = 0; i < entities; ++i) if (entity[i].kind == 'S') return &entity[i];
    return nullptr;
  }
};

inline int u16(const uint8_t* p) { return p[0] | p[1] << 8; }
inline int u24(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16; }

// Device descriptor + all configurations, as UsbDeviceConnection.getRawDescriptors() returns them. Only the active one counts,
// config is its number, 0 = the first one.
inline Descriptors parseDescriptors(const uint8_t* d, int n, int config = 0) {
  Descriptors r; if (!d || n <= 0) return r;
  bool here = true, any = false;
  Alt* cur = nullptr; bool control = false; Endpoint* last = nullptr;
  for (int i = 0; i < n;) {
    int len = d[i]; if (len < 2 || i + len > n) return r;           // a damaged blob is refused as a whole
    const uint8_t* p = d + i; i += len;
    if (p[1] == 0x02 && len >= 6) { here = config ? p[5] == config : !any; any = true; cur = nullptr; control = false; last = nullptr; }
    if (!here) continue;
    switch (p[1]) {
      case 0x01: if (len >= 12) { r.bcdUsb = u16(p + 2); r.ep0 = p[7]; r.vendor = u16(p + 8); r.product = u16(p + 10); } break;
      case 0x04: {
        cur = nullptr; control = false; last = nullptr; if (len < 9 || p[5] != 1) break;
        int proto = p[7];
        if (p[6] == 1) {
          // Elektron boxes head their MIDI function with a second, UAC1 AudioControl interface. The UAC2 one is the audio, whatever the order.
          bool up = proto == 0x20 && r.uac != 2;
          if (r.acIface >= 0 && !up) break;
          r.acIface = p[2]; r.uac = proto == 0x20 ? 2 : 1; r.entities = 0; control = true;
        } else if (p[6] == 2 && r.alts < Descriptors::kMaxAlts) { cur = &r.alt[r.alts++]; *cur = Alt(); cur->iface = p[2]; cur->alt = p[3]; cur->uac = proto == 0x20 ? 2 : 1; }
        break;
      }
      case 0x05: {
        last = nullptr; if (len < 7 || !cur) break;
        Endpoint e; e.address = p[2]; e.attributes = p[3]; int w = u16(p + 4); e.maxPacket = (w & 0x7FF) * (1 + (w >> 11 & 3)); e.interval = p[6]; if (len >= 9) e.synch = p[8];
        if (!e.iso()) break;
        // Feedback endpoints: marked by the usage bits, or (UAC1 is older than those bits) the input endpoint beside an output one.
        bool fb = e.usage() == 1 || (cur->ep.address && !cur->ep.input() && e.input());
        if (fb) { if (!cur->fb.address) cur->fb = e; } else if (!cur->ep.address) { cur->ep = e; last = &cur->ep; }
        break;
      }
      case 0x25: if (cur && last && len >= 4 && p[2] == 1 && cur->uac == 1) cur->rateCtl = p[3] & 1; break;
      case 0x24: {
        if (len < 3) break;
        if (control && r.uac == 2 && r.entities < Descriptors::kMaxEntities) {
          auto add = [&](char k, int id, int src, int c) { r.entity[r.entities++] = {k, id, src, c, {0, 0, 0, 0}}; };
          if (p[2] == 0x0A && len >= 6) add('S', p[3], 0, p[5]);
          else if (p[2] == 0x0B && len >= 6 && p[4] > 0) { add('X', p[3], p[5], 0); for (int k = 0; k < 4 && k < p[4] && 5 + k < len; ++k) r.entity[r.entities - 1].pins[k] = p[5 + k]; }
          else if (p[2] == 0x0C && len >= 5) add('M', p[3], p[4], 0);
          else if (p[2] == 0x02 && len >= 8) add('T', p[3], p[7], 0);
          else if (p[2] == 0x03 && len >= 9) add('T', p[3], p[8], 0);
        }
        if (!cur) break;
        if (p[2] == 1) {
          if (len >= 4) cur->terminal = p[3];
          if (cur->uac == 2) { if (len >= 11) { cur->pcm = p[6] & 1; cur->channels = p[10]; } } else if (len >= 7) cur->pcm = u16(p + 5) == 1;
        } else if (p[2] == 2 && len >= 6 && p[3] == 1) {
          if (cur->uac == 2) { cur->subslot = p[4]; cur->bits = p[5]; }
          else if (len >= 8) {
            cur->channels = p[4]; cur->subslot = p[5]; cur->bits = p[6]; int k = p[7];
            if (k == 0 && len >= 14) { cur->rateMin = u24(p + 8); cur->rateMax = u24(p + 11); }
            for (int j = 0; j < k && 8 + 3 * j + 3 <= len && cur->rateCount < 12; ++j) cur->rates[cur->rateCount++] = u24(p + 8 + 3 * j);
          }
        }
        break;
      }
      default: break;
    }
  }
  r.ok = true; return r;
}

inline int packetUs(bool high, int interval) { interval = interval < 1 ? 1 : interval > 16 ? 16 : interval; return high ? 125 << (interval - 1) : 1000 << (interval - 1); }

// One direction of the stream.
struct Stream {
  int iface = -1, alt = 0, ep = 0, ch = 0, sub = 0, bits = 0, maxPacket = 0, interval = 1;
  bool on() const { return ep != 0; }
  int frameBytes() const { return ch * sub; }
};
struct Plan {
  int fd = -1, acIface = -1; Stream in, out; int outSync = 0, fbEp = 0, fbMax = 0, fbInterval = 1, rate = 0; bool high = true; int clockId = 0; bool clockWritable = false; int uac = 2, rateCtl = 0;
  int clockSel = 0, clockPins = 0;          // selector: its id | writable clocks << 8, and the clock behind each of four pins, one byte each
  static constexpr int kSize = 30;           // the same order is written down in Usb.kt
  void toInts(int* a) const {
    int v[kSize] = {fd, acIface, in.iface, in.alt, in.ep, in.ch, in.sub, in.bits, in.maxPacket, in.interval, out.iface, out.alt, out.ep, out.ch, out.sub, out.bits, out.maxPacket, out.interval,
                    outSync, fbEp, fbMax, fbInterval, rate, high, clockId, clockWritable, uac, rateCtl, clockSel, clockPins};
    memcpy(a, v, sizeof v);
  }
  static Plan fromInts(const int* a, int n) {
    Plan p; if (!a || n != kSize) return p;
    p.fd = a[0]; p.acIface = a[1]; p.in = {a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9]}; p.out = {a[10], a[11], a[12], a[13], a[14], a[15], a[16], a[17]};
    p.outSync = a[18]; p.fbEp = a[19]; p.fbMax = a[20]; p.fbInterval = a[21]; p.rate = a[22]; p.high = a[23] != 0; p.clockId = a[24]; p.clockWritable = a[25] != 0; p.uac = a[26]; p.rateCtl = a[27]; p.clockSel = a[28]; p.clockPins = a[29]; return p;
  }
  static bool fits(const Stream& s, int rate, bool high) {      // the largest packet the rate asks for must fit, else the device would starve
    if (s.frameBytes() <= 0) return false;
    int us = packetUs(high, s.interval); int64_t peak = (int64_t(rate) * us + 999999) / 1000000; return us <= 8000 && int64_t(s.maxPacket / s.frameBytes()) >= peak;
  }
  bool valid() const {
    auto ok = [&](const Stream& s, bool input) { return s.iface >= 0 && s.alt > 0 && ((s.ep & 0x80) != 0) == input && s.ch > 0 && s.ch <= 64 && s.sub >= 1 && s.sub <= 4 && s.bits >= 1 && s.bits <= s.sub * 8 && fits(s, rate, high); };
    return fd > 0 && rate >= 8000 && rate <= 384000 && out.on() && ok(out, false) && (!in.on() || ok(in, true));
  }
};

// speed: 0 unknown, 2 full, 3 or more high (values of USBDEVFS_GET_SPEED).
// Without the ioctl: a packet every bInterval = 1 that can carry a whole millisecond of audio belongs to a full speed device.
inline bool guessHighSpeed(const Descriptors& d, int speed) {
  if (speed >= 3) return true;
  if (speed == 1 || speed == 2) return false;
  if (d.bcdUsb < 0x0200 || d.ep0 < 64) return d.ep0 == 9;
  for (int i = 0; i < d.alts; ++i) { const Alt& a = d.alt[i]; if (a.streamable()) return !(a.uac == 1 && a.ep.interval == 1 && a.ep.maxPacket / (a.channels * a.subslot) >= 44); }
  return true;
}

inline bool planStream(const Descriptors& d, bool input, int rate, bool high, Stream& s, const Alt** used) {
  const Alt* best = nullptr;
  for (int i = 0; i < d.alts; ++i) {
    const Alt& a = d.alt[i]; if (!a.streamable() || a.ep.input() != input || !a.supports(rate) || (d.uac == 2) != (a.uac == 2)) continue;
    Stream t{a.iface, a.alt, a.ep.address, a.channels, a.subslot, a.bits, a.ep.maxPacket, a.ep.interval < 1 ? 1 : a.ep.interval}; if (!Plan::fits(t, rate, high)) continue;
    // most channels (the user picks the pair), then the best resolution, then the first setting
    if (best && !(a.channels > best->channels || (a.channels == best->channels && a.bits > best->bits))) continue;
    best = &a; s = t;
  }
  if (used) *used = best;
  return best != nullptr;
}

// Plans the output and, when wanted and possible at the same rate, the input. false: nothing here can be played.
// prefer: the rate tried first. The engine's own: nothing has to be converted then.
inline bool planDevice(const Descriptors& d, int speed, bool wantInput, Plan& p, int prefer = 44100) {
  if (!d.ok) return false;
  p.high = guessHighSpeed(d, speed); p.uac = d.uac; p.acIface = d.acIface;
  const int kRates[] = {prefer, 44100, 48000, 88200, 96000, 176400, 192000, 32000};
  for (int rate : kRates) {
    const Alt *o = nullptr, *i = nullptr; if (!planStream(d, false, rate, p.high, p.out, &o)) continue;
    p.rate = rate; p.outSync = o->ep.sync(); p.fbEp = o->fb.address; p.fbMax = o->fb.maxPacket; p.fbInterval = o->fb.interval < 1 ? 1 : o->fb.interval; p.rateCtl = o->rateCtl ? 2 : 0;
    if (wantInput && planStream(d, true, rate, p.high, p.in, &i)) p.rateCtl |= i->rateCtl ? 1 : 0; else p.in = Stream();
    if (d.uac == 2) {
      const Descriptors::Entity* sel = nullptr; const auto *co = d.clockOf(o->terminal, &sel), *ci = i ? d.clockOf(i->terminal) : nullptr;
      if (co) { p.clockId = co->id; p.clockWritable = (co->controls & 3) == 3; }
      p.clockSel = p.clockPins = 0;
      if (co && sel) { p.clockSel = sel->id; for (int k = 0; k < 4; ++k) if (const auto* s = d.sourceOf(sel->pins[k])) { p.clockPins = int(uint32_t(p.clockPins) | uint32_t(s->id & 255) << (8 * k)); if ((s->controls & 3) == 3) p.clockSel |= 256 << k; } }
      if (co && ci && ci->id != co->id) p.in = Stream();         // two clocks: the input cannot pace the output
    }
    return true;
  }
  return false;
}

// This app only plays. The input of the device is opened for one reason: an asynchronous output without a feedback endpoint
// tells its clock through its input alone (implicit feedback).
inline bool planOutput(const Descriptors& d, int speed, Plan& p) {
  if (!planDevice(d, speed, false, p)) return false;
  if (p.outSync == kSyncAsync && !p.fbEp) { Plan q; if (planDevice(d, speed, true, q) && q.in.on()) p = q; }
  return true;
}

}  // namespace tp::usb
