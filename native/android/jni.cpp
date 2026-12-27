// SPDX-License-Identifier: GPL-3.0-only
// app.thirdplanet.Native: what Kotlin may ask of the instrument.
#include <jni.h>
#include <oboe/Oboe.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../host/host.h"
#include "../third-planet/src/power.h"
#include "output.h"
#include "usb/usb_io.h"
#include "usb/usb_midi.h"

using namespace tp;

namespace {

// One instrument a process, made at the first call and never destroyed.
struct App
{
    host::Host host;
    std::shared_ptr<droid::Output> out = std::make_shared<droid::Output>(host);
    std::mutex state;   // load(), session(), picture(), takeExport()
};
App& inst()
{
    static App* a = new App();
    return *a;
}

usb::MidiEncoder gEncoder[16];

std::vector<uint8_t> bytesOf(JNIEnv* env, jbyteArray a)
{
    std::vector<uint8_t> v;
    if (!a) return v;
    v.resize((size_t)env->GetArrayLength(a));
    env->GetByteArrayRegion(a, 0, (jsize)v.size(), reinterpret_cast<jbyte*>(v.data()));
    return v;
}
jbyteArray toBytes(JNIEnv* env, const uint8_t* p, size_t n)
{
    jbyteArray a = env->NewByteArray((jsize)n);
    if (a) env->SetByteArrayRegion(a, 0, (jsize)n, reinterpret_cast<const jbyte*>(p));
    return a;
}
std::string textOf(JNIEnv* env, jstring s)
{
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string r = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    return r;
}
// (UTF-8 to a Java string by way of its bytes: NewStringUTF wants another encoding for what is not in the BMP)
jstring toText(JNIEnv* env, const char* s) { return env->NewStringUTF(s); }
jobjectArray texts(JNIEnv* env, const std::vector<std::string>& v)
{
    jclass c = env->FindClass("java/lang/String");
    jobjectArray a = env->NewObjectArray((jsize)v.size(), c, nullptr);
    for (size_t i = 0; a && i < v.size(); ++i)
    {
        jstring s = toText(env, v[i].c_str());
        env->SetObjectArrayElement(a, (jsize)i, s);
        env->DeleteLocalRef(s);
    }
    return a;
}
jintArray ints(JNIEnv* env, const int* v, int n)
{
    jintArray a = env->NewIntArray(n);
    if (a) env->SetIntArrayRegion(a, 0, n, v);
    return a;
}
usb::Plan planOf(JNIEnv* env, jintArray a)
{
    int v[usb::Plan::kSize];
    if (!a || env->GetArrayLength(a) != usb::Plan::kSize) return {};
    env->GetIntArrayRegion(a, 0, usb::Plan::kSize, v);
    return usb::Plan::fromInts(v, usb::Plan::kSize);
}
const char* kindName(Kind k)
{
    switch (k)
    {
        case Kind::Knob: return "knob";
        case Kind::Voice: return "voice";
        case Kind::Piece: return "piece";
        case Kind::Walk: return "walk";
        case Kind::Switch: return "switch";
        case Kind::Action: return "action";
        case Kind::Step: return "step";
        case Kind::Accent: return "accent";
        case Kind::ChordRoot: return "root";
        case Kind::Master: return "master";
        case Kind::Sync: return "sync";
        case Kind::Link: return "link";
        case Kind::KeyMode: return "keymode";
        case Kind::PadBase: return "padbase";
        case Kind::LayerOut: return "layerout";
    }
    return "";
}

} // namespace

#define FN(name) JNIEXPORT JNICALL Java_app_thirdplanet_Native_##name

extern "C" {

// ---- the instrument ----
// Six strings a control: id, name, kind, "lo hi default", its flags (s: two states, c: a list), its number in the engine.
jobjectArray FN(controls)(JNIEnv* env, jclass)
{
    std::vector<std::string> v;
    for (const auto& d : kParams)
    {
        v.push_back(d.id);
        v.push_back(host::controlName(d));
        v.push_back(kindName(d.kind));
        v.push_back(std::to_string(host::controlLo(d)) + " " + std::to_string(host::controlHi(d)) + " " + std::to_string(host::controlDef(d)));
        v.push_back(std::string(host::isSwitch(d) ? "s" : "") + (host::isChoice(d) ? "c" : ""));
        v.push_back(std::to_string(d.code));
    }
    return texts(env, v);
}
jstring FN(text)(JNIEnv* env, jclass, jint i, jint v)
{
    char t[48] = "";
    if (i >= 0 && i < kNumControls) host::controlText(kParams[i], v, t, sizeof t);
    return toText(env, t);
}
// The value a control has in a piece as it comes, untouched.
jint FN(recipe)(JNIEnv*, jclass, jint i, jint piece) { return i >= 0 && i < kNumControls ? host::controlDefIn(kParams[i], piece) : 0; }
jint FN(leadNote)(JNIEnv*, jclass, jint pad, jint root, jint mode) { return host::leadNote(pad, root, mode); }
jstring FN(padName)(JNIEnv* env, jclass, jint k) { return toText(env, host::padName(k)); }
// What a chord's code reads (Snap's chord values), as the FM-1 spells it.
jstring FN(chord)(JNIEnv* env, jclass, jint code)
{
    char t[app::kChordTextMax] = "";
    app::chordText(code, t);
    return toText(env, t);
}
jboolean FN(set)(JNIEnv*, jclass, jint i, jint v)
{
    return inst().host.send(host::Command{host::Command::Control, (int16_t)i, (int16_t)v});
}
jboolean FN(pad)(JNIEnv*, jclass, jint k, jboolean down)
{
    return inst().host.send(host::Command{host::Command::Pad, (int16_t)k, (int16_t)(down ? 1 : 0)});
}
jboolean FN(releasePads)(JNIEnv*, jclass) { return inst().host.send(host::Command{host::Command::ReleasePads, 0, 0}); }
jint FN(pictureSize)(JNIEnv*, jclass) { return host::kSnSize; }
void FN(picture)(JNIEnv* env, jclass, jintArray to)
{
    App& a = inst();
    std::lock_guard<std::mutex> l(a.state);
    if (env->GetArrayLength(to) >= host::kSnSize) env->SetIntArrayRegion(to, 0, host::kSnSize, a.host.picture());
}

// ---- its state ----
// null: not yet (host.h, session())
jbyteArray FN(session)(JNIEnv* env, jclass)
{
    App& a = inst();
    std::lock_guard<std::mutex> l(a.state);
    host::Session s;
    if (!a.host.session(s)) return nullptr;
    const auto b = host::encodeSession(s);
    return toBytes(env, b.data(), b.size());
}
// 0 taken, 1 not a session of ours (damaged, too new), 2 the one before still waits: again in a moment.
// `play`: 0 comes back resting, 1 playing, -1 as it was saved. null: the pieces from their recipes.
jint FN(load)(JNIEnv* env, jclass, jbyteArray data, jint play)
{
    App& a = inst();
    host::Session s;
    if (data)
    {
        const auto b = bytesOf(env, data);
        if (!host::decodeSession(b.data(), b.size(), s)) return 1;
    }
    static const int kPlay = host::findControl("play");
    if (play >= 0) s.has[kPlay] = true, s.value[kPlay] = play ? 1 : 0;
    std::lock_guard<std::mutex> l(a.state);
    return a.host.load(s) ? 0 : 2;
}
jboolean FN(write)(JNIEnv* env, jclass, jstring path, jbyteArray data, jboolean backup)
{
    return host::writeFileSafely(textOf(env, path), bytesOf(env, data), backup);
}
// {name, json} of a progression asked for with Export; null: none ready
jobjectArray FN(progression)(JNIEnv* env, jclass)
{
    App& a = inst();
    prog::Progression p;
    {
        std::lock_guard<std::mutex> l(a.state);
        if (!a.host.takeExport(p)) return nullptr;
    }
    std::vector<char> j(prog::kJsonMax);
    if (prog::toJson(p, j.data(), (int)j.size()) <= 0) return nullptr;
    return texts(env, {p.name, j.data()});
}

// ---- MIDI ----
void FN(midiIn)(JNIEnv* env, jclass, jbyteArray d, jint off, jint n, jlong ns, jint src)
{
    if (n <= 0 || n > 65536) return;
    jbyte few[64];
    std::vector<jbyte> many;
    jbyte* b = few;
    if (n > 64) many.resize((size_t)n), b = many.data();
    env->GetByteArrayRegion(d, off, n, b);
    if (env->ExceptionCheck()) return;
    inst().host.midiBytes(reinterpret_cast<uint8_t*>(b), n, ns, src);
}
void FN(midiGone)(JNIEnv*, jclass) { inst().host.midiSourceGone(); }
// 4 bytes a message (its length, then the message) and its time; how many.
jint FN(midiPoll)(JNIEnv* env, jclass, jbyteArray data, jlongArray ts)
{
    const int cap = std::min({(int)env->GetArrayLength(data) / 4, (int)env->GetArrayLength(ts), 128});
    jbyte b[512];
    jlong t[128];
    int n = 0;
    host::MidiOut m;
    while (n < cap && inst().host.pollMidi(m))
    {
        b[4 * n] = (jbyte)m.size, b[4 * n + 1] = (jbyte)m.status, b[4 * n + 2] = (jbyte)m.d1, b[4 * n + 3] = (jbyte)m.d2;
        t[n++] = m.ns;
    }
    if (n) env->SetByteArrayRegion(data, 0, 4 * n, b), env->SetLongArrayRegion(ts, 0, n, t);
    return n;
}
void FN(midiOptions)(JNIEnv*, jclass, jboolean clockOut, jint inMs, jint outMs)
{
    inst().host.setClockOut(clockOut);
    inst().host.setClockOffsets(inMs, outMs);
}
void FN(midiSinks)(JNIEnv*, jclass, jboolean any) { inst().host.setMidiSinks(any); }

// ---- sound ----
// What OpenSL ES cannot tell by itself (Android 8.0): the device's own rate and block.
void FN(audioDefaults)(JNIEnv*, jclass, jint rate, jint burst)
{
    if (rate > 0) oboe::DefaultStreamValues::SampleRate = rate;
    if (burst > 0) oboe::DefaultStreamValues::FramesPerBurst = burst;
}
jboolean FN(audio)(JNIEnv*, jclass, jboolean on)
{
    if (on) return inst().out->start();
    inst().out->stop();
    return true;
}
// Something plays the sound now. Never waits, unlike audioNumbers().
jboolean FN(audioAlive)(JNIEnv*, jclass) { return inst().out->alive(); }
void FN(idle)(JNIEnv*, jclass, jboolean on) { inst().out->setIdle(on); }
void FN(bursts)(JNIEnv*, jclass, jint n) { inst().out->setBursts(n); }
// {running, usb, low latency, exclusive, rate, burst, buffer, underruns, restarts, latency in us}
jintArray FN(audioNumbers)(JNIEnv* env, jclass)
{
    const auto i = inst().out->info();
    const int v[] = {i.running, i.usb, i.lowLatency, i.exclusive, i.rate, i.burst, i.buffer, i.xruns, i.restarts, (int)(i.latencyMs * 1000)};
    return ints(env, v, 10);
}
jstring FN(audioApi)(JNIEnv* env, jclass) { return toText(env, inst().out->info().api); }

// ---- direct USB: Kotlin opens and claims the device ----
// How to play on an opened device, null: no format this driver can use. The values are usb::Plan's.
jintArray FN(usbPlan)(JNIEnv* env, jclass, jint fd, jbyteArray raw)
{
    const auto b = bytesOf(env, raw);
    usb::Plan p;
    usb::UsbFd io(fd);
    if (!usb::planOutput(usb::parseDescriptors(b.data(), (int)b.size(), usb::activeConfig(io)), io.speed(), p)) return nullptr;
    p.fd = fd;
    if (!p.valid()) return nullptr;
    int v[usb::Plan::kSize];
    p.toInts(v);
    return ints(env, v, usb::Plan::kSize);
}
// Chooses the stream and the rate on the claimed interfaces; the plan as the device really runs, null: refused.
jintArray FN(usbSetup)(JNIEnv* env, jclass, jintArray plan)
{
    usb::Plan p = planOf(env, plan);
    if (!p.valid()) return nullptr;
    usb::UsbFd io(p.fd);
    if (usb::setupDevice(io, p) < 0 || !p.valid()) return nullptr;
    int v[usb::Plan::kSize];
    p.toInts(v);
    return ints(env, v, usb::Plan::kSize);
}
jboolean FN(usbStart)(JNIEnv* env, jclass, jintArray plan) { return inst().out->setUsb(planOf(env, plan)); }
// After this nothing here uses the descriptor any more. A release goes usbStop, usbReset, close.
void FN(usbStop)(JNIEnv*, jclass) { inst().out->clearUsb(); }
jboolean FN(usbReset)(JNIEnv*, jclass, jint fd) { return usb::UsbFd(fd).reset() == 0; }
void FN(usbDepth)(JNIEnv*, jclass, jint ms) { inst().out->setUsbDepth(ms); }
// Why the phone has taken over from the device, "": it has not.
jstring FN(usbError)(JNIEnv* env, jclass) { return toText(env, inst().out->info().usbError.c_str()); }

// ---- MIDI of a device whose audio we drive ----
// {interface, endpoint in, endpoint out, packet in, packet out, cables in, cables out} or null
jintArray FN(usbMidiPort)(JNIEnv* env, jclass, jint fd, jbyteArray raw)
{
    usb::UsbFd io(fd);
    const auto b = bytesOf(env, raw);
    const auto m = usb::parseMidiPort(b.data(), (int)b.size(), usb::activeConfig(io));
    if (!m.valid()) return nullptr;
    for (auto& e : gEncoder) e = usb::MidiEncoder();
    const int v[7] = {m.iface, m.epIn, m.epOut, m.maxIn, m.maxOut, m.cablesIn, m.cablesOut};
    return ints(env, v, 7);
}
// One bulk read. Cable n is source src + n.
void FN(usbMidiIn)(JNIEnv* env, jclass, jbyteArray d, jint n, jlong ns, jint src)
{
    jbyte b[1024];
    if (n <= 0) return;
    n = std::min(n, (jint)sizeof b);
    env->GetByteArrayRegion(d, 0, n, b);
    if (env->ExceptionCheck()) return;
    usb::decodeMidi(reinterpret_cast<uint8_t*>(b), n, [&](int cable, const uint8_t* m, int k) { inst().host.midiBytes(m, k, ns, src + cable); });
}
// MIDI bytes to USB packets, 4 a byte at most; how many bytes. Only the thread that writes to the device may call it.
jint FN(usbMidiPack)(JNIEnv* env, jclass, jint cable, jbyteArray d, jint off, jint n, jbyteArray out, jint at)
{
    uint8_t b[256], o[1024];
    if (n <= 0 || n > 256 || env->GetArrayLength(out) - at < 4 * n) return 0;
    env->GetByteArrayRegion(d, off, n, reinterpret_cast<jbyte*>(b));
    if (env->ExceptionCheck()) return 0;
    const int w = gEncoder[cable & 15].encode(cable & 15, b, n, o);
    env->SetByteArrayRegion(out, at, w, reinterpret_cast<jbyte*>(o));
    return w;
}

} // extern "C"
