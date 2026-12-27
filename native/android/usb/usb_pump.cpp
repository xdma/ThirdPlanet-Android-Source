// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
#include "usb_pump.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "usb_pcm.h"

namespace tp::usb {

static constexpr int kEngineRate = 44100;

const char* errorText(int e) {
  switch (e) {
    case 0: return "";
    case ENODEV: case ESHUTDOWN: case EBADF: return "disconnected";
    case EBUSY: return "in use by another app";
    case ENOSPC: return "not enough USB bandwidth";
    case ETIMEDOUT: return "the device stopped answering";
    case EINVAL: return "format not supported";
    default: return "USB transfer error";
  }
}

void UsbPump::Ring::reserve(int c, int k, int pb) {
  urbs.resize(std::max(urbs.size(), size_t(c) * strideOf(k))); data.resize(std::max(data.size(), size_t(c) * size_t(k) * size_t(pb))); busy.resize(std::max(busy.size(), size_t(c))); frames.resize(busy.size());
}
void UsbPump::Ring::layout(int e, int c, int k, int pb) {
  ep = e; count = c; packets = k; packetBytes = pb; stride = strideOf(k); flying = 0; std::fill(busy.begin(), busy.end(), uint8_t(0)); std::fill(urbs.begin(), urbs.end(), uint8_t(0));
  for (int i = 0; i < c; ++i) {
    usbdevfs_urb* u = at(i); u->type = USBDEVFS_URB_TYPE_ISO; u->endpoint = uint8_t(e); u->flags = USBDEVFS_URB_ISO_ASAP; u->buffer = bytes(i); u->number_of_packets = k; u->usercontext = u;
    for (int j = 0; j < k; ++j) u->iso_frame_desc[j].length = unsigned(pb);
  }
}

// Short depths use 1 ms transfers, long ones bigger blocks that wake the thread less often.
UsbPump::Shape UsbPump::shape(int ms) const {
  int uo = packetUs(p_.high, p_.out.interval), ui = p_.in.on() ? packetUs(p_.high, p_.in.interval) : uo, us = std::max(uo, ui), span = ms >= 40 ? 5000 : ms >= 20 ? 2000 : 1000;
  span = (span + us - 1) / us * us; return {span, std::max(3, (ms * 1000 + span / 2) / span), span / ui, span / uo, std::max(1, 4000 / packetUs(p_.high, p_.fbInterval))};
}

int UsbPump::start(UsbIo* io, const Plan& p) {
  stop(); if (!io || !p.valid()) return -EINVAL;
  io_ = io; p_ = p; if (p_.fbMax < 3) p_.fbEp = 0; subErr_ = 0; fatal_ = 0; stop_ = false; inFrames_ = outFrames_ = lost_ = under_ = 0; fbNow_ = 0; fbk_ = Feedback(); auto_ = 10; recent_ = 0;
  // Everything is allocated here for the deepest setting, the thread only lays it out again.
  r_ = std::make_unique<Rings>();
  for (int d : {5, 10, 20, 40}) {
    Shape s = shape(d); r_->out.reserve(s.count + kSpare, s.out, p_.out.maxPacket);
    if (p_.in.on()) r_->in.reserve(s.count, s.in, p_.in.maxPacket);
    if (p_.fbEp) r_->fb.reserve(kFeedbackUrbs, s.fb, p_.fbMax);
  }
  for (auto* v : {&inDev_, &inEng_, &eng_, &dev_}) v->assign(size_t(kCap) * 2, 0);
  toEngine_.off(); toDevice_.off();
  if (p_.rate != kEngineRate) { toDevice_.init(kEngineRate, p_.rate, kCap); if (p_.in.on()) toEngine_.init(p_.rate, kEngineRate, kCap); }
  nominal_ = step_ = nominalStep(p_.rate, packetUs(p_.high, p_.out.interval)); stepIn_ = p_.in.on() ? nominalStep(p_.rate, packetUs(p_.high, p_.in.interval)) : nominal_;
  depth_ = depthReq_.load() ? depthReq_.load() : auto_;
  int e = prime(); if (e < 0) { if (!quiesce()) (void)r_.release(); r_.reset(); return e; }
  running_ = true; th_ = std::thread([this] { run(); }); return 0;
}

void UsbPump::stop() {
  stop_ = true; if (th_.joinable()) th_.join();
  // A transfer that did not come back still names this memory: the kernel writes there when a later pump collects it.
  if (r_ && !drained_) (void)r_.release();
  r_.reset(); running_ = false;
}

// Fills the queues. The first output blocks are silence, their number is the latency.
int UsbPump::prime() {
  sh_ = shape(depth_); depthNow_ = depth_; Rings& r = *r_; r.out.layout(p_.out.ep, sh_.count + kSpare, sh_.out, p_.out.maxPacket);
  if (p_.in.on()) r.in.layout(p_.in.ep, sh_.count, sh_.in, p_.in.maxPacket); else r.in.count = 0;
  if (p_.fbEp && !p_.in.on()) r.fb.layout(p_.fbEp, kFeedbackUrbs, sh_.fb, p_.fbMax);      // not a byte more than the endpoint has, the kernel refuses that
  else r.fb.count = 0;
  synced_ = seen_ = inNow_ = inWas_ = refill_ = false; blockNow_ = int(int64_t(p_.rate) * sh_.spanUs / 1000000); drained_ = false; zeroUs_ = 0; acc_ = accIn_ = 0; if (toDevice_.active()) toDevice_.clear();
  int64_t t = io_->now(); lastPace_ = t; failSince_ = 0; quietUntil_ = t + 500000000LL; end_ = double(t);
  for (int i = 0; i < r.fb.count; ++i) submit(r.fb, i);               // without feedback the nominal rate has to do
  for (int i = 0; i < r.in.count; ++i) { int e = submit(r.in, i); if (e < 0) return e; }
  for (int i = 0; i < sh_.count; ++i) { int n = planPackets(); sendOutput(nullptr, n); if (fatal_) return -fatal_; }
  return r.out.flying ? 0 : subErr_ ? subErr_ : -EIO;
}

int UsbPump::submit(Ring& r, int i) {
  usbdevfs_urb* u = r.at(i); u->status = 0; u->actual_length = 0; u->error_count = 0; int total = 0;
  for (int k = 0; k < r.packets; ++k) { u->iso_frame_desc[k].actual_length = 0; u->iso_frame_desc[k].status = 0; total += int(u->iso_frame_desc[k].length); }
  u->buffer_length = total; int e = io_->submit(u);
  if (e < 0) { if (e == -ENODEV || e == -ESHUTDOWN) die(e); return e; }
  r.busy[size_t(i)] = 1; ++r.flying; return 0;
}

// Takes every transfer back. False: some did not return, their memory must stay.
bool UsbPump::quiesce() {
  Rings& r = *r_; Ring* all[] = {&r.in, &r.out, &r.fb};
  for (Ring* q : all) for (int i = 0; i < q->count; ++i) if (q->busy[size_t(i)]) io_->discard(q->at(i));
  int64_t until = io_->now() + 300000000LL; bool gone = false;
  while (r.in.flying + r.out.flying + r.fb.flying > 0 && !gone && io_->now() < until) {
    void* d = nullptr; int e = io_->reap(&d);
    if (e == -EAGAIN) { if (io_->wait(5) < 0) usleep(1000); continue; }
    if (e < 0) { gone = e != -EFAULT; continue; }                    // unplugged: what did not come back until now stays allocated
    for (Ring* q : all) { int i = q->count ? q->find(d) : -1; if (i >= 0 && q->busy[size_t(i)]) { q->busy[size_t(i)] = 0; --q->flying; } }
  }
  drained_ = r.in.flying + r.out.flying + r.fb.flying == 0; return drained_;
}

void UsbPump::run() {
  setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), -19);
  while (!stop_ && !fatal_) {
    int want = depthReq_.load() ? depthReq_.load() : auto_;
    if (want != depth_) { if (!quiesce()) { die(EIO); break; } depth_ = want; int e = prime(); if (e < 0) { die(e); break; } }
    int w = io_->wait(50); if (w < 0) { die(w); break; }
    int64_t t = io_->now(); if (w > 0) batch(t);
    if (t - lastPace_ > 1000000000LL) die(ETIMEDOUT);
  }
  quiesce(); running_ = false;
  if (fatal_ && !stop_) host_.usbDead();
}

void UsbPump::batch(int64_t t) {
  Rings& r = *r_; int n = 0;
  while (n < 128) {
    void* d = nullptr; int e = io_->reap(&d); if (e == -EAGAIN) break;
    if (e == -EFAULT) continue;                                    // left behind by an earlier pump, its memory is gone
    if (e < 0) { die(e); return; }
    if (d) done_[n++] = d;
  }
  // First the finished output, so that the queue is counted right for every block made below.
  for (int j = 0; j < n; ++j) {
    int i = r.out.find(done_[j]); if (i < 0 || !r.out.busy[size_t(i)]) continue;
    r.out.busy[size_t(i)] = 0; --r.out.flying; usbdevfs_urb* u = r.out.at(i); if (classify(u->status) == Packet::Gone) die(u->status);
    for (int k = 0; k < r.out.packets; ++k) { auto& p = u->iso_frame_desc[k]; if (!p.length) continue; Packet c = classify(int(p.status)); if (c == Packet::Gone) die(int(p.status)); else if (c != Packet::Ok) ++lost_; }
    outFrames_ += r.out.frames[size_t(i)]; if (!p_.in.on()) lastPace_ = t;
  }
  if (fatal_) return;
  if (r.out.flying == 0) underrun(t);
  int64_t queued = 0; for (int i = 0; i < r.out.count; ++i) if (r.out.busy[size_t(i)]) queued += r.out.frames[size_t(i)];
  // When the queue will run out. Wake-ups can only be late, never early, so a smaller value is believed faster.
  double e = double(t) + double(queued) * 1e9 / p_.rate - end_;
  if (!synced_ || std::fabs(e) > 4e6) { end_ += e; synced_ = true; } else end_ += e * (e < 0 ? 0.1 : 0.01);
  for (int j = 0; j < n && !fatal_; ++j) {
    int i = r.fb.count ? r.fb.find(done_[j]) : -1; if (i >= 0 && r.fb.busy[size_t(i)]) { r.fb.busy[size_t(i)] = 0; --r.fb.flying; takeFeedback(i); submit(r.fb, i); continue; }
    i = r.in.count ? r.in.find(done_[j]) : -1; if (i >= 0 && r.in.busy[size_t(i)]) { r.in.busy[size_t(i)] = 0; --r.in.flying; lastPace_ = t; takeInput(i); submit(r.in, i); }
  }
  if (fatal_) return;
  if (p_.in.on()) { resubmitIdle(r.in); if (refill_) for (int k = 0; k < sh_.count && r.out.flying < sh_.count && !fatal_; ++k) sendOutput(nullptr, planPackets()); } else fillOutput();
  if (r.fb.count) resubmitIdle(r.fb);
  refill_ = false;
}

void UsbPump::resubmitIdle(Ring& r) { for (int i = 0; i < r.count && r.flying < r.count && !fatal_; ++i) if (!r.busy[size_t(i)] && submit(r, i) < 0) break; }

void UsbPump::underrun(int64_t t) {
  refill_ = true; if (t < quietUntil_) return;
  ++under_; if (depthReq_.load()) return;
  if (!recent_ || t - firstUnder_ > 20000000000LL) { recent_ = 0; firstUnder_ = t; }
  if (++recent_ >= 3 && auto_ < 40) { auto_ *= 2; recent_ = 0; }     // deeper, and never back before a restart
}

void UsbPump::takeFeedback(int i) {
  Ring& r = r_->fb; usbdevfs_urb* u = r.at(i); uint32_t unit = uint32_t((uint64_t(p_.rate) << 16) / (p_.high ? 8000 : 1000));
  for (int k = 0; k < r.packets; ++k) {
    auto& p = u->iso_frame_desc[k]; if (classify(int(p.status)) != Packet::Ok || p.actual_length < 3) continue;
    uint32_t v = fbk_.decode(r.bytes(i) + k * r.packetBytes, int(p.actual_length), unit); if (!v) continue;
    uint64_t s = (uint64_t(v) << 16) * uint64_t(packetUs(p_.high, p_.out.interval) / (p_.high ? 125 : 1000)), one = uint64_t(1) << 32;
    step_ = std::min(std::max(s, nominal_ > one ? nominal_ - one : 0), nominal_ + one); fbNow_ = v;
  }
}

// Frames of the next packets by the current rate, returns their sum.
int UsbPump::planPackets() {
  int cap = p_.out.maxPacket / p_.out.frameBytes(), n = 0; uint64_t s = p_.in.on() ? nominal_ : step_;
  for (int k = 0; k < sh_.out; ++k) { acc_ += s; int f = std::min(int(acc_ >> 32), cap); acc_ &= 0xFFFFFFFFu; packets_[k] = f; n += f; }
  return n;
}

void UsbPump::takeInput(int i) {
  Ring& r = r_->in; usbdevfs_urb* u = r.at(i); if (classify(u->status) == Packet::Gone) { die(u->status); return; }
  const int fb = p_.in.frameBytes(), pair = inPair_.load(); const bool on = inNow_ = inputOn_.load(); int n = 0, got = 0; bool whole = true;
  for (int k = 0; k < r.packets; ++k) {
    auto& p = u->iso_frame_desc[k]; Packet c = classify(int(p.status)); accIn_ += stepIn_; int guess = int(accIn_ >> 32); accIn_ &= 0xFFFFFFFFu;
    if (c == Packet::Gone) { die(int(p.status)); return; }
    // The clock of the device went on during a lost packet: silence of the usual length keeps the output in step.
    int f = c == Packet::Ok ? int(p.actual_length) / fb : guess; if (c != Packet::Ok) { ++lost_; whole = false; } else got += f;
    f = std::min(f, kCap - n); like_[k] = f;
    if (on) { if (c == Packet::Ok) unpackPair(r.bytes(i) + k * r.packetBytes, f, p_.in, pair, &inDev_[size_t(n) * 2]); else memset(&inDev_[size_t(n) * 2], 0, size_t(f) * 8); }
    n += f;
  }
  inFrames_ += got;
  if (got) { seen_ = true; zeroUs_ = 0; } else zeroUs_ += sh_.spanUs;
  // No frames before the device has started, or because it stopped sending: the nominal rate takes over, the sequencer must not stand still.
  if (!got && whole && (!seen_ || zeroUs_ > 50000)) { n = planPackets(); if (on) memset(inDev_.data(), 0, size_t(n) * 8); block(n, nullptr); return; }
  block(n, r.packets == sh_.out ? like_ : nullptr);
}

// Renders n device frames and queues them. packets_ holds the split already when the output paces itself.
void UsbPump::block(int n, const int* like) {
  int cap = p_.out.maxPacket / p_.out.frameBytes(); n = std::min(n, std::min(kCap, sh_.out * cap));
  if (p_.in.on()) spreadFrames(n, sh_.out, cap, like, packets_);
  const float *in = nullptr, *dev = eng_.data(); int k = toDevice_.active() ? std::min(toDevice_.need(n), kCap) : n;
  if (inNow_) {
    in = inDev_.data();
    if (toEngine_.active()) {
      if (!inWas_) { toEngine_.clear(); toEngine_.push(nullptr, 4); }      // four frames ahead: both directions round differently
      toEngine_.push(inDev_.data(), n); int got = toEngine_.pull(inEng_.data(), k); if (got < k) memset(&inEng_[size_t(got) * 2], 0, size_t(k - got) * 8); in = inEng_.data();
    }
  }
  inWas_ = inNow_;
  if (n > 0) {
    double at = end_ + (toDevice_.active() ? toDevice_.delay() * 1e9 / kEngineRate : 0);
    if (k > 0) { host_.usbRender(eng_.data(), k, in, int64_t(at)); host_.usbLatency(int((at - double(io_->now())) * kEngineRate / 1e9)); }
    if (toDevice_.active()) { toDevice_.push(eng_.data(), k); int got = toDevice_.pull(dev_.data(), n); if (got < n) memset(&dev_[size_t(got) * 2], 0, size_t(n - got) * 8); dev = dev_.data(); }
  }
  sendOutput(dev, n);
}

void UsbPump::fillOutput() { for (int k = 0; k < sh_.count && r_->out.flying < sh_.count && !fatal_; ++k) { int f = r_->out.flying; block(planPackets(), nullptr); if (r_->out.flying == f) break; } }

// Queues n frames split by packets_; dev = nullptr sends silence. The packets lie one behind the other, as usbfs wants them.
void UsbPump::sendOutput(const float* dev, int n) {
  Ring& r = r_->out; int i = r.idle(); if (i < 0) { ++lost_; return; }
  usbdevfs_urb* u = r.at(i); const int fb = p_.out.frameBytes(); for (int k = 0; k < r.packets; ++k) u->iso_frame_desc[k].length = unsigned(packets_[k] * fb);
  if (dev) packPair(dev, n, p_.out, outPair_.load(), r.bytes(i)); else memset(r.bytes(i), 0, size_t(n) * size_t(fb));
  int e = submit(r, i); int64_t t = io_->now();
  if (e < 0) { ++lost_; subErr_ = e; if (!failSince_) failSince_ = t; else if (t - failSince_ > 500000000LL) die(e); return; }
  failSince_ = 0; r.frames[size_t(i)] = n; end_ += n * 1e9 / p_.rate;
}

PumpStats UsbPump::stats() const {
  PumpStats s; s.running = running_; s.fatal = fatal_; s.depthMs = depthNow_; s.inFrames = inFrames_; s.outFrames = outFrames_; s.lost = lost_; s.underruns = under_; s.blockFrames = blockNow_;
  s.feedbackHz = fbNow_.load() * (p_.high ? 8000.0 : 1000.0) / 65536; return s;
}

}  // namespace tp::usb
