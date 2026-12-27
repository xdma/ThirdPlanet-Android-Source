// SPDX-License-Identifier: GPL-3.0-only
// See output.h.
#include "output.h"

#include <android/log.h>
#include <time.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "thirdplanet", __VA_ARGS__)

namespace tp::droid {

namespace {
constexpr double kNsPerFrame = 1e9 / host::kRate;
constexpr float kFadeStep = 1.0f / (0.012f * host::kRate);   // 12 ms
} // namespace

int64_t nowNs()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
}

Output::Output(host::Host& h) : host_(h), pump_(*this)
{
    idle_ = std::thread([this] { idler(); });
    idle_.detach();   // (the object is never destroyed: the process ends with it)
}

// ------------------------------------------------------------------ on and off ---

bool Output::start()
{
    std::lock_guard<std::mutex> l(mx_);
    want_ = true;
    return open();
}

void Output::stop()
{
    std::lock_guard<std::mutex> l(mx_);
    want_ = false;
    if (!live_) return;
    fadeOut();
    closeAll();
}

void Output::setIdle(bool on)
{
    std::lock_guard<std::mutex> l(mx_);
    if (on && !idleOn_ && !live_)
    {
        while (inHost_.exchange(true)) std::this_thread::yield();
        host_.drain();
        inHost_.store(false);
    }
    idleOn_ = on;
    wake_.notify_all();
}

void Output::setBursts(int n)
{
    bursts_.store(n);
    applyBuffer_.store(true);
}

bool Output::setUsb(const usb::Plan& p)
{
    std::lock_guard<std::mutex> l(mx_);
    if (live_) fadeOut();
    closeAll();
    plan_ = p;
    usbDead_ = false;
    usbErr_.clear();
    if (!plan_.valid())
    {
        plan_ = usb::Plan();
        usbErr_ = usb::errorText(EINVAL);
        if (want_) open();
        return false;
    }
    LOGI("usb: %d channels, %d bit in %d bytes, %d Hz, sync %d, feedback 0x%02X, paced by the input: %d", p.out.ch, p.out.bits,
         p.out.sub, p.rate, p.outSync, p.fbEp, p.in.on());
    if (!want_) return true;
    open();
    return pump_.running();
}

void Output::clearUsb()
{
    std::lock_guard<std::mutex> l(mx_);
    if (!plan_.valid()) return;
    if (pump_.running()) fadeOut(), closeAll();
    pump_.stop();
    io_.reset();
    plan_ = usb::Plan();
    usbDead_ = false;
    if (want_) open();
}

void Output::setUsbDepth(int ms) { pump_.setOptions(ms, 0, 0); }

// Down to silence, by the audio thread; it may have died meanwhile, so not for ever.
void Output::fadeOut()
{
    gainTo_.store(0);
    for (int i = 0; i < 40 && !silent_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
}

void Output::took()
{
    live_ = true;
}

void Output::lost()
{
    if (!live_) return;
    live_ = false;
    while (inHost_.exchange(true)) std::this_thread::yield();
    host_.suspend(nowNs());
    inHost_.store(false);
    host_.setLoad(0);
    wake_.notify_all();
}

void Output::closeAll()
{
    if (pump_.running() || io_)
    {
        pump_.stop();
        io_.reset();
    }
    if (out_)
    {
        out_->stop();
        out_->close();
        out_.reset();
    }
    lost();
}

bool Output::open()
{
    if (live_) return true;
    gain_ = 0;
    silent_.store(true);
    gainTo_.store(1);
    blockNs_ = 0;
    load_ = 0;
    while (inHost_.exchange(true)) std::this_thread::yield();
    if (!idleOn_) host_.drain();   // (nobody has listened)
    host_.resume();
    inHost_.store(false);
    if (plan_.valid() && !usbDead_)
    {
        io_ = std::make_unique<usb::UsbFd>(plan_.fd);
        pump_.setInput(false);
        rate_ = host::kRate;   // (the pump converts by itself)
        const int e = pump_.start(io_.get(), plan_);
        if (e == 0)
        {
            took();
            return true;
        }
        usbFailed(-e);
        io_.reset();
    }
    return openStream();
}

bool Output::openStream()
{
    auto self = shared_from_this();
    oboe::AudioStreamBuilder b;
    b.setDirection(oboe::Direction::Output)
        ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
        ->setSharingMode(oboe::SharingMode::Exclusive)
        ->setFormat(oboe::AudioFormat::Float)
        ->setFormatConversionAllowed(true)
        ->setChannelCount(2)
        ->setUsage(oboe::Usage::Media)
        ->setContentType(oboe::ContentType::Music)
        ->setDataCallback(std::shared_ptr<oboe::AudioStreamDataCallback>(self))
        ->setErrorCallback(std::shared_ptr<oboe::AudioStreamErrorCallback>(self));
    // (no rate asked for: the device's own is the one that gets a fast path, and the conversion is ours, known and tested)
    auto r = b.openStream(out_);
    if (r != oboe::Result::OK)
    {
        LOGI("no output: %s", oboe::convertToText(r));
        out_.reset();
        return false;
    }
    rate_ = out_->getSampleRate();
    feeder_.init(host::kRate, rate_);
    xSeen_ = 0;
    cooldown_ = 0;
    cur_ = bursts_.load() > 0 ? bursts_.load() : 2;
    out_->setBufferSizeInFrames(out_->getFramesPerBurst() * cur_);
    took();   // (before the first callback)
    r = out_->requestStart();
    if (r != oboe::Result::OK)
    {
        LOGI("the output does not start: %s", oboe::convertToText(r));
        out_->close();
        out_.reset();
        lost();
        return false;
    }
    LOGI("output: %s, %d Hz, burst %d, buffer %d, %s", out_->usesAAudio() ? "AAudio" : "OpenSL ES", rate_, out_->getFramesPerBurst(),
         out_->getBufferSizeInFrames(), oboe::convertToText(out_->getSharingMode()));
    return true;
}

// ------------------------------------------------------------------ the audio thread ---

// `frames` of the engine at its own rate, heard at `ns`.
void Output::play(float* out, int frames, int64_t ns)
{
    if (inHost_.exchange(true))   // (never while idle() or a load has it: that would be a bug, and silence is its mildest form)
    {
        std::memset(out, 0, (size_t)frames * 2 * sizeof(float));
        return;
    }
    host_.render(out, frames, ns, nowNs());
    inHost_.store(false);
    const float to = gainTo_.load(std::memory_order_relaxed);
    if (gain_ == to && to == 1.0f) return;
    for (int i = 0; i < frames; ++i)
    {
        gain_ = gain_ < to ? std::min(to, gain_ + kFadeStep) : std::max(to, gain_ - kFadeStep);
        out[2 * i] *= gain_;
        out[2 * i + 1] *= gain_;
    }
    silent_.store(gain_ == 0.0f);
}

oboe::DataCallbackResult Output::onAudioReady(oboe::AudioStream* s, void* data, int32_t frames)
{
    const int64_t t = nowNs();
    const double perFrame = 1e9 / rate_;
    // When the first frame of this block is heard. Timestamps jitter, the device's clock does not: what they say moves the
    // answer slowly. Without them (OpenSL ES) only the time of the call is known; a call can be late, but never early.
    int64_t pos, ns, at;
    const bool stamped = s->getTimestamp(CLOCK_MONOTONIC, &pos, &ns) == oboe::Result::OK;
    if (stamped) at = ns + (int64_t)((double)(s->getFramesWritten() - pos) * perFrame);
    else at = t + (int64_t)((double)(s->getBufferSizeInFrames() + s->getFramesPerBurst()) * perFrame);
    if (at < t) at = t;
    if (const int64_t d = at - blockNs_; blockNs_ && std::llabs(d) < 20000000) at = blockNs_ + d / (stamped ? 16 : d < 0 ? 40 : 400);
    blockNs_ = at + (int64_t)(frames * perFrame);
    latMs_.store(latMs_.load() + ((float)(at - t) / 1e6f - latMs_.load()) * 0.05f);

    feeder_.feed(static_cast<float*>(data), frames, at, [this](float* out, int n, int64_t when) { play(out, n, when); });
    const float load = (float)((double)(nowNs() - t) / ((double)frames * perFrame)) * 100.0f;
    load_ += (load - load_) * 0.02f;
    host_.setLoad(load_);
    tune(s);
    return oboe::DataCallbackResult::Continue;
}

// One more burst after an underrun, never less until the next start.
void Output::tune(oboe::AudioStream* s)
{
    const auto x = s->getXRunCount();
    const int v = x ? x.value() : 0;
    // A power-on (a session opened, the first block) takes longer than a block may: once, and no reason for a longer buffer.
    if (host_.boots() != boots_) boots_ = host_.boots(), grace_ = 100;
    if (grace_ > 0) --grace_, xSeen_ = v;
    if (v > xSeen_)
    {
        xruns_ += v - xSeen_;
        xSeen_ = v;
        if (!bursts_.load() && cooldown_ == 0) ++cur_, applyBuffer_ = true, cooldown_ = 200;
    }
    if (cooldown_ > 0) --cooldown_;
    if (applyBuffer_.exchange(false))
    {
        if (bursts_.load() > 0) cur_ = bursts_.load();
        s->setBufferSizeInFrames(std::min(s->getBufferCapacityInFrames(), s->getFramesPerBurst() * cur_));
    }
}

void Output::usbRender(float* out, int frames, const float*, int64_t ns)
{
    const int64_t t = nowNs();
    play(out, frames, ns);
    const float load = (float)((double)(nowNs() - t) / ((double)frames * kNsPerFrame)) * 100.0f;
    load_ += (load - load_) * 0.02f;
    host_.setLoad(load_);
}

void Output::usbLatency(int frames)
{
    latMs_.store(latMs_.load() + ((float)frames * 1000.0f / host::kRate - latMs_.load()) * 0.05f);
}

// ------------------------------------------------------------------ when an output goes away ---

void Output::onErrorAfterClose(oboe::AudioStream* s, oboe::Result e)
{
    LOGI("the output was closed: %s", oboe::convertToText(e));   // (headphones, Bluetooth, a USB device: another route)
    {
        std::lock_guard<std::mutex> l(mx_);
        if (!out_ || s != out_.get()) return;   // (a late call from a stream that has been replaced)
        out_.reset();
        lost();
        ++restarts_;
        if (!want_ || open()) return;
    }
    reopen();
}

void Output::usbFailed(int e)
{
    usbDead_ = true;
    usbErr_ = usb::errorText(e);
    LOGI("usb: %s (%d), back to the phone", usbErr_.c_str(), e);
}

// The interface is gone or refuses to work. As with headphones that are pulled out the piece stops, so that the phone does
// not start to shout; after that the phone is the output.
void Output::usbDead()
{
    static const int play = host::findControl("play");
    host_.send(host::Command{host::Command::Control, (int16_t)play, 0});
    std::thread([d = shared_from_this()] {
        {
            std::lock_guard<std::mutex> l(d->mx_);
            if (!d->plan_.valid() || d->pump_.running() || !d->pump_.fatal()) return;
            d->usbFailed(d->pump_.fatal());
            d->closeAll();
            ++d->restarts_;
            if (!d->want_ || d->open()) return;
        }
        d->reopen();
    }).detach();
}

// The new route may need a moment: five seconds of trying.
void Output::reopen()
{
    for (int i = 0; i < 25; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        std::lock_guard<std::mutex> l(mx_);
        if (!want_ || open()) return;
    }
}

// ------------------------------------------------------------------ while nothing sounds ---

void Output::idler()
{
    std::unique_lock<std::mutex> l(mx_);
    for (;;)
    {
        if (live_ || !idleOn_) wake_.wait(l);
        else
        {
            while (inHost_.exchange(true)) std::this_thread::yield();
            host_.idle(nowNs());
            inHost_.store(false);
            wake_.wait_for(l, std::chrono::milliseconds(30));
        }
    }
}

OutputInfo Output::info()
{
    std::lock_guard<std::mutex> l(mx_);
    OutputInfo i;
    i.running = live_;
    i.restarts = restarts_;
    i.usbError = usbErr_;
    i.latencyMs = live_ ? latMs_.load() : 0;
    if (pump_.running())
    {
        const auto s = pump_.stats();
        i.usb = i.lowLatency = i.exclusive = true;
        i.api = "USB direct";
        i.rate = pump_.plan().rate;
        i.burst = s.blockFrames;
        i.buffer = pump_.plan().rate / 1000 * s.depthMs;
        i.xruns = (int)s.underruns;
    }
    else if (out_)
    {
        i.api = out_->usesAAudio() ? "AAudio" : "OpenSL ES";
        i.exclusive = out_->getSharingMode() == oboe::SharingMode::Exclusive;
        i.lowLatency = out_->getPerformanceMode() == oboe::PerformanceMode::LowLatency;
        i.rate = rate_;
        i.burst = out_->getFramesPerBurst();
        i.buffer = out_->getBufferSizeInFrames();
        i.xruns = out_->isXRunCountSupported() ? xruns_.load() : -1;
    }
    return i;
}

} // namespace tp::droid
