// SPDX-License-Identifier: GPL-3.0-only
// See host.h. The order of things in a block, the pads' banks, the switches, the layers' outs and the echo guard are
// the MPC port's (third-planet/src/ThirdPlanet.cpp, by Shostak); the clock, the queues and the picture are Android's.
#include "host.h"

#include <cmath>
#include <cstring>

#include "../third-planet/src/midi_out.h"
#include "engine_midi.h"

namespace tp::host {

namespace {
constexpr uint32_t kSwitchSettle = 2;
constexpr float kOutGainStep = 1.0f / 16.0f;   // a layer's voice fades out and in over 16 blocks (93 ms)
constexpr int kNoAct = -2, kLeadMidi = -1;
Host* gHost = nullptr;                          // (the engine is one a process, and so is its host)
constexpr double kNsPerFrame = 1e9 / kRate;
} // namespace

Host::Host()
{
    gHost = this;
    std::memset(noteAct_, kNoAct, sizeof noteAct_);
    for (int i = 0; i < kNumControls; ++i)
    {
        const ParamDef& d = kParams[i];
        own_[i] = controlDef(d);
        if (d.kind == Kind::Sync) idxSync_ = i;
        if (d.kind == Kind::KeyMode) idxKeys_ = i;
        if (d.kind == Kind::PadBase) idxBase_ = i;
        if (d.kind == Kind::LayerOut) idxOut_[d.code] = i;
    }
}

// ------------------------------------------------------------------ other threads ---

void Host::midiBytes(const uint8_t* b, int n, int64_t ns, int source)
{
    if (source < 0 || source > 63) return;
    parser_[source].feed(b, n, [&](uint8_t st, uint8_t d1, uint8_t d2) {
        const uint8_t type = st & 0xF0;
        const bool notes = type == 0x80 || type == 0x90 || type == 0xB0;
        const bool transport = st == 0xF8 || st == 0xFA || st == 0xFB || st == 0xFC || st == 0xF2;
        if ((notes || transport) && !midi_.push(MidiIn{ns, st, d1, d2, (uint8_t)source})) midiLost_.store(true, std::memory_order_release);
    });
}

bool Host::load(const Session& s)
{
    if (loadState_.load(std::memory_order_acquire) != 0) return false;
    loading_ = s;
    loadState_.store(1, std::memory_order_release);
    return true;
}

bool Host::session(Session& s)
{
    s = Session();
    if (loadState_.load(std::memory_order_acquire) != 0) return false;
    project_.update();
    picture_.update();   // (after the project: never the older one of the two)
    const Project& p = project_.front();
    if (p.boots == 0 || p.boots != picture_.front().v[kSnBoots]) return false;
    s.projectLen = p.len > 0 ? p.len : -1;
    if (p.len > 0) std::memcpy(s.project, p.data, (size_t)p.len);
    for (int i = 0; i < kNumControls; ++i)
        if (isSessionValue(kParams[i])) s.has[i] = true, s.value[i] = picture_.front().v[kSnControls + i];
    return true;
}

const int32_t* Host::picture()
{
    picture_.update();
    return picture_.front().v;
}

bool Host::takeExport(tp::prog::Progression& p)
{
    if (exportState_.load(std::memory_order_acquire) != 1) return false;
    p = export_;
    exportState_.store(0, std::memory_order_release);
    return true;
}

// ------------------------------------------------------------------ power-on ---

void Host::boot()
{
    tp::midiout::powerOn();   // (what the engine had sent is let go)
    echo_.forget();
    numMarks_ = firstLoose_ = 0;
    tp::app::storeWrite(start_.projectLen > 0 ? start_.project : nullptr, start_.projectLen > 0 ? start_.projectLen : -1);
    tp::app::boot();
    pos_ = tp::kChunk;
    chunks_ = 0;
    playAsked_ = true;   // (app::boot() has asked the engine to play)
    playUntil_ = kSwitchSettle;
    frames_ = 0;
    ++boots_;
    lastPad_ = 0;
    std::memset(acts_, 0, sizeof acts_);
    std::memset(touch_, 0, sizeof touch_);
    std::memset(noteCount_, 0, sizeof noteCount_);
    std::memset(noteAct_, kNoAct, sizeof noteAct_);
    follower_.reset();
    marks_.reset();
    syncWas_ = false;
    tempoSent_ = 0;
    for (int i = 0; i < kNumControls; ++i)
    {
        settle_[i] = 0;
        if (isOwn(kParams[i])) own_[i] = start_.has[i] ? start_.value[i] : controlDef(kParams[i]);
    }
    // What the FM-1 never saves, in the controls' order, as the MPC gives it back after a project's load.
    for (int i = 0; i < kNumControls; ++i)
    {
        if (!start_.has[i] || !isSessionValue(kParams[i]) || isOwn(kParams[i])) continue;
        control(i, start_.value[i]);
    }
    if (own_[idxSync_]) control(idxSync_, 1);
    layerOuts(true);
    tp::app::Event drop[tp::app::kNumEvents];   // (set through the hand's setters, but not by a hand: not logged)
    while (tp::app::takeEvents(drop, tp::app::kNumEvents) > 0) {}
    sky_.reset();
    skyCarry_ = 0;
    booted_ = true;
}

// ------------------------------------------------------------------ controls ---

void Host::settle(int i, int v)
{
    shown_[i] = v;
    settle_[i] = chunks_ + kSwitchSettle;
}

void Host::control(int i, int v)
{
    if (i < 0 || i >= kNumControls) return;
    const ParamDef& d = kParams[i];
    const int lo = controlLo(d), hi = controlHi(d);
    v = v < lo ? lo : v > hi ? hi : v;
    switch (d.kind)
    {
        case Kind::Knob:
            tp::app::knob(d.code, v);
            if (d.code == P_TEMPO) tempoAge_ = 1 << 20;   // (following: the leader's tempo goes on top again)
            break;
        case Kind::Voice: tp::app::voice(d.code, v); break;
        case Kind::Piece: tp::app::setPiece(v); tempoAge_ = 1 << 20; break;
        case Kind::Walk: tp::app::walk(v); break;
        case Kind::Sync:
            own_[i] = v;
            if (v && !syncWas_)
            {
                follower_.reset();
                tp::app::midiIn(0x0Fu | 0xFCu << 8);   // rest until the leader starts, as on the MPC
            }
            else if (!v && syncWas_)
            {
                pushTempo(0);
                setSwitch(kSwPlay, true);   // back to its own clock: it plays on, or starts if it rested
            }
            syncWas_ = v != 0;
            break;
        case Kind::KeyMode:
        case Kind::PadBase:
            if (own_[i] != v) releaseMidi();   // (a note held now meant something else)
            own_[i] = v;
            break;
        case Kind::Master:
        case Kind::LayerOut:
        case Kind::Link: own_[i] = v; break;
        case Kind::Switch: setSwitch(d.code, v != 0); settle(i, v); break;
        case Kind::Action: if (v) act(d.code); break;
        case Kind::Step: tp::app::setStep(d.code, v != 0); settle(i, v); break;
        case Kind::Accent: tp::app::setAccent(d.code, v != 0); settle(i, v); break;
        case Kind::ChordRoot: tp::app::setChordRoot(v); settle(i, v); break;
    }
}

void Host::setSwitch(int code, bool on)
{
    using namespace tp;
    if (code == kSwHold) app::setHold(on);
    else if (code == kSwLock) app::setLock(on);
    else if (code == kSwPlay)
    {
        // app::play() goes by what the engine does now and does not see what was asked for in this same block: "Sync off,
        // then Stop" would start the piece.
        const bool pending = (int32_t)(chunks_ - playUntil_) < 0;
        if (pending && playAsked_ == on) return;
        if (pending && app::playing() == on) en_play(on ? 1 : 0);
        else app::play(on);
        playAsked_ = on;
        playUntil_ = chunks_ + kSwitchSettle;
    }
    else if (code >= kSwMute0 && code < kSwMute0 + app::kNumLayers) app::setMute(code - kSwMute0, on);
    else if (code >= kSwSolo0 && code < kSwSolo0 + app::kNumLayers) app::setSolo(code - kSwSolo0, on);
}

bool Host::switchValue(int code)
{
    using namespace tp;
    if (code == kSwHold) return app::held();
    if (code == kSwLock) return app::locked();
    if (code == kSwPlay) return app::playing();
    if (code >= kSwMute0 && code < kSwMute0 + app::kNumLayers) return app::muted(code - kSwMute0);
    if (code >= kSwSolo0 && code < kSwSolo0 + app::kNumLayers) return app::soloed(code - kSwSolo0);
    return false;
}

void Host::act(int code)
{
    using namespace tp;
    switch (code)
    {
        case kActForget: app::forget(); return;
        case kActNext: app::nextChord(); return;
        case kActNewChords: app::newChords(); return;
        case kActShakeAll: app::shakeAll(); return;
        case kActReset: app::resetPiece(); tempoAge_ = 1 << 20; return;
        case kActExport:
            if (exportState_.load(std::memory_order_acquire) != 0) return;   // (the last one still waits)
            app::progression(&export_);
            ++exports_;
            exportState_.store(1, std::memory_order_release);
            return;
        default:
            if (code >= kActNudge0 && code < kActNudge0 + app::kNumNudge) app::nudgeLayer(code - kActNudge0, false);
            else if (code >= kActShake0 && code < kActShake0 + app::kNumNudge) app::nudgeLayer(code - kActShake0, true);
            return;
    }
}

int Host::current(int i) const
{
    using namespace tp;
    const ParamDef& d = kParams[i];
    if (isOwn(d)) return own_[i];
    if ((int32_t)(chunks_ - settle_[i]) < 0) return shown_[i];
    switch (d.kind)
    {
        case Kind::Knob: return app::knobValue(d.code);
        case Kind::Voice: return app::par(d.code);
        case Kind::Piece: return app::piece();
        case Kind::Walk: return app::walkValue();
        case Kind::Switch: return switchValue(d.code) ? 1 : 0;
        case Kind::Step: return app::step(d.code) ? 1 : 0;
        case Kind::Accent: return app::accent(d.code) ? 1 : 0;
        case Kind::ChordRoot: return app::chordRoot();
        default: return 0;
    }
}

void Host::takeCommands()
{
    Command c;
    while (commands_.pop(c))
        switch (c.type)
        {
            case Command::Control: control(c.a, c.b); break;
            case Command::Pad: pad(c.a, c.b != 0); break;
            case Command::ReleasePads:
                for (int k = 0; k < kPadSpan; ++k)
                    while (touch_[k]) pad(k, false);
                break;
            case Command::Export: act(kActExport); break;
        }
}

// ------------------------------------------------------------------ pads and MIDI in ---

void Host::press(int k, bool down)
{
    if (k < 0 || k >= kPadSpan) return;
    if (down ? acts_[k]++ != 0 : (acts_[k] == 0 || --acts_[k] != 0)) return;
    if (k < kPadLeadN) tp::app::padLead(k, down);
    else if (k < kPadLeadN + kPadFxN) tp::app::padFx(k - kPadLeadN, down);
    else tp::app::padMove(k - kPadLeadN - kPadFxN, down);
}

void Host::pad(int k, bool down)
{
    if (k < 0 || k >= kPadSpan) return;
    if (down)
    {
        if (touch_[k] == 100) return;
        ++touch_[k];
        press(k, true);
        lastPad_ = 200 + k;
    }
    else if (touch_[k])   // (a release after a power-on in between: nothing to let go)
    {
        --touch_[k];
        press(k, false);
    }
}

void Host::note(int n, int velocity)
{
    if (velocity)
    {
        if (noteCount_[n] < 255 && noteCount_[n]++ > 0) return;   // (already down: the first press acts)
        const int k = n - own_[idxBase_];
        noteAct_[n] = own_[idxKeys_] == 0 && k >= 0 && k < kPadSpan ? (int8_t)k : (int8_t)kLeadMidi;
        if (noteAct_[n] == kLeadMidi) tp::app::midiIn(0x09u | 0x90u << 8 | (uint32_t)n << 16 | (uint32_t)velocity << 24);
        else press(noteAct_[n], true);
        lastPad_ = noteAct_[n] >= 0 ? 200 + noteAct_[n] : n + 1;
    }
    else if (noteCount_[n] > 0 && --noteCount_[n] == 0)
    {
        if (noteAct_[n] == kLeadMidi) tp::app::midiIn(0x08u | 0x80u << 8 | (uint32_t)n << 16);
        else press(noteAct_[n], false);
        noteAct_[n] = kNoAct;
    }
}

void Host::releaseMidi()
{
    for (int n = 0; n < 128; ++n)
        if (noteCount_[n]) noteCount_[n] = 1, note(n, 0);
}

void Host::releaseAll()
{
    releaseMidi();
    for (int k = 0; k < kPadSpan; ++k)
        while (touch_[k]) pad(k, false);
}

void Host::takeMidi(int64_t, int64_t)
{
    if (midiOff_.exchange(false, std::memory_order_acq_rel)) releaseMidi();
    MidiIn m;
    const bool sync = own_[idxSync_] != 0;
    while (midi_.pop(m))
    {
        if (m.status >= 0xF0)
        {
            if (!sync) continue;   // (on its own tempo it hears no clock, as the MPC version with Sync off)
            switch (m.status)
            {
                case 0xF8: follower_.tick(m.ns); break;
                case 0xFA: follower_.start(); break;
                case 0xFB: follower_.cont(); break;
                case 0xFC: follower_.stop(); break;
                case 0xF2: follower_.position(m.d1 | m.d2 << 7); break;
                default: break;
            }
            continue;
        }
        if (echo_.isEcho(m.ns, m.status, m.d1, m.d2)) continue;   // (its own notes, come back through another device)
        const uint8_t type = m.status & 0xF0;
        if (type == 0x90 || type == 0x80) note(m.d1 & 127, type == 0x90 ? m.d2 : 0);
        else if (type == 0xB0 && (m.d1 == 120 || m.d1 == 123)) releaseMidi();
    }
    if (midiLost_.exchange(false, std::memory_order_acq_rel)) releaseMidi(), echo_.forget();   // (more than the queue holds: a note-off may be among what is lost)
}

// ------------------------------------------------------------------ clock ---

// The leader's tempo for what the engine counts in beats of its own tempo (the echo's time). Straight to the engine:
// the project keeps the piece's tempo. 0: the project's again.
void Host::pushTempo(int bpm)
{
    if (bpm == 0)
    {
        if (tempoSent_) en_set(P_TEMPO, tp::app::par(P_TEMPO));
        tempoSent_ = 0;
        return;
    }
    if (bpm == tempoSent_ && ++tempoAge_ < 64) return;
    tempoAge_ = 0;
    tempoSent_ = bpm;
    en_set(P_TEMPO, bpm);
}

void Host::follow(int64_t ns, int64_t nowNs)
{
    if (!own_[idxSync_]) return;
    follower_.advance(ns - offsetIn_.load(std::memory_order_relaxed), nowNs, [](ClockEvent e) {
        const uint32_t st = e == ClockEvent::Tick ? 0xF8u : e == ClockEvent::Start ? 0xFAu : e == ClockEvent::Continue ? 0xFBu : 0xFCu;
        tp::app::midiIn(0x0Fu | st << 8);
    });
    if (follower_.locked())
    {
        const en_param_t* p = en_param_info(P_TEMPO);
        const double bpm = follower_.bpm();
        int want = (int)std::lround(bpm);
        if (tempoSent_ && std::fabs(bpm - tempoSent_) < 0.75) want = tempoSent_;   // (no to and fro between two values)
        pushTempo(want < p->lo ? p->lo : want > p->hi ? p->hi : want);
    }
}

// ------------------------------------------------------------------ MIDI out ---

void engineMidi(uint32_t st, uint32_t d1, uint32_t d2)
{
    Host* h = gHost;
    if (!h) return;
    if (st < 0xF0u)
    {
        tp::midiout::fromEngine(st, d1, d2);   // (the layers' filter; what passes waits in its ring)
        h->collectMidi(false, 0);
        return;
    }
    double at = 0;
    if (st == 0xF8u) at = h->marks_.tick(h->frames_, tp::kChunk, kRate * 60.0 / (24.0 * (double)tp::app::par(P_TEMPO)));
    else h->marks_.start();
    h->collectMidi(true, at);
    if (h->numMarks_ < 512) h->marksBuf_[h->numMarks_++] = Host::Mark{(uint8_t)st, 0, 0, (float)at};
    h->firstLoose_ = h->numMarks_;
}

// The notes that have passed the layers' filter, into this block's list. Notes come just before the clock they belong to,
// so a clock (atMark) gives its place to those since the one before.
void Host::collectMidi(bool atMark, double at)
{
    uint32_t e;
    const float last = firstLoose_ > 0 ? marksBuf_[firstLoose_ - 1].at : 0.0f;
    while (tp::midiout::take(e))
        if (numMarks_ < 512)
            marksBuf_[numMarks_++] = Mark{(uint8_t)tp::midiout::statusOf(e), (uint8_t)tp::midiout::d1Of(e), (uint8_t)tp::midiout::d2Of(e), last};
    if (atMark)
        for (int i = firstLoose_; i < numMarks_; ++i) marksBuf_[i].at = (float)at;
}

void Host::sendMidi(int64_t ns, int64_t now)
{
    collectMidi(false, 0);
    const bool clock = clockOut_.load(std::memory_order_relaxed) && !own_[idxSync_];
    const bool sinks = sinks_.load(std::memory_order_acquire) && !quiet_;
    const int64_t base = ns + offsetOut_.load(std::memory_order_relaxed);
    const auto put = [&](uint8_t st, uint8_t d1, uint8_t d2, int size, double at) {
        if (!sinks) return;
        // Nothing overtakes what was sent before: a note-off sent as the sound stops is younger than a note-on that waits for
        // its time. (More than a second ahead is no output's latency but a clock gone wrong, and not waited for.)
        int64_t t = base + (int64_t)(at * kNsPerFrame);
        if (t < lastOut_ && lastOut_ - t < 1000000000) t = lastOut_;
        lastOut_ = t;
        out_.push(MidiOut{t, st, d1, d2, (uint8_t)size});
        echo_.sent(now, t, st, d1, d2);
    };
    // Turned on while it plays: the other side starts now, in the middle; turned off: it stops.
    if (clock != clockWasOut_)
    {
        clockWasOut_ = clock;
        if (!clock) { if (clockRuns_) put(0xFC, 0, 0, 1, 0); clockRuns_ = false; }
        else if (tp::app::playing()) { put(0xFB, 0, 0, 1, 0); clockRuns_ = true; }
    }
    for (int i = 0; i < numMarks_; ++i)
    {
        const Mark& m = marksBuf_[i];
        if (m.status >= 0xF0)
        {
            if (!clock) continue;
            if (m.status == 0xFA || m.status == 0xFB) clockRuns_ = true;
            if (m.status == 0xFC) clockRuns_ = false;
            put(m.status, 0, 0, 1, m.at);
        }
        else put(m.status, m.d1, m.d2, 3, m.at);
    }
    numMarks_ = firstLoose_ = 0;
}

// The layers' outs, once a block before anything plays (the MPC port's layerOuts).
void Host::layerOuts(bool snap)
{
    bool any = clockOut_.load(std::memory_order_relaxed);
    for (int l = 0; l < 4; ++l)
    {
        const int m = own_[idxOut_[l]];
        tp::midiout::setMode(l, m);
        any = any || m != tp::midiout::kSound;
        target_[l] = m == tp::midiout::kMidi ? 0.0f : 1.0f;
        if (snap) gain_[l] = target_[l];
    }
    if (any) tp::app::setMidiOut(true);
}

// ------------------------------------------------------------------ sound ---

void Host::chunk(int64_t ns, int64_t nowNs)
{
    if (loadState_.load(std::memory_order_acquire) == 1)
    {
        start_ = loading_;
        loadState_.store(0, std::memory_order_release);
        booted_ = false;
    }
    if (!booted_)
    {
        boot();
        sendMidi(ns, nowNs);
    }
    takeCommands();
    layerOuts(false);
    tp::midiout::tick(tp::kChunk);
    tp::app::setMaster((uint32_t)own_[0] * 2048u / 100u);   // (control 0 is Volume: params.h)
    takeMidi(ns, nowNs);
    follow(ns, nowNs);
    for (int l = 0; l < 4; ++l)
    {
        const float d = target_[l] - gain_[l];
        gain_[l] = d > kOutGainStep ? gain_[l] + kOutGainStep : d < -kOutGainStep ? gain_[l] - kOutGainStep : target_[l];
        tp_layer_gain[l] = gain_[l];
    }
    while (!tp::app::stepMs(buf_)) {}
    sendMidi(ns, nowNs);
    pos_ = 0;
    ++chunks_;
    frames_ += tp::kChunk;
    watch();
}

void Host::render(float* out, int frames, int64_t ns, int64_t nowNs)
{
    int done = 0;
    while (done < frames)
    {
        if (pos_ >= tp::kChunk) chunk(ns + (int64_t)(done * kNsPerFrame), nowNs);
        int n = frames - done;
        if (n > tp::kChunk - pos_) n = tp::kChunk - pos_;
        for (int i = 0; i < 2 * n; ++i)
        {
            float x = (float)buf_[2 * pos_ + i] * tp::kOutScale;
            x = x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x;   // (Volume above 100% can go past full scale)
            out[2 * done + i] = x;
        }
        pos_ += n;
        done += n;
    }
    publish();
}

void Host::idle(int64_t nowNs)
{
    // The piece's time stands still while nothing is heard. A command still has to reach the engine and show, and that
    // costs a few unheard blocks (23 ms of the piece); a round without one costs none.
    if (!booted_ || loadState_.load(std::memory_order_acquire) == 1 || !commands_.empty() || !midi_.empty() || midiOff_.load(std::memory_order_acquire)) idleRuns_ = 4;
    if (idleRuns_ == 0) return;
    --idleRuns_;
    // Nothing of these blocks goes out over MIDI: their notes would hang until the sound comes back.
    quiet_ = true;
    chunk(nowNs, nowNs);
    tp::midiout::flushAll();
    sendMidi(nowNs, nowNs);
    quiet_ = false;
    clockRuns_ = clockWasOut_ = false;
    pos_ = tp::kChunk;
    publish();
}

void Host::suspend(int64_t nowNs)
{
    if (!booted_) return;
    releaseAll();
    echo_.forget();   // (the echoes of the note-offs below find no note of theirs and do nothing)
    tp::midiout::flushAll();
    lastOut_ += lastOut_ > nowNs ? 1 : 0;   // (after a note-on of the same time, whoever sorts them)
    sendMidi(nowNs, nowNs);
    if (clockRuns_ && sinks_.load(std::memory_order_acquire)) out_.push(MidiOut{lastOut_ > nowNs ? lastOut_ : nowNs, 0xFC, 0, 0, 1});
    clockRuns_ = false;
    clockWasOut_ = false;   // (heard again: sendMidi() sends Continue)
    publish();
}

void Host::drain()
{
    MidiIn m;
    while (midi_.pop(m)) {}
    midiLost_.store(false, std::memory_order_release);
    echo_.forget();
    if (booted_) releaseMidi();
}

void Host::resume() { follower_.reset(); }

// ------------------------------------------------------------------ the screen ---

void Host::watch()
{
    using namespace tp::app;
    Event events[kNumEvents];
    tp::sky::SkyInput in;
    in.playing = playing();
    in.held = held();
    for (int q = 0; q < 2; ++q) in.hits[q] = seqHits(q), in.reps[q] = seqReps(q);
    for (int l = 0; l < tp::sky::kPlanets; ++l) in.heard[l] = layerHeard(l), in.act[l] = layerActivity(l);
    in.numEvents = takeEvents(events, kNumEvents);
    in.events = events;
    in.piece = piece();
    skyCarry_ += (long long)tp::kChunk * 1000;
    const int ms = (int)(skyCarry_ / kRate);
    skyCarry_ %= kRate;
    sky_.advance(in, ms);
    if ((chunks_ & 7u) == 0 || chunks_ == 1 || quiet_)   // (the project as a save would write it: every 46 ms, at once after a power-on, and with each idle block, for there may be no eighth)
    {
        Project& p = project_.back();
        p.boots = boots_;
        p.len = snapshot(p.data, kStoreMax);
        project_.publish();
    }
}

void Host::publish()
{
    using namespace tp::app;
    int32_t* v = picture_.back().v;
    for (int i = 0; i < kNumControls; ++i) v[kSnControls + i] = current(i);
    v[kSnPad] = lastPad_;
    v[kSnChord] = chordCode();
    v[kSnNext] = nextChordCode();
    v[kSnNextIn] = barsToNextChord();
    v[kSnSection] = section();
    v[kSnPhrase] = phraseBar();
    v[kSnEvolve] = evolveChance();
    const int pos = progPos(), count = progCount();
    v[kSnProg] = !loopMode() ? walkCharacter() % EN_NWALK : pos < 0 || count < 1 ? -1 : 16 + pos * 16 + count;
    v[kSnProgPos] = pos;
    bool last = false;
    v[kSnRing] = ringDots(&last);
    v[kSnRingLast] = last ? 1 : 0;
    v[kSnPlaying] = playing() ? 1 : 0;
    v[kSnHeld] = held() ? 1 : 0;
    v[kSnLocked] = locked() ? 1 : 0;
    v[kSnExternal] = external() ? 1 : 0;
    v[kSnSolo] = soloed() ? 1 : 0;
    v[kSnClock] = !own_[idxSync_] ? 0 : follower_.lost() ? 5 : !follower_.locked() ? 1 : follower_.waiting() ? 3
                  : playing() ? 4 : 2;
    v[kSnClockBpm] = own_[idxSync_] ? (int)std::lround(follower_.bpm() * 100.0) : par(P_TEMPO) * 100;
    for (int q = 0; q < 2; ++q)
    {
        v[kSnStep0 + q] = playing() ? loopStep(q) : -1;
        v[kSnHits0 + q] = (int32_t)seqHits(q);
        v[kSnReps0 + q] = (int32_t)seqReps(q);
    }
    v[kSnDensity] = densityShift();
    v[kSnDensityWay] = densityHeading();
    v[kSnLoad] = load_.load(std::memory_order_relaxed);
    v[kSnExport] = exports_;
    v[kSnBoots] = boots_;
    for (int i = 0; i < EN_NPROG; ++i)
    {
        v[kSnSlot + i] = (int)slotState(i);
        v[kSnSlotChord + i] = slotChordCode(i);
    }
    for (int l = 0; l < kNumLayers; ++l)
    {
        const float a = layerActivity(l), d = filterDrift(l);
        v[kSnAct + l] = a > 0.0f ? (a >= 1.0f ? 1000 : (int)(a * 1000.0f)) : 0;
        v[kSnHeard + l] = layerHeard(l) ? 1 : 0;
        v[kSnDrift + l] = d == d ? (int)(d * 100.0f) : 0;
        v[kSnDriftWay + l] = filterHeading(l);
    }
    for (int l = 0; l < kNumNudge; ++l) v[kSnFlash + l] = sky_.flash(l);
    for (int l = 0; l < tp::sky::kLogLines; ++l)
    {
        v[kSnLogSerial + l] = sky_.logSerial(l);
        char t[32] = {};
        std::strncpy(t, sky_.logText(l), sizeof t - 1);
        std::memcpy(&v[kSnLog + 8 * l], t, sizeof t);
    }
    picture_.publish();
}

} // namespace tp::host
