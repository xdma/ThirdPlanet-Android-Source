// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
// Drives the isochronous endpoints of a USB audio interface and calls the engine from its own thread.
//   input present:  the input paces the output, frame for frame, so both sides follow the clock of the device
//   output only:    finished output transfers ask for the next block; its size follows the feedback endpoint or the nominal rate
// The engine always sees 44.1 kHz stereo, the rate it was written for. The pump thread neither allocates nor locks.
#pragma once
#include <atomic>
#include <memory>
#include <thread>
#include <vector>
#include "resampler.h"
#include "usb_io.h"

namespace tp::usb {

struct PumpHost {
  virtual void usbRender(float* out, int frames, const float* in, int64_t ns) = 0;       // ns = when the first frame reaches the device
  virtual void usbLatency(int frames) = 0;
  virtual void usbDead() = 0;                                      // from the pump thread, after its last use of the engine
 protected:
  ~PumpHost() = default;
};

struct PumpStats { bool running = false; int fatal = 0, depthMs = 0, blockFrames = 0; int64_t inFrames = 0, outFrames = 0, lost = 0, underruns = 0; double feedbackHz = 0; };

class UsbPump {
 public:
  explicit UsbPump(PumpHost& h) : host_(h) {}
  ~UsbPump() { stop(); }
  int start(UsbIo* io, const Plan& p);                             // 0 or a negative errno. The io object must outlive the pump
  void stop();
  bool running() const { return running_.load(); }
  int fatal() const { return fatal_.load(); }
  bool hasInput() const { return p_.in.on(); }
  const Plan& plan() const { return p_; }
  void setInput(bool on) { inputOn_ = on; }
  void setOptions(int depthMs, int outPair, int inPair) { depthReq_ = depthMs <= 0 ? 0 : depthMs <= 5 ? 5 : depthMs <= 10 ? 10 : depthMs <= 20 ? 20 : 40; outPair_ = outPair; inPair_ = inPair; }
  PumpStats stats() const;

 private:
  struct Ring {
    std::vector<uint8_t> urbs, data, busy; std::vector<int> frames; size_t stride = 0; int ep = 0, count = 0, packets = 0, packetBytes = 0, flying = 0;
    usbdevfs_urb* at(int i) { return reinterpret_cast<usbdevfs_urb*>(urbs.data() + stride * size_t(i)); }
    uint8_t* bytes(int i) { return data.data() + size_t(i) * size_t(packets) * size_t(packetBytes); }
    static size_t strideOf(int packets) { return (sizeof(usbdevfs_urb) + size_t(packets) * sizeof(usbdevfs_iso_packet_desc) + 15) & ~size_t(15); }
    void reserve(int count, int packets, int packetBytes);
    void layout(int ep, int count, int packets, int packetBytes);
    int find(const void* u) { return slotIndex(u, urbs.data(), stride * size_t(count), stride); }
    int idle() const { for (int i = 0; i < count; ++i) if (!busy[size_t(i)]) return i; return -1; }
  };
  struct Rings { Ring in, out, fb; };
  struct Shape { int spanUs, count, in, out, fb; };
  static constexpr int kSpare = 4, kFeedbackUrbs = 4, kCap = 4096;      // kCap: frames of one block, more than 8 ms at 384 kHz
  Shape shape(int depthMs) const;
  int prime();
  bool quiesce();
  void run();
  void batch(int64_t t);
  void takeInput(int i);
  void takeFeedback(int i);
  void block(int n, const int* like);
  void fillOutput();
  int planPackets();
  int submit(Ring& r, int i);
  void sendOutput(const float* dev, int n);
  void resubmitIdle(Ring& r);
  void underrun(int64_t t);
  void die(int e) { int z = 0; fatal_.compare_exchange_strong(z, e < 0 ? -e : e); }

  PumpHost& host_; UsbIo* io_ = nullptr; Plan p_; std::unique_ptr<Rings> r_; std::thread th_; Shape sh_{1000, 10, 8, 8, 1}; Resampler toEngine_, toDevice_; Feedback fbk_;
  std::vector<float> inDev_, inEng_, eng_, dev_; int packets_[128] = {0}, like_[128] = {0}; void* done_[128] = {nullptr};
  int subErr_ = 0; uint64_t step_ = 0, stepIn_ = 0, nominal_ = 0, acc_ = 0, accIn_ = 0; double end_ = 0; bool synced_ = false, seen_ = false, inNow_ = false, inWas_ = false, refill_ = false, drained_ = true; int depth_ = 10, auto_ = 10, zeroUs_ = 0, recent_ = 0; int64_t firstUnder_ = 0, quietUntil_ = 0, lastPace_ = 0, failSince_ = 0;
  std::atomic<bool> stop_{false}, running_{false}, inputOn_{false}; std::atomic<int> fatal_{0}, depthReq_{0}, outPair_{0}, inPair_{0}, depthNow_{0}, blockNow_{0};
  std::atomic<int64_t> inFrames_{0}, outFrames_{0}, lost_{0}, under_{0}; std::atomic<uint32_t> fbNow_{0};
};

const char* errorText(int e);

}  // namespace tp::usb
