// SPDX-License-Identifier: GPL-3.0-only
// Third Planet without an MPC around it: what ThirdPlanet.cpp is to the MPC, this is to a phone. It runs the FM-1's app
// and engine (tp::app), feeds them the controls, the pads, MIDI and clock, and hands back sound, MIDI and a picture of
// the state for the screen. Portable: no Android in here.
//
// Threads. render() belongs to the audio thread; it never locks, allocates or touches files. Everything else is
// called from other threads and goes through queues. While no audio thread runs, idle() does its part (never at the same
// time: the audio device sees to that). One Host a process: the engine is one set of C globals.
#pragma once
#include <atomic>
#include <cstdint>

#include "../third-planet/src/engine.h"
#include "../third-planet/src/progression.h"
#include "../third-planet/src/sky.h"
#include "clock.h"
#include "controls.h"
#include "echo.h"
#include "midi_parse.h"
#include "ring.h"
#include "session.h"

namespace tp::host {

constexpr int kRate = 44100;

struct Command
{
    enum Type : uint8_t { Control, Pad, ReleasePads, Export } type;
    int16_t a, b;   // Control: index, value. Pad: 0..39, down
};
struct MidiIn { int64_t ns; uint8_t status, d1, d2, source; };
struct MidiOut { int64_t ns; uint8_t status, d1, d2, size; };

// The state for the screen, a flat array (app/.../Snap.kt has the same numbers).
enum Snap : int
{
    kSnControls = 0,                        // every control's value, kParams' order
    kSnPad = 256,                           // what the last pad or note did: 0 none, note + 1, 200 + pad
    kSnChord, kSnNext, kSnNextIn,           // chord codes; bars to the next chord (-2 on hold, -1 none)
    kSnSection, kSnPhrase, kSnEvolve, kSnProg,
    kSnRing,                                // dots 0..32, -1 none
    kSnRingLast,
    kSnPlaying, kSnHeld, kSnLocked, kSnExternal, kSnSolo,
    kSnClock,                               // 0 own tempo; following: 1 waiting for a clock, 2 clock there and resting,
                                            // 3 waiting for the bar, 4 running, 5 the clock is lost
    kSnClockBpm,                            // the leader's tempo x 100
    kSnStep0, kSnStep1,                     // the step each sequence plays, -1 resting
    kSnHits0, kSnHits1, kSnReps0, kSnReps1, // notes and repeats so far
    kSnDensity, kSnDensityWay,
    kSnLoad,                                // the audio thread's load, percent x 10
    kSnProgPos,
    kSnExport,                              // progressions made ready so far
    kSnBoots,                               // power-ons so far
    kSnSlot = 288,                          // x 8: 0 a gap, 1 the walk's, 2 written
    kSnSlotChord = 296,                     // x 8
    kSnAct = 304,                           // x 5: how much a layer sounds, 0..1000
    kSnHeard = 309,                         // x 5
    kSnDrift = 314,                         // x 5: the filter's drift, hundredths of an octave
    kSnDriftWay = 319,                      // x 5
    kSnFlash = 324,                         // x 6: ms left of a nudge's flash (Drone, Seq, Lead, Seq 2, Space, Atmos)
    kSnLogSerial = 330,                     // x 3
    kSnLog = 336,                           // 3 x 8: 32 bytes of UTF-8 each
    kSnSize = 360
};
static_assert(kNumControls <= kSnPad, "the controls fit before the display values");

struct Picture { int32_t v[kSnSize]; };
struct Project { int boots, len; uint8_t data[tp::app::kStoreMax]; };   // boots: of which power-on

class Host
{
public:
    Host();

    // ---- any thread ----
    bool send(const Command& c) { return commands_.push(c); }
    void midiBytes(const uint8_t* b, int n, int64_t ns, int source);   // one thread a source; source 0..63
    void midiSourceGone() { midiOff_.store(true, std::memory_order_release); }   // its held notes are let go
    void setClockOut(bool on) { clockOut_.store(on, std::memory_order_relaxed); }
    void setClockOffsets(int inMs, int outMs) { offsetIn_.store(inMs * 1000000), offsetOut_.store(outMs * 1000000); }
    void setMidiSinks(bool any) { sinks_.store(any, std::memory_order_release); }

    // ---- one thread (the app's) ----
    bool load(const Session& s);                   // taken by the next block; false: the last one still waits
    // The state as last published. false: there is none yet, or a load waits, or the first block after one has not run: what
    // could be read is not the state, and must not be written over a good one.
    bool session(Session& s);
    const int32_t* picture();                      // kSnSize values
    bool takeExport(tp::prog::Progression& p);     // a progression asked for with Export
    bool pollMidi(MidiOut& m) { return out_.pop(m); }   // (the MIDI out thread)

    // ---- the audio thread ----
    // `ns`: when the first frame is heard (CLOCK_MONOTONIC). Interleaved stereo at 44100 Hz.
    void render(float* out, int frames, int64_t ns, int64_t nowNs);
    // ---- while there is no audio thread ----
    void idle(int64_t nowNs);                      // commands taken, the picture published
    void suspend(int64_t nowNs);                   // the sound stops: what plays over MIDI is let go
    void resume();                                 // it goes on: followers continue
    void drain();                                  // nobody has listened for a while: what came in meanwhile is forgotten
    int boots() const { return boots_; }
    void setLoad(float percent) { load_.store((int)(percent * 10.0f), std::memory_order_relaxed); }

private:
    friend void engineMidi(uint32_t, uint32_t, uint32_t);
    void boot();
    void chunk(int64_t ns, int64_t nowNs);
    void takeCommands();
    void control(int i, int v);
    void setSwitch(int code, bool on);
    static bool switchValue(int code);
    void act(int code);
    int current(int i) const;
    void settle(int i, int v);
    void pad(int k, bool down);
    void press(int k, bool down);                  // an act of the banks, counted: touch and MIDI may hold the same one
    void takeMidi(int64_t ns, int64_t nowNs);
    void note(int n, int velocity);
    void releaseMidi();
    void releaseAll();
    void layerOuts(bool snap);
    void follow(int64_t ns, int64_t nowNs);
    void pushTempo(int bpm);
    void collectMidi(bool atMark, double at);
    void sendMidi(int64_t ns, int64_t now);
    void watch();
    void publish();

    Inbox<Command, 1024> commands_;
    Inbox<MidiIn, 1024> midi_;
    MidiParser parser_[64];
    Ring<MidiOut, 2048> out_;
    std::atomic<bool> midiOff_{false}, midiLost_{false}, clockOut_{false}, sinks_{false};
    std::atomic<int> offsetIn_{0}, offsetOut_{0}, load_{0};

    Latest<Picture> picture_;
    Latest<Project> project_;
    std::atomic<int> loadState_{0};                // 0 free, 1 waiting to be taken
    Session loading_;
    std::atomic<int> exportState_{0};              // 0 free, 1 ready
    tp::prog::Progression export_{};
    int exports_ = 0, boots_ = 0;

    // the audio thread's
    Session start_;                                // what the next power-on starts from
    bool booted_ = false;
    int32_t own_[kNumControls] = {};               // Third Planet's own settings (isOwn)
    int32_t shown_[kNumControls] = {};             // a switch keeps the hand's value for a few blocks ...
    uint32_t settle_[kNumControls] = {};           // ... until this one (Hold and Play are a block late)
    bool playAsked_ = false;                       // what Play was last set to; the engine has it a block or two later ...
    uint32_t playUntil_ = 0;                       // ... and until then this is what counts
    int idleRuns_ = 0;                             // blocks idle() still owes to what it was given
    int idxSync_ = 0, idxKeys_ = 0, idxBase_ = 0, idxOut_[4] = {};
    int32_t buf_[2 * tp::kChunk] = {};
    int pos_ = tp::kChunk;
    uint32_t chunks_ = 0;
    float gain_[4] = {1, 1, 1, 1}, target_[4] = {1, 1, 1, 1};
    uint8_t acts_[kPadSpan] = {}, touch_[kPadSpan] = {};
    uint8_t noteCount_[128] = {};
    int8_t noteAct_[128] = {};
    int lastPad_ = 0;

    ClockFollower follower_;
    bool syncWas_ = false;
    int tempoSent_ = 0;                            // the leader's tempo as the engine has it, 0 the project's
    int tempoAge_ = 0;
    ClockMarks marks_;
    int64_t frames_ = 0;                           // samples rendered since the power-on
    struct Mark { uint8_t status, d1, d2; float at; };
    Mark marksBuf_[512];
    int numMarks_ = 0, firstLoose_ = 0;
    bool clockWasOut_ = false, clockRuns_ = false, quiet_ = false;
    int64_t lastOut_ = 0;                          // the latest time given to anything sent: nothing goes out before it
    EchoGuard echo_;

    tp::sky::Sky sky_;
    long long skyCarry_ = 0;
};

} // namespace tp::host
