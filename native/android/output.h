// SPDX-License-Identifier: GPL-3.0-only
// Where the sound goes: the phone through Oboe, or a USB interface directly (usb/usb_pump.h). The engine runs at 44100 Hz
// whatever the device does. After Stuk8's audio backend, by Dima Shostak (docs/PROVENANCE.md).
#pragma once
#include <oboe/Oboe.h>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../host/feeder.h"
#include "../host/host.h"
#include "usb/usb_pump.h"

namespace tp::droid {

int64_t nowNs();

struct OutputInfo
{
    bool running = false, usb = false, lowLatency = false, exclusive = false;
    int rate = 0, burst = 0, buffer = 0, xruns = -1, restarts = 0;
    float latencyMs = 0;
    const char* api = "";
    std::string usbError;
};

// One for the process's life. Oboe and the recovery threads hold a reference, so a late callback finds a living object.
class Output final : public oboe::AudioStreamDataCallback, public oboe::AudioStreamErrorCallback, public usb::PumpHost,
                     public std::enable_shared_from_this<Output>
{
public:
    explicit Output(host::Host& h);

    bool start();                      // the sound on; true: something plays it
    void stop();                       // faded out, what sounds over MIDI let go
    void setIdle(bool on);             // while there is no sound: keep the state fresh for the screen
    void setBursts(int n);             // the phone's buffer in bursts, 0: automatic
    bool setUsb(const usb::Plan& p);   // play on a claimed interface; false: refused, the phone plays
    void clearUsb();
    void setUsbDepth(int ms);          // 5, 10, 20, 40; 0: automatic
    OutputInfo info();
    bool alive() const { return live_.load(); }

    // ---- Oboe ----
    oboe::DataCallbackResult onAudioReady(oboe::AudioStream* s, void* data, int32_t frames) override;
    void onErrorAfterClose(oboe::AudioStream* s, oboe::Result e) override;
    // ---- the USB pump ----
    void usbRender(float* out, int frames, const float* in, int64_t ns) override;
    void usbLatency(int frames) override;
    void usbDead() override;

private:
    bool open();
    bool openStream();
    void closeAll();
    void fadeOut();
    void took();                             // an output has started
    void lost();                             // no output any more
    void reopen();
    void usbFailed(int e);
    void idler();
    void play(float* out, int frames, int64_t ns);
    void tune(oboe::AudioStream* s);

    host::Host& host_;
    std::mutex mx_;                          // the outputs: opened and closed by one thread at a time
    std::shared_ptr<oboe::AudioStream> out_;
    bool want_ = false;
    std::atomic<bool> live_{false};          // an audio thread calls the host (written with mx_ held)
    std::atomic<bool> inHost_{false};        // ... or idle() does: never both
    std::thread idle_;
    std::condition_variable wake_;
    bool idleOn_ = false;

    host::Feeder feeder_;
    int rate_ = host::kRate;
    float gain_ = 0;                         // the audio thread's: up from silence at a start, down to it before a stop
    std::atomic<float> gainTo_{0};
    std::atomic<bool> silent_{true};
    int64_t blockNs_ = 0;
    float load_ = 0;
    std::atomic<float> latMs_{0};

    std::atomic<int> bursts_{0}, xruns_{0};
    std::atomic<bool> applyBuffer_{false};
    int xSeen_ = 0, cur_ = 2, cooldown_ = 0, restarts_ = 0;
    int boots_ = 0, grace_ = 0;              // the audio thread's: after a power-on its underruns do not count

    usb::Plan plan_;
    bool usbDead_ = false;
    std::string usbErr_;
    std::unique_ptr<usb::UsbFd> io_;
    usb::UsbPump pump_;
};

} // namespace tp::droid
