// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
// Tests of the USB driver: descriptors, sample formats, packet rules, resampler, MIDI packets, and the whole pump against a
// simulated device in virtual time. Runs on Android or Linux without hardware. The engine side runs at 44100 Hz.
#include <unistd.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <mutex>
#include <new>
#include <string>
#include <vector>
#include "../android/usb/resampler.h"
#include "../android/usb/usb_midi.h"
#include "../android/usb/usb_pcm.h"
#include "../android/usb/usb_pump.h"
using namespace tp::usb;

static int gPass = 0, gFail = 0;
#define CHECK(c, ...) do { bool ok_ = (c); ok_ ? ++gPass : ++gFail; printf("%s  ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); if (!ok_) printf("   [%s:%d]", "tests/usb_tests.cpp", __LINE__); printf("\n"); } while (0)

// Allocations are counted on threads that asked for it: the pump thread does so in its first render call.
static thread_local bool tCount = false; static std::atomic<int> gAllocs{0};
void* operator new(size_t n) { if (tCount) ++gAllocs; if (void* p = malloc(n ? n : 1)) return p; abort(); }
void* operator new[](size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { if (tCount && p) ++gAllocs; free(p); }
void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete(void* p, size_t) noexcept { operator delete(p); }
void operator delete[](void* p, size_t) noexcept { operator delete(p); }

// ---- fixtures ----------------------------------------------------------------------------------
// Read from real devices: Akai MPC Live III (its clock runs at 44100) and Elektron Digitakt II.
static const uint8_t kMpcLive3[] = {
    0x12, 0x01, 0x00, 0x02, 0xEF, 0x02, 0x01, 0x40, 0xE8, 0x09, 0x58, 0x00, 0x05, 0x01, 0x01, 0x02, 0x03, 0x01, 0x09, 0x02, 0x27, 0x01, 0x03, 0x01,
    0x00, 0xC0, 0x00, 0x08, 0x0B, 0x00, 0x03, 0x01, 0x00, 0x20, 0x02, 0x09, 0x04, 0x00, 0x00, 0x00, 0x01, 0x01, 0x20, 0x02, 0x09, 0x24, 0x01, 0x00,
    0x02, 0x08, 0x9F, 0x00, 0x00, 0x08, 0x24, 0x0A, 0x05, 0x01, 0x05, 0x00, 0x02, 0x11, 0x24, 0x02, 0x01, 0x01, 0x01, 0x00, 0x05, 0x08, 0x00, 0x00,
    0x00, 0x00, 0x04, 0x00, 0x00, 0x02, 0x2A, 0x24, 0x06, 0x06, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x0C, 0x24, 0x03, 0x02, 0x01, 0x03, 0x00, 0x06, 0x05, 0x00, 0x00, 0x02, 0x11, 0x24, 0x02, 0x03, 0x01, 0x02, 0x00, 0x05, 0x08, 0x00, 0x00, 0x00,
    0x00, 0x0C, 0x00, 0x00, 0x02, 0x2A, 0x24, 0x06, 0x07, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x0C,
    0x24, 0x03, 0x04, 0x01, 0x01, 0x00, 0x07, 0x05, 0x00, 0x00, 0x02, 0x09, 0x04, 0x01, 0x00, 0x00, 0x01, 0x02, 0x20, 0x02, 0x09, 0x04, 0x01, 0x01,
    0x01, 0x01, 0x02, 0x20, 0x02, 0x10, 0x24, 0x01, 0x01, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x04, 0x06, 0x24, 0x02,
    0x01, 0x04, 0x20, 0x07, 0x05, 0x01, 0x05, 0xE0, 0x00, 0x01, 0x08, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x04, 0x02, 0x00, 0x00, 0x01,
    0x02, 0x20, 0x02, 0x09, 0x04, 0x02, 0x01, 0x01, 0x01, 0x02, 0x20, 0x02, 0x10, 0x24, 0x01, 0x04, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x08, 0x00,
    0x00, 0x00, 0x00, 0x0C, 0x06, 0x24, 0x02, 0x01, 0x04, 0x20, 0x07, 0x05, 0x81, 0x25, 0xE0, 0x00, 0x01, 0x08, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x00,
};
static const uint8_t kDigitaktII[] = {
    0x12, 0x01, 0x00, 0x02, 0xEF, 0x02, 0x01, 0x40, 0x35, 0x19, 0x2B, 0x10, 0x01, 0x00, 0x01, 0x02, 0x03, 0x01, 0x09, 0x02, 0x48, 0x01, 0x05, 0x01,
    0x00, 0xC0, 0x03, 0x08, 0x0B, 0x00, 0x03, 0x01, 0x00, 0x20, 0x00, 0x09, 0x04, 0x00, 0x00, 0x00, 0x01, 0x01, 0x20, 0x00, 0x09, 0x24, 0x01, 0x00,
    0x02, 0x08, 0x5D, 0x00, 0x00, 0x08, 0x24, 0x0A, 0x01, 0x01, 0x01, 0x00, 0x00, 0x11, 0x24, 0x02, 0x03, 0x01, 0x01, 0x00, 0x01, 0x02, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x11, 0x24, 0x02, 0x05, 0x02, 0x06, 0x00, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C,
    0x24, 0x03, 0x04, 0x01, 0x03, 0x00, 0x02, 0x01, 0x00, 0x00, 0x00, 0x0C, 0x24, 0x03, 0x06, 0x01, 0x01, 0x00, 0x05, 0x01, 0x00, 0x00, 0x00, 0x12,
    0x24, 0x06, 0x02, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x04, 0x01, 0x00, 0x00, 0x01, 0x02,
    0x20, 0x00, 0x09, 0x04, 0x01, 0x01, 0x02, 0x01, 0x02, 0x20, 0x00, 0x10, 0x24, 0x01, 0x03, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x06, 0x24, 0x02, 0x01, 0x04, 0x20, 0x07, 0x05, 0x03, 0x05, 0x38, 0x00, 0x01, 0x08, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x07, 0x05, 0x82, 0x11, 0x04, 0x00, 0x01, 0x09, 0x04, 0x02, 0x00, 0x00, 0x01, 0x02, 0x20, 0x00, 0x09, 0x04, 0x02, 0x01, 0x01, 0x01, 0x02, 0x20,
    0x00, 0x10, 0x24, 0x01, 0x06, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x24, 0x02, 0x01, 0x04, 0x20, 0x07,
    0x05, 0x83, 0x25, 0x38, 0x00, 0x01, 0x08, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x04, 0x03, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x09,
    0x24, 0x01, 0x00, 0x01, 0x09, 0x00, 0x01, 0x04, 0x09, 0x04, 0x04, 0x00, 0x02, 0x01, 0x03, 0x00, 0x00, 0x07, 0x24, 0x01, 0x00, 0x01, 0x41, 0x00,
    0x06, 0x24, 0x02, 0x01, 0x01, 0x00, 0x06, 0x24, 0x02, 0x02, 0x02, 0x00, 0x09, 0x24, 0x03, 0x01, 0x03, 0x01, 0x02, 0x01, 0x00, 0x09, 0x24, 0x03,
    0x02, 0x04, 0x01, 0x01, 0x01, 0x00, 0x09, 0x05, 0x01, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x05, 0x25, 0x01, 0x01, 0x01, 0x09, 0x05, 0x81, 0x02,
    0x00, 0x02, 0x00, 0x00, 0x00, 0x05, 0x25, 0x01, 0x01, 0x03,
};

using Blob = std::vector<uint8_t>;
static void add(Blob& b, std::initializer_list<int> d) { b.push_back(uint8_t(d.size() + 1)); for (int x : d) b.push_back(uint8_t(x)); }      // the length byte is put in front
static Blob head(int bcd, int ep0) { Blob b; add(b, {1, bcd & 255, bcd >> 8, 0, 0, 0, ep0, 0x34, 0x12, 0x78, 0x56, 0, 1, 0, 0, 0, 1}); add(b, {2, 0, 0, 3, 1, 0, 0x80, 50}); return b; }
// UAC1 headset at full speed: adaptive stereo output 16 bit at 44100/48000, mono input at 48000.
static Blob uac1Headset() {
  Blob b = head(0x0110, 64); add(b, {4, 0, 0, 0, 1, 1, 0, 0}); add(b, {0x24, 1, 0, 1, 40, 0, 2, 1, 2});
  add(b, {4, 1, 0, 0, 1, 2, 0, 0}); add(b, {4, 1, 1, 1, 1, 2, 0, 0}); add(b, {0x24, 1, 1, 1, 1, 0}); add(b, {0x24, 2, 1, 2, 2, 16, 2, 0x44, 0xAC, 0, 0x80, 0xBB, 0}); add(b, {5, 0x01, 0x09, 0xC8, 0, 1, 0, 0}); add(b, {0x25, 1, 1, 1, 1, 0});
  add(b, {4, 2, 0, 0, 1, 2, 0, 0}); add(b, {4, 2, 1, 1, 1, 2, 0, 0}); add(b, {0x24, 1, 4, 1, 1, 0}); add(b, {0x24, 2, 1, 1, 2, 16, 1, 0x80, 0xBB, 0}); add(b, {5, 0x82, 0x05, 0x64, 0, 1, 0, 0}); add(b, {0x25, 1, 1, 0, 0, 0}); return b;
}
// UAC1 interface at full speed: asynchronous 24 bit output with a feedback endpoint that has no usage bits, no input.
static Blob uac1Async() {
  Blob b = head(0x0110, 64); add(b, {4, 0, 0, 0, 1, 1, 0, 0}); add(b, {4, 1, 0, 0, 1, 2, 0, 0}); add(b, {4, 1, 1, 2, 1, 2, 0, 0}); add(b, {0x24, 1, 1, 1, 1, 0}); add(b, {0x24, 2, 1, 2, 3, 24, 0, 0x40, 0x1F, 0, 0x00, 0x77, 1});
  add(b, {5, 0x01, 0x05, 0x46, 2, 1, 0, 0x81}); add(b, {0x25, 1, 1, 0, 0, 0}); add(b, {5, 0x81, 0x01, 3, 0, 1, 2, 0}); return b;
}
// UAC2 interface with many channels: 8 out (24 bit in 4 bytes, explicit feedback), 10 in (24 bit in 3 bytes), a clock selector.
static Blob uac2Multi() {
  Blob b = head(0x0200, 64); add(b, {4, 0, 0, 0, 1, 1, 0x20, 0}); add(b, {0x24, 1, 0, 2, 8, 60, 0, 0}); add(b, {0x24, 0x0A, 41, 3, 7, 0, 0}); add(b, {0x24, 0x0A, 42, 0, 1, 0, 0}); add(b, {0x24, 0x0B, 40, 2, 41, 42, 3, 0});
  add(b, {0x24, 2, 1, 1, 1, 0, 40, 8, 0, 0, 0, 0, 0, 0, 0, 0}); add(b, {0x24, 3, 22, 1, 1, 0, 12, 40, 0, 0, 0});
  add(b, {4, 1, 0, 0, 1, 2, 0x20, 0}); add(b, {4, 1, 1, 2, 1, 2, 0x20, 0}); add(b, {0x24, 1, 1, 0, 1, 1, 0, 0, 0, 8, 0, 0, 0, 0, 0}); add(b, {0x24, 2, 1, 4, 24}); add(b, {5, 0x01, 0x05, 0x00, 1, 1}); add(b, {0x25, 1, 0, 0, 0, 0, 0}); add(b, {5, 0x81, 0x11, 4, 0, 4});
  add(b, {4, 2, 0, 0, 1, 2, 0x20, 0}); add(b, {4, 2, 1, 1, 1, 2, 0x20, 0}); add(b, {0x24, 1, 22, 0, 1, 1, 0, 0, 0, 10, 0, 0, 0, 0, 0}); add(b, {0x24, 2, 1, 3, 24}); add(b, {5, 0x82, 0x05, 0x40, 1, 1}); add(b, {0x25, 1, 0, 0, 0, 0, 0}); return b;
}

// ---- simulated device ----------------------------------------------------------------------------
// Time is virtual: wait() jumps to the next finished transfer, so a minute of streaming takes a moment.
struct Quiet { bool was = tCount; Quiet() { tCount = false; } ~Quiet() { tCount = was; } };      // the simulation itself may allocate
struct Sim : UsbIo {
  Plan p; double ppm = 0; int dropEvery = 0, mute = 0; int64_t unplugAt = 0, limit = 0; std::vector<std::pair<int64_t, int64_t>> stalls; bool refuse = false, frozen = false; int jitterUs = 60;
  struct Job { usbdevfs_urb* u; int64_t start; }; struct Ep { std::deque<Job> q; int64_t next = 0; }; Ep in, out, fb; std::deque<usbdevfs_urb*> done;
  std::atomic<int64_t> t{1000000000}; int64_t t0 = 0; double sent = 0; uint32_t rng = 7; int submits = 0, drops = 0;
  // device side of the output: a buffer that the device clock empties
  double level = 0, low = 1e9, high = -1e9; int64_t drainAt = 0, settle = 0; bool playing = false; int64_t got = 0, holes = 0, jumps = 0; int32_t last = 0; double nsErr = 0; int64_t nsBias = 0, nsN = 0; std::vector<float> rec; bool record = false; int badOther = 0;
  std::function<int64_t(int32_t)> nsOf;
  int clockHz = 48000, oldHz = 0, slow = 0, pin = 1; bool clockFixed = false; std::vector<std::string> log;
  double hz() const { return p.rate * (1 + ppm * 1e-6); }
  int us(const Stream& s) const { return packetUs(p.high, s.interval); }
  int submit(usbdevfs_urb* u) override {
    Quiet quiet;
    if (refuse) return -ENOSPC;
    if (unplugAt && t >= unplugAt) return -ENODEV;
    for (int k = 0; k < u->number_of_packets; ++k) if (int(u->iso_frame_desc[k].length) > (u->endpoint == p.in.ep ? p.in.maxPacket : u->endpoint == p.out.ep ? p.out.maxPacket : p.fbMax)) return -EMSGSIZE;      // as usb_submit_urb() does
    ++submits; Ep& e = u->endpoint == p.in.ep ? in : u->endpoint == p.out.ep ? out : fb; int64_t now = t; if (!t0) t0 = now;
    if (e.q.empty() && e.next < now + 250000) e.next = (now / 125000 + 3) * 125000;
    int one = (u->endpoint == p.in.ep ? us(p.in) : u->endpoint == p.out.ep ? us(p.out) : packetUs(p.high, p.fbInterval)) * 1000; e.q.push_back({u, e.next}); e.next += int64_t(one) * u->number_of_packets; return 0;
  }
  int64_t endOf(const Ep& e, int one) const { return e.q.front().start + int64_t(one) * 1000 * e.q.front().u->number_of_packets; }
  int reap(void** d) override { Quiet quiet; if (done.empty()) return unplugAt && t >= unplugAt ? -ENODEV : -EAGAIN; *d = done.front(); done.pop_front(); return 0; }
  int discard(usbdevfs_urb* u) override { Quiet quiet; if (limit && t >= limit) quiet.was = false;      // the end of the thread frees its own object
    for (Ep* e : {&in, &out, &fb}) for (auto i = e->q.begin(); i != e->q.end(); ++i) if (i->u == u) { u->status = -ENOENT; done.push_back(u); e->q.erase(i); return 0; } return -EINVAL; }
  int64_t now() override { return t; }
  void drain(int64_t at) { if (playing) { level -= double(at - drainAt) * hz() / 1e9; if (at > settle) { low = std::min(low, level); high = std::max(high, level); } if (level < 0) { ++holes; level = 0; } } drainAt = at; }
  void finish(Ep& e, int kind) {
    Job j = e.q.front(); e.q.pop_front(); usbdevfs_urb* u = j.u; uint8_t* b = static_cast<uint8_t*>(u->buffer); int off = 0; u->status = 0;
    int one = kind == 0 ? us(p.in) : kind == 1 ? us(p.out) : packetUs(p.high, p.fbInterval);
    for (int k = 0; k < u->number_of_packets; ++k) {
      auto& d = u->iso_frame_desc[k]; int64_t at = j.start + int64_t(one) * 1000 * (k + 1); uint8_t* x = b + off; off += int(d.length); d.status = 0; d.actual_length = 0;
      if (kind == 0) {
        double total = std::floor(double(at - t0) * hz() / 1e9); int f = int(total - sent); sent = total; if (mute && at - t0 < int64_t(mute) * 1000000) f = 0;
        if (dropEvery && ++drops % dropEvery == 0) { d.status = unsigned(-EXDEV); continue; }
        for (int i = 0; i < f; ++i) for (int c = 0; c < p.in.ch; ++c) writeSubslot(x + (i * p.in.ch + c) * p.in.sub, p.in.sub, int32_t((c + 1) << (8 * p.in.sub - 8)));      // channel n carries the constant n/128
        d.actual_length = unsigned(f * p.in.frameBytes());
      } else if (kind == 1) {
        int f = int(d.length) / p.out.frameBytes(); d.actual_length = d.length; if (f && !playing) { playing = true; drainAt = at; level = hz() / 1000; settle = at + 200000000; } drain(at); level += f;
        for (int i = 0; i < f; ++i) {
          int32_t v = readSubslot(x + i * p.out.frameBytes(), p.out.sub) >> 8; if (record) rec.push_back(float(v) / 8388608.0f);
          for (int c = 2; c < p.out.ch; ++c) if (readSubslot(x + i * p.out.frameBytes() + c * p.out.sub, p.out.sub)) ++badOther;
          if (v) { if (last && v != last + 1) ++jumps; if (nsOf && at > settle) { double e2 = double(nsOf(v) - (at - int64_t(one) * 1000 * (f - i) / f)) / 1e3; nsErr = std::max(nsErr, std::fabs(e2)); nsBias += int64_t(e2); ++nsN; } last = v; }
        }
        got += f;
      } else { double v = hz() / (p.high ? 8000 : 1000); uint32_t q = uint32_t(v * (p.high ? 65536 : 16384) + 0.5); for (int i = 0; i < (p.high ? 4 : 3); ++i) x[i] = uint8_t(q >> (8 * i)); d.actual_length = p.high ? 4 : 3; }
    }
    done.push_back(u);
  }
  int wait(int ms) override {
    Quiet quiet;
    if (unplugAt && t >= unplugAt) return -ENODEV;
    if (!done.empty()) return 1;
    if (limit && t >= limit) { usleep(200); return 0; }
    int64_t best = INT64_MAX; auto look = [&](Ep& e, int one) { if (!e.q.empty()) best = std::min(best, endOf(e, one)); };
    if (!frozen) { look(in, us(p.in)); look(out, us(p.out)); look(fb, packetUs(p.high, p.fbInterval)); }
    int64_t end = t + int64_t(ms) * 1000000; if (best > end) { t = end; return 0; }
    rng = rng * 1664525 + 1013904223; int64_t wake = std::max<int64_t>(best, t) + (jitterUs ? int64_t(rng >> 8) % jitterUs * 1000 : 0);
    if (!stalls.empty() && wake >= stalls.front().first) { wake += stalls.front().second; stalls.erase(stalls.begin()); }
    t = wake;
    for (bool more = true; more;) { more = false; int64_t w[3] = {in.q.empty() ? INT64_MAX : endOf(in, us(p.in)), out.q.empty() ? INT64_MAX : endOf(out, us(p.out)), fb.q.empty() ? INT64_MAX : endOf(fb, packetUs(p.high, p.fbInterval))}; int k = w[1] <= w[0] && w[1] <= w[2] ? 1 : w[0] <= w[2] ? 0 : 2; if (w[k] <= t) { finish(k == 0 ? in : k == 1 ? out : fb, k); more = true; } }
    return 1;
  }
  int control(int type, int rq, int value, int index, void* d, int len) override {
    char s[80]; snprintf(s, sizeof s, "ctl %02X %02X %04X %04X %d", type, rq, value, index, len); log.push_back(s); uint8_t* b = static_cast<uint8_t*>(d);
    if (type == 0x21 || type == 0x22) { int hz = u24(b); if (clockFixed) return -EPIPE; oldHz = clockHz; clockHz = hz; return len; }
    if (len == 1) { b[0] = uint8_t(type == 0x80 ? 1 : pin); return 1; }
    if (slow > 0 && oldHz) { --slow; for (int i = 0; i < len; ++i) b[i] = uint8_t(oldHz >> (8 * i)); return len; }
    for (int i = 0; i < len; ++i) b[i] = uint8_t(clockHz >> (8 * i)); return len;
  }
  int setAlt(int i, int a) override { char s[32]; snprintf(s, sizeof s, "alt %d %d", i, a); log.push_back(s); return 0; }
};

// Stands for the engine: a counter as the audio signal, so that every lost or repeated frame is seen.
struct Host : PumpHost {
  Sim* sim = nullptr; int32_t n = 0; bool sine = false; double ph = 0; std::atomic<int> dead{0}, lat{0}; int64_t frames = 0, inN = 0; double inSum[2] = {0, 0}; bool count = true; std::vector<std::pair<int32_t, int64_t>> at; size_t atN = 0; int maxBlock = 0;
  Host() { at.resize(1 << 18); }
  void usbRender(float* o, int k, const float* in, int64_t ns) override {
    if (count) tCount = true;
    at[atN++ & (at.size() - 1)] = {n + 1, ns}; frames += k; maxBlock = std::max(maxBlock, k);
    for (int i = 0; i < k; ++i) { if (sine) { o[2 * i] = o[2 * i + 1] = float(0.5 * std::sin(ph)); ph += 2 * M_PI * 1000 / 44100; } else { ++n; o[2 * i] = float(n) / 8388608.0f; o[2 * i + 1] = 0; } if (in) { inSum[0] += in[2 * i]; inSum[1] += in[2 * i + 1]; ++inN; } }
  }
  void usbLatency(int f) override { lat = f; }
  void usbDead() override { tCount = false; dead = 1; }
  int64_t nsOf(int32_t v) const { size_t a = atN; for (size_t k = 1; k <= 400 && k <= a; ++k) { auto& e = at[(a - k) & (at.size() - 1)]; if (e.first <= v) return e.second + int64_t(v - e.first) * 1000000000LL / 44100; } return 0; }
};
struct Bench {
  Sim sim; Host host; UsbPump pump{host}; Plan p;
  explicit Bench(const Plan& q) : p(q) { p.fd = 9; sim.p = p; host.sim = &sim; }
  int go(double sec) { sim.p = p; sim.nsOf = [this](int32_t v) { return host.nsOf(v); }; sim.limit = sim.t + int64_t(sec * 1e9); return pump.start(&sim, p); }
  void end(bool stop = true) { for (int i = 0; i < 60000 && sim.t < sim.limit && !host.dead; ++i) usleep(1000); if (stop) pump.stop(); }
};
static int gPrefer = 44100;
static Plan planOf(const uint8_t* b, int n, int speed, bool in = true) { Plan p; auto d = parseDescriptors(b, n); if (!planDevice(d, speed, in, p, gPrefer)) p = Plan(); p.fd = 9; return p; }
static Plan planOf(const Blob& b, int speed, bool in = true) { return planOf(b.data(), int(b.size()), speed, in); }

// ---- tests ------------------------------------------------------------------------------------------
static void testDescriptors() {
  auto d = parseDescriptors(kDigitaktII, sizeof kDigitaktII); Plan p; bool ok = planDevice(d, 3, true, p, 48000); p.fd = 9;
  CHECK(ok && d.vendor == 0x1935 && d.uac == 2 && p.acIface == 0, "Digitakt II: UAC2 control interface 0 wins over the UAC1 one of its MIDI side (vendor %04X, control %d)", d.vendor, p.acIface);
  CHECK(p.out.iface == 1 && p.out.ep == 3 && p.out.ch == 2 && p.out.sub == 4 && p.out.bits == 32 && p.out.maxPacket == 56 && p.outSync == kSyncAsync && p.fbEp == 0x82, "Digitakt II: output interface 1, 2 x 32 bit, asynchronous, feedback endpoint 0x82");
  CHECK(p.in.iface == 2 && p.in.ep == 0x83 && p.in.ch == 2 && p.rate == 48000 && p.clockId == 1 && !p.clockWritable && p.valid(), "Digitakt II: input interface 2 at 48000, clock 1 is read only");
  int a[Plan::kSize]; p.toInts(a); Plan q = Plan::fromInts(a, Plan::kSize); int b[Plan::kSize]; q.toInts(b); CHECK(!memcmp(a, b, sizeof a) && q.valid() && !Plan::fromInts(a, 27).valid(), "the plan survives the way through Kotlin, a short one is refused");
  p = planOf(kMpcLive3, sizeof kMpcLive3, 3); CHECK(p.valid() && p.out.ch == 8 && p.in.ch == 8 && p.clockId == 5 && !p.fbEp && p.out.maxPacket == 224, "MPC Live III: %d out, %d in, clock %d, no feedback endpoint", p.out.ch, p.in.ch, p.clockId);
  p = planOf(uac1Headset(), 2); CHECK(p.valid() && p.uac == 1 && p.rate == 48000 && p.outSync == kSyncAdaptive && p.in.ch == 1 && p.out.ch == 2 && p.rateCtl == 3 && !p.high, "UAC1 headset: full speed, adaptive stereo output, mono input");
  p = planOf(uac1Headset(), 0); CHECK(p.valid() && !p.high, "UAC1 headset: full speed is found without the speed call");
  p = planOf(uac1Async(), 2); CHECK(p.valid() && p.out.sub == 3 && p.fbEp == 0x81 && p.fbMax == 3 && !p.in.on() && p.rate == 48000, "UAC1 interface: 24 bit output with a feedback endpoint without usage bits");
  p = planOf(uac2Multi(), 3); CHECK(p.valid() && p.out.ch == 8 && p.out.sub == 4 && p.out.bits == 24 && p.in.ch == 10 && p.in.sub == 3 && p.clockId == 41 && p.clockWritable && p.fbInterval == 4, "UAC2 interface: 8 out in 4 bytes, 10 in in 3 bytes, clock found through the selector");
  p = planOf(kDigitaktII, sizeof kDigitaktII, 3, false); CHECK(p.valid() && !p.in.on(), "output only on request");
  int bad = 0; for (size_t n = 0; n < sizeof kDigitaktII; ++n) { Blob c(kDigitaktII, kDigitaktII + n); Plan q2 = planOf(c, 3); (void)q2; } for (uint32_t s = 1, i = 0; i < 20000; ++i) { Blob c(kDigitaktII, kDigitaktII + sizeof kDigitaktII); for (int k = 0; k < 4; ++k) { s = s * 1664525 + 1013904223; c[(s >> 8) % c.size()] = uint8_t(s >> 24); } Plan q2 = planOf(c, int(s >> 5 & 3)); q2.fd = 9; if (q2.out.on() && !q2.valid()) ++bad; parseMidiPort(c.data(), int(c.size())); }
  CHECK(bad == 0, "20000 damaged descriptor sets: no crash, every accepted plan is valid (%d bad)", bad);
}

static void testSamples() {
  int bad = 0; for (int sub = 1; sub <= 4; ++sub) for (double v : {0.0, 0.5, -0.5, 0.999, -1.0, 0.1234567}) { uint8_t b[4]; writeSubslot(b, sub, toCode(float(v), sub)); double r = readSubslot(b, sub) / 2147483648.0; if (std::fabs(r - v) > 1.01 / double(1LL << (8 * sub - 1)) + 1e-7) ++bad; }
  CHECK(!bad, "round trip through 1, 2, 3 and 4 byte subslots");
  uint8_t b[4]; writeSubslot(b, 2, toCode(2.0f, 2)); bool top = u16(b) == 0x7FFF; writeSubslot(b, 2, toCode(-2.0f, 2)); bool bot = u16(b) == 0x8000; writeSubslot(b, 4, toCode(1.0f, 4)); bool top4 = b[3] == 0x7F && b[0] == 0xFF; CHECK(top && bot && top4 && toCode(NAN, 3) == 0, "full scale clips, NaN is silence");
  Stream s{1, 1, 1, 8, 4, 24, 256, 1}; std::vector<float> in = {0.25f, -0.25f, 0.5f, -0.5f}; std::vector<uint8_t> w(64, 0xAA); packPair(in.data(), 2, s, 2, w.data()); int other = 0; for (int f = 0; f < 2; ++f) for (int c = 0; c < 8; ++c) if (c != 4 && c != 5) for (int k = 0; k < 4; ++k) other += w[size_t(f * 32 + c * 4 + k)] != 0;
  std::vector<float> r(4); unpackPair(w.data(), 2, s, 2, r.data()); CHECK(!other && r[0] == 0.25f && r[3] == -0.5f, "pair 3 of 8 channels is written, the others are silent although the buffer was dirty");
  Stream m{1, 1, 1, 1, 2, 16, 96, 1}; packPair(in.data(), 2, m, 0, w.data()); unpackPair(w.data(), 2, m, 0, r.data()); CHECK(std::fabs(r[0]) < 1e-4 && r[0] == r[1], "mono: both sides mixed, read back on both sides"); CHECK(pairStart(5, 8) == 0 && pairStart(3, 8) == 6 && pairStart(1, 3) == 0, "a pair outside the device falls back to the first one");
}

static void testRules() {
  CHECK(classify(0) == Packet::Ok && classify(-18) == Packet::Missed && classify(-75) == Packet::Babble && classify(-71) == Packet::Error && classify(-84) == Packet::Error && classify(-108) == Packet::Gone && classify(-19) == Packet::Gone, "packet status by number");
  uint8_t mem[256]; CHECK(slotIndex(mem + 64, mem, 256, 64) == 1 && slotIndex(mem + 65, mem, 256, 64) == -1 && slotIndex(mem + 256, mem, 256, 64) == -1 && slotIndex(nullptr, mem, 256, 64) == -1, "a transfer of an earlier pump is not taken for ours");
  int worst = 0; for (int rate : {44100, 48000, 88200, 96000, 192000}) for (int us : {125, 1000}) { uint64_t st = nominalStep(rate, us), acc = 0; int64_t n = 0; int64_t k = 3600LL * 1000000 / us; if (us == 125) k /= 6; for (int64_t i = 0; i < k; ++i) { acc += st; n += int64_t(acc >> 32); acc &= 0xFFFFFFFFu; } worst = std::max(worst, int(std::llabs(n - int64_t(rate) * k * us / 1000000))); } CHECK(worst <= 1, "nominal rate over an hour of packets: %d frame off at most", worst);
  int o[8], like[8] = {6, 6, 7, 6, 5, 6, 6, 6}; bool ok = spreadFrames(48, 8, 7, like, o); CHECK(ok && !memcmp(o, like, sizeof o), "the output repeats the packet sizes of the input"); int e[8]; ok = spreadFrames(45, 8, 7, nullptr, e); int sum = 0; for (int x : e) sum += x; CHECK(ok && sum == 45 && !spreadFrames(60, 8, 7, nullptr, e), "even spread, too many frames are refused");
  Feedback h, f, x, y; uint8_t q[4] = {0x33, 0x13, 0x06, 0}; uint32_t unit = 6 << 16; uint32_t v = h.decode(q, 4, unit); CHECK(v == 0x61333 , "high speed 16.16: %.4f frames per microframe", v / 65536.0);
  uint32_t q14 = uint32_t(48.0096 * 16384); uint8_t g[3] = {uint8_t(q14), uint8_t(q14 >> 8), uint8_t(q14 >> 16)}; v = f.decode(g, 3, 48 << 16); CHECK(std::fabs(v / 65536.0 - 48.0096) < 1e-3, "full speed 10.14: %.4f frames per frame", v / 65536.0);
  uint32_t w = uint32_t(6.01 * 16384); uint8_t s[4] = {uint8_t(w), uint8_t(w >> 8), uint8_t(w >> 16), 0}; v = x.decode(s, 4, unit); CHECK(std::fabs(v / 65536.0 - 6.01) < 1e-3, "high speed device that sends 10.14 is understood"); uint8_t z[4] = {0, 0, 0, 0}, big[4] = {0, 0, 9, 0}; CHECK(!y.decode(z, 4, unit) && !h.decode(big, 4, unit) && !y.decode(q, 2, unit), "zero, short and absurd feedback is ignored");
}

static double tone(Resampler& r, int from, int to, double hz, double* residual) {
  const int N = to, skip = to / 10; std::vector<float> in(256 * 2 * 8), out(2 * 256); double ph = 0, re = 0, im = 0, pw = 0; int got = 0; std::vector<float> y; r.clear();
  while (got < N + skip) { int k = 256, need = r.need(k); for (int i = 0; i < need; ++i) { in[size_t(2 * i)] = in[size_t(2 * i + 1)] = float(std::sin(ph)); ph += 2 * M_PI * hz / from; } r.push(in.data(), need); int g = r.pull(out.data(), k); for (int i = 0; i < g; ++i) if (got + i >= skip && got + i < N + skip) y.push_back(out[size_t(2 * i)]); got += g; }
  double f = hz; for (size_t i = 0; i < y.size(); ++i) { double a = 2 * M_PI * f * double(i) / to; re += y[i] * std::cos(a); im += y[i] * std::sin(a); pw += double(y[i]) * y[i]; } double n = double(y.size()), amp = 2 * std::hypot(re, im) / n; pw = pw / n - amp * amp / 2; if (residual) *residual = 10 * std::log10(std::max(1e-20, pw * 2)); return 20 * std::log10(std::max(1e-10, amp));
}
static void testResampler() {
  struct { int a, b; double pass, stop; } c[] = {{48000, 44100, 19000, 23700}, {44100, 48000, 19000, 0}, {48000, 96000, 20000, 0}, {96000, 48000, 20000, 27000}, {48000, 192000, 20000, 0}, {192000, 48000, 20000, 27000}, {88200, 48000, 20000, 27000}};
  for (auto& k : c) {
    Resampler r; r.init(k.a, k.b, 4096); double flat = 0, noise = -300; for (double f : {100.0, 1000.0, 5000.0, 10000.0, 15000.0, k.pass}) { double res, g = tone(r, k.a, k.b, f, &res); flat = std::max(flat, std::fabs(g)); noise = std::max(noise, res); }
    double al = -300; if (k.stop > 0) { double res; tone(r, k.a, k.b, k.stop, &res); al = res; }
    CHECK(flat < 0.05 && noise < -85 && al < -80, "resampler %d -> %d: flat within %.4f dB to %.0f Hz, noise %.0f dB, alias of %.0f Hz %.0f dB, delay %d frames", k.a, k.b, flat, k.pass, noise, k.stop, al, r.delay());
  }
  Resampler r; r.init(48000, 44100, 4096); std::vector<float> z(2 * 4096), o(2 * 4096); int64_t in = 0, out = 0; uint32_t s = 3; while (out < 44100LL * 60) { s = s * 1664525 + 1013904223; int k = 1 + int(s >> 16) % 300, need = r.need(k); r.push(z.data(), need); in += need; int g = r.pull(o.data(), k); if (g != k) { out = -1; break; } out += g; }
  CHECK(out > 0 && std::llabs(in - out * 48000 / 44100) <= 40, "resampler: %lld frames in for %lld out after a minute of odd blocks", (long long)in, (long long)out);
}

static void testMidi() {
  auto m = parseMidiPort(kDigitaktII, sizeof kDigitaktII); CHECK(m.valid() && m.iface == 4 && m.epIn == 0x81 && m.epOut == 1 && m.maxIn == 512 && m.cablesIn == 1 && m.cablesOut == 1, "Digitakt II: MIDI interface %d, bulk 0x%02X/0x%02X", m.iface, m.epIn, m.epOut); CHECK(!parseMidiPort(kMpcLive3, sizeof kMpcLive3).valid(), "MPC Live III has no MIDI interface here");
  MidiEncoder e; uint8_t o[256]; uint8_t a[] = {0x90, 60, 100, 0xF8, 61, 0, 0xC1, 5, 0xF2, 1, 2, 0xFA}; int n = e.encode(2, a, sizeof a, o); uint8_t want[] = {0x29, 0x90, 60, 100, 0x2F, 0xF8, 0, 0, 0x29, 0x90, 61, 0, 0x2C, 0xC1, 5, 0, 0x23, 0xF2, 1, 2, 0x2F, 0xFA, 0, 0}; CHECK(n == int(sizeof want) && !memcmp(o, want, sizeof want), "notes, running status, clock in between, program, song position on cable 3");
  int bad = 0; uint32_t s = 5; for (int len = 2; len < 60; ++len) { Blob x{0xF0}; for (int i = 0; i < len - 2; ++i) x.push_back(uint8_t(i * 7 & 0x7F)); x.push_back(0xF7); MidiEncoder c; Blob w; for (size_t i = 0; i < x.size();) { s = s * 1664525 + 1013904223; size_t k = std::min(x.size() - i, size_t(1 + (s >> 16) % 7)); int g = c.encode(0, &x[i], int(k), o); w.insert(w.end(), o, o + g); i += k; } Blob y; decodeMidi(w.data(), int(w.size()), [&](int, const uint8_t* b, int k) { y.insert(y.end(), b, b + k); }); if (y != x || w.size() != (x.size() + 2) / 3 * 4) ++bad; } CHECK(!bad, "SysEx of every length in random pieces comes back unchanged (%d wrong)", bad);
}

static void testSetup() {
  Sim s; s.clockHz = 44100; s.clockFixed = true; Plan p = planOf(kMpcLive3, sizeof kMpcLive3, 3); int e = setupDevice(s, p); CHECK(e == 0 && p.rate == 44100, "a device with a fixed clock keeps its 44100"); CHECK(s.log.size() >= 5 && s.log[0] == "alt 1 0" && s.log[1] == "alt 2 0" && s.log[2] == "ctl A1 01 0100 0500 4" && s.log.back() == "alt 2 1", "clock is read before the stream settings are chosen");
  Sim t; t.clockHz = 96000; p = planOf(uac2Multi(), 3); e = setupDevice(t, p); CHECK(e == 0 && p.rate == 48000 && t.clockHz == 48000 && t.log[2] == "ctl A1 01 0100 2800 1" && t.log[4] == "ctl 21 01 0100 2900 4", "a writable clock at 96000 is set to 48000");
  { Sim s2; s2.clockHz = 44100; s2.slow = 3; Plan q = planOf(uac2Multi(), 3); int e2 = setupDevice(s2, q); CHECK(e2 == 0 && q.rate == 48000, "a clock that shows its old rate for a moment: %d Hz", q.rate); }
  { Sim s2; s2.pin = 2; s2.clockHz = 44100; Plan q = planOf(uac2Multi(), 3); int e2 = setupDevice(s2, q); int wr = 0; for (auto& l : s2.log) wr += l.compare(0, 6, "ctl 21") == 0; CHECK(e2 == 0 && q.clockId == 42 && !q.clockWritable && wr == 0 && q.rate == 44100, "the second clock is chosen on the device: clock %d is read, not changed, %d Hz", q.clockId, q.rate); }
  { Blob a = uac1Headset(), b2 = uac2Multi(), c; c.assign(a.begin(), a.end()); size_t at = b2[0]; b2[at + 5] = 2; c.insert(c.end(), b2.begin() + long(at), b2.end()); auto d1 = parseDescriptors(c.data(), int(c.size())), d2 = parseDescriptors(c.data(), int(c.size()), 2); CHECK(d1.ok && d1.uac == 1 && d1.alts == 4 && d2.uac == 2 && d2.alts == 4, "two configurations: only the active one is read (UAC%d, UAC%d)", d1.uac, d2.uac); }
  Sim u; u.clockHz = 44100; p = planOf(uac1Headset(), 2); e = setupDevice(u, p); CHECK(e == 0 && p.rate == 48000 && u.log[0] == "alt 1 1" && u.log[2] == "ctl 22 01 0100 0001 3", "UAC1: rate is set on the endpoint after the setting was chosen");
}

static void report(const char* what, Bench& b, double sec, bool exact = true) {
  auto s = b.pump.stats(); double off = b.sim.high - b.sim.low, bias = b.sim.nsN ? double(b.sim.nsBias) / double(b.sim.nsN) : 0;
  CHECK(!s.fatal && !b.sim.holes && (!exact || !b.sim.jumps) && s.underruns == 0 && s.lost == 0 && off < 60 && !b.sim.badOther && !gAllocs, "%s: %.0f s, %lld frames, buffer of the device moves %.1f frames, %lld jumps, %lld underruns, %d allocations", what, sec, (long long)b.sim.got, off, exact ? (long long)b.sim.jumps : 0LL, (long long)s.underruns, gAllocs.load());
  if (exact) CHECK(b.sim.nsN > 0 && std::fabs(bias) < 300 && b.sim.nsErr < 1000, "%s: the engine knows when its audio leaves (%.0f us off on average, %.0f at worst)", what, bias, b.sim.nsErr);
}
// What this app asks for: output only, the engine's rate first, the input where it is the only clock.
static void testOutput() {
  auto plan = [](const uint8_t* b, int n, int speed) { Plan p; if (!planOutput(parseDescriptors(b, n), speed, p)) p = Plan(); p.fd = 9; return p; };
  Plan p = plan(kMpcLive3, sizeof kMpcLive3, 3); CHECK(p.valid() && p.rate == 44100 && p.in.on() && !p.fbEp, "MPC Live III: 44100, paced by its input, the only clock it has");
  p = plan(kDigitaktII, sizeof kDigitaktII, 3); CHECK(p.valid() && !p.in.on() && p.fbEp == 0x82, "Digitakt II: its feedback endpoint is enough, the input stays closed");
  Sim s; s.clockHz = 48000; s.clockFixed = true; int e = setupDevice(s, p); CHECK(e == 0 && p.rate == 48000, "Digitakt II: its fixed clock of 48000 is taken over");
  Blob h = uac1Headset(); p = plan(h.data(), int(h.size()), 2); CHECK(p.valid() && p.rate == 44100 && !p.in.on() && p.out.ch == 2, "UAC1 headset: 44100, no conversion, its microphone stays closed");
}
static void testPump() {
  { Bench b(planOf(kDigitaktII, sizeof kDigitaktII, 3)); b.sim.ppm = 80; b.go(60); b.end(); report("duplex, device clock +80 ppm", b, 60); CHECK(b.host.inN == 0, "input samples are not touched while the input is off"); }
  { Bench b(planOf(uac2Multi(), 3)); b.pump.setInput(true); b.pump.setOptions(5, 3, 4); b.go(20); b.end(); double l = b.host.inSum[0] / double(b.host.inN), r = b.host.inSum[1] / double(b.host.inN); CHECK(std::fabs(l - 9 / 128.0) < 1e-3 && std::fabs(r - 10 / 128.0) < 1e-3, "different formats: input pair 5 of 10 channels arrives (%.4f %.4f)", l, r); CHECK(b.sim.badOther > 0 && b.sim.last == 0, "output pair 4 of 8 channels carries the sound, the first pair is silent"); CHECK(!b.pump.stats().underruns && !b.sim.holes && b.host.lat.load() > 144 && b.host.lat.load() < 300, "5 ms setting: %.1f ms reported", b.host.lat.load() / 44.1); }
  for (double ppm : {200.0, -200.0}) { gAllocs = 0; Bench b(planOf(kDigitaktII, sizeof kDigitaktII, 3, false)); b.sim.ppm = ppm; b.go(60); b.end(); char n[64]; snprintf(n, sizeof n, "output only, feedback, %+.0f ppm", ppm); report(n, b, 60); CHECK(std::fabs(b.pump.stats().feedbackHz - b.sim.hz()) < 1, "%s: %.1f Hz read from the feedback endpoint", n, b.pump.stats().feedbackHz); }
  { Bench b(planOf(uac1Async(), 2)); b.sim.ppm = 200; b.go(60); b.end(); report("full speed UAC1, 10.14 feedback, +200 ppm", b, 60); }
  { Bench b(planOf(uac1Headset(), 2, false)); b.go(60); b.end(); report("adaptive output at the nominal rate, 16 bit", b, 60, false); }
  { gPrefer = 48000; Bench b(planOf(uac1Headset(), 2)); gPrefer = 44100; b.pump.setInput(true); b.go(10); b.end(); CHECK(!b.pump.stats().underruns && std::fabs(b.host.inSum[0] / double(b.host.inN) - 1 / 128.0) < 1e-3 && b.host.inSum[0] == b.host.inSum[1], "full speed duplex with a mono input"); }
  { Plan p = planOf(kMpcLive3, sizeof kMpcLive3, 3); p.rate = 48000; Bench b(p); b.pump.setInput(true); b.host.sine = true; b.sim.record = true; b.sim.ppm = -60; b.go(20); b.end(); report("duplex at 48000 with conversion", b, 20, false); double want = double(b.sim.got) * 44100 / 48000; CHECK(std::fabs(double(b.host.frames) - want) < 700, "48000: the engine made %lld frames for %lld", (long long)b.host.frames, (long long)b.sim.got);
    auto& y = b.sim.rec; size_t n = 48000, o = y.size() - n - 100; double re = 0, im = 0, pw = 0; for (size_t i = 0; i < n; ++i) { double a = 2 * M_PI * 1000 * double(i) / 48000; re += y[o + i] * std::cos(a); im += y[o + i] * std::sin(a); pw += double(y[o + i]) * y[o + i]; } double amp = 2 * std::hypot(re, im) / double(n), res = 10 * std::log10(std::max(1e-20, (pw / double(n) - amp * amp / 2) * 2 / (amp * amp))); CHECK(std::fabs(amp - 0.5) < 0.001 && res < -80, "48000: 1 kHz arrives at %.4f, everything else %.0f dB", amp, res); CHECK(std::fabs(b.host.inSum[0] / double(b.host.inN) - 1 / 128.0) < 1e-3, "48000: input converted too"); }
  { gAllocs = 0; Bench b(planOf(kDigitaktII, sizeof kDigitaktII, 3)); b.sim.dropEvery = 997; b.go(60); b.end(); auto s = b.pump.stats(); CHECK(s.lost > 400 && !s.underruns && !b.sim.holes && b.sim.high - b.sim.low < 80, "lost input packets: %lld lost, the output goes on, the device buffer moves %.1f frames", (long long)s.lost, b.sim.high - b.sim.low); }
  { Bench b(planOf(kDigitaktII, sizeof kDigitaktII, 3)); b.sim.mute = 300; b.go(5); b.end(); CHECK(b.host.frames > 44100 * 9 / 2 && !b.pump.stats().fatal, "a device that sends nothing for 300 ms: the engine is not held up (%lld frames)", (long long)b.host.frames); }
  for (bool in : {true, false}) { gAllocs = 0; Bench b(planOf(kDigitaktII, sizeof kDigitaktII, 3, in)); int64_t t = b.sim.t; for (int i = 1; i <= 7; ++i) b.sim.stalls.push_back({t + i * 1500000000LL, 15000000}); b.go(30); b.end(); auto s = b.pump.stats(); CHECK(s.underruns == 3 && s.depthMs == 20 && !s.fatal && !gAllocs, "%s, thread late by 15 ms seven times: %lld underruns, then automatic %d ms holds", in ? "duplex" : "output only", (long long)s.underruns, s.depthMs); }
  { Bench b(planOf(kDigitaktII, sizeof kDigitaktII, 3)); b.go(1); b.end(false); int bad = 0; for (int d : {40, 5, 20, 10, 40, 0}) { b.pump.setOptions(d, 0, 0); b.sim.limit = b.sim.t + 1000000000; b.end(false); if (b.pump.stats().depthMs != (d ? d : 10)) ++bad; } b.end(); CHECK(!bad && !b.pump.stats().fatal && !b.pump.stats().underruns, "latency changed six times while playing"); }
  { Bench b(planOf(kDigitaktII, sizeof kDigitaktII, 3)); b.sim.unplugAt = b.sim.t + 2000000000; b.go(10); b.end(false); for (int i = 0; i < 500 && !b.host.dead; ++i) usleep(1000); CHECK(b.host.dead == 1 && !b.pump.running() && b.pump.fatal() == ENODEV, "unplugged while playing: reported as \"%s\"", errorText(b.pump.fatal())); b.pump.stop(); CHECK(b.pump.start(&b.sim, b.p) < 0, "a start without the device fails at once"); }
  { Bench b(planOf(kDigitaktII, sizeof kDigitaktII, 3)); b.go(0.5); b.end(false); b.sim.limit = 0; b.sim.frozen = true; for (int i = 0; i < 2000 && !b.host.dead; ++i) usleep(1000); CHECK(b.host.dead == 1 && b.pump.fatal() == ETIMEDOUT, "a device that hangs: \"%s\"", errorText(b.pump.fatal())); }
  { Bench b(planOf(kDigitaktII, sizeof kDigitaktII, 3)); b.sim.refuse = true; int e = b.go(1); CHECK(e == -ENOSPC && !b.pump.running(), "no bandwidth: start fails with \"%s\"", errorText(-e)); }
  { Bench b(planOf(kDigitaktII, sizeof kDigitaktII, 3)); int bad = 0; for (int i = 0; i < 200; ++i) { if (b.go(0.02) != 0) ++bad; if (i % 3) b.end(); else b.pump.stop(); if (b.pump.running() || !b.sim.in.q.empty() || !b.sim.out.q.empty() || !b.sim.done.empty()) ++bad; } CHECK(!bad && !b.host.dead, "200 starts and stops leave nothing behind (%d wrong)", bad); }
  { Bench b(planOf(uac1Async(), 2)); b.sim.refuse = true; int e = b.go(1); CHECK(e == -ENOSPC, "no bandwidth without an input: the same reason, \"%s\"", errorText(-e)); }
  { Host h; UsbPump p(h); UsbFd io(987); Plan q = planOf(kDigitaktII, sizeof kDigitaktII, 3); int e = p.start(&io, q); CHECK(e < 0 && !p.running() && setupDevice(io, q) < 0 && io.wait(1) == -EBADF, "a closed descriptor: \"%s\"", errorText(-e)); }
}

int main() {
  setvbuf(stdout, nullptr, _IOLBF, 0); gPrefer = 48000; testDescriptors(); testSamples(); testRules(); testResampler(); testMidi(); testSetup(); gPrefer = 44100; testOutput(); testPump();
  printf("%d passed, %d failed\n", gPass, gFail); return gFail ? 1 : 0;
}
