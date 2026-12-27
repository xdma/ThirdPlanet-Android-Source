// SPDX-License-Identifier: GPL-3.0-only
// The host layer without a phone: controls, pads, MIDI, clock both ways, the session file, blocks of any size.
//   host_tests WORKDIR [group ...]
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <atomic>
#include <new>
#include <thread>
#include <vector>

#include <unistd.h>

#include "../host/host.h"
#include "../third-planet/src/midi_out.h"
#include "../host/feeder.h"

using namespace tp::host;
using tp::kNumControls;

static int gPass = 0, gFail = 0;
#define CHECK(c, ...) do { if (c) ++gPass; else { ++gFail; std::printf("FAIL %s:%d  ", "host_tests.cpp", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static std::string gDir;

// Allocations are counted while render() runs: there must be none.
static thread_local bool tCount = false;
static std::atomic<int> gAllocs{0};
void* operator new(size_t n)
{
    if (tCount) ++gAllocs;
    if (void* p = std::malloc(n ? n : 1)) return p;
    std::abort();
}
void operator delete(void* p) noexcept { if (tCount && p) ++gAllocs; std::free(p); }
void operator delete(void* p, size_t) noexcept { operator delete(p); }

// A phone in slow motion: virtual time, blocks of a given size, an output that is heard `latency` later.
struct Rig
{
    std::unique_ptr<Host> h{new Host()};
    int64_t now = 1000000000, latency = 20000000;
    double carry = 0;
    int block = 192;
    std::vector<float> out;
    bool keep = false;
    double peak = 0;
    std::vector<MidiOut> midi;
    int bad = 0;

    void run(double seconds, int b = 0)
    {
        if (b) block = b;
        std::vector<float> buf((size_t)block * 2);
        for (long left = (long)(seconds * kRate); left > 0; left -= block)
        {
            tCount = true;
            h->render(buf.data(), block, now + latency, now);
            tCount = false;
            for (float x : buf) { if (!(x == x) || std::fabs(x) > 1.0f) ++bad; peak = std::max(peak, (double)std::fabs(x)); }
            if (keep) out.insert(out.end(), buf.begin(), buf.end());
            now += (int64_t)(block * 1e9 / kRate);
            MidiOut m;
            while (h->pollMidi(m)) midi.push_back(m);
        }
    }
    int at(int k) { return h->picture()[k]; }
    int value(const char* id) { return at(findControl(id)); }
    void set(const char* id, int v, double wait = 0.05)
    {
        const int i = findControl(id);
        CHECK(i >= 0, "no control %s", id);
        h->send(Command{Command::Control, (int16_t)i, (int16_t)v});
        run(wait);
    }
    void pad(int k, bool down) { h->send(Command{Command::Pad, (int16_t)k, (int16_t)(down ? 1 : 0)}); }
    void bytes(std::initializer_list<int> b, int64_t ns = 0, int src = 1)
    {
        std::vector<uint8_t> v;
        for (int x : b) v.push_back((uint8_t)x);
        h->midiBytes(v.data(), (int)v.size(), ns ? ns : now, src);
    }
    int count(int status, int d1 = -1)
    {
        int n = 0;
        for (auto& m : midi) n += m.status == status && (d1 < 0 || m.d1 == d1) ? 1 : 0;
        return n;
    }
};

// ---- the sound is the port's: with nothing touched the host gives what the FM-1's app gives, whatever the block size ----
static void blocks()
{
    std::vector<float> ref;
    static int32_t c[512];
    tp::app::boot();
    tp::app::setMaster(2048);
    for (int k = 0; k < 44100 * 20 / 256; ++k)
    {
        while (!tp::app::stepMs(c)) {}
        for (int32_t x : c) ref.push_back((float)x * tp::kOutScale);
    }
    for (int b : {1, 64, 96, 192, 240, 256, 441, 1024, 2048})
    {
        Rig r;
        r.keep = true;
        r.run(b == 1 ? 2 : 15, b);
        size_t n = std::min(ref.size(), r.out.size()), first = n;
        for (size_t i = 0; i < n; ++i) if (r.out[i] != ref[i]) { first = i; break; }
        CHECK(first == n, "block %d differs from the app at sample %zu of %zu", b, first / 2, n / 2);
    }
    Rig r;
    r.run(15);
    CHECK(r.peak > 0.02 && r.bad == 0, "sound: peak %.3f, %d bad samples", r.peak, r.bad);
    CHECK(r.at(kSnPlaying) == 1, "plays by itself");
}

// ---- every control takes every value it offers ----
static void controls()
{
    Rig r;
    r.run(0.2);
    for (int i = 0; i < kNumControls; ++i)
    {
        const auto& d = tp::kParams[i];
        if (d.kind == tp::Kind::Action || d.kind == tp::Kind::Sync) continue;
        const int lo = controlLo(d), hi = controlHi(d), step = std::max(1, (hi - lo) / 7), was = r.at(i);
        CHECK(lo < hi, "%s: range %d..%d", d.id, lo, hi);
        for (int v = lo; v <= hi; v = v == hi ? hi + 1 : std::min(hi, v + step))
        {
            r.h->send(Command{Command::Control, (int16_t)i, (int16_t)v});
            r.run(0.03);
            char t[32] = "";
            controlText(d, v, t, sizeof t);
            // (the macros drift by themselves with Motion; a gap has no type; the walk may turn a slot's kind)
            const int got = r.at(i), slack = d.kind == tp::Kind::Knob && d.code >= tp::app::kKnobFilter && d.code <= tp::app::kKnobEnergy ? 3 : 0;
            CHECK(std::abs(got - v) <= slack, "%s set to %d (%s) reads %d", d.id, v, t, got);
            CHECK(t[0] != 0, "%s has no text at %d", d.id, v);
        }
        r.h->send(Command{Command::Control, (int16_t)i, (int16_t)was});
        r.run(0.03);
    }
    // each piece starts where its recipe says (double tap goes back there)
    for (int p = 0; p < 10; ++p)
    {
        r.set("piece", p); r.set("reset_piece", 1); r.run(0.1);
        for (int i = 0; i < kNumControls; ++i)
        {
            const auto& d = tp::kParams[i];
            if (d.kind != tp::Kind::Voice && d.kind != tp::Kind::Walk && (d.kind != tp::Kind::Knob || d.code >= tp::app::kKnobSlot)) continue;
            if (d.kind == tp::Kind::Knob && d.code >= tp::app::kKnobFilter && d.code <= tp::app::kKnobEnergy) continue;   // (they drift)
            CHECK(r.at(i) == controlDefIn(d, p), "piece %d: %s is %d, the recipe says %d", p, d.id, r.at(i), controlDefIn(d, p));
        }
    }
    r.set("piece", 0);
    // out of range, unknown
    r.set("volume", 9999);
    CHECK(r.value("volume") == 200, "clamped to %d", r.value("volume"));
    r.h->send(Command{Command::Control, 9999, 1});
    r.h->send(Command{Command::Control, -4, 1});
    r.h->send(Command{Command::Pad, 99, 1});
    r.run(1);
    CHECK(r.bad == 0, "%d bad samples", r.bad);
    // the one-shots: each acts, none stays on
    for (int i = 0; i < kNumControls; ++i)
        if (tp::kParams[i].kind == tp::Kind::Action)
        {
            const int log = r.at(kSnLogSerial);
            r.h->send(Command{Command::Control, (int16_t)i, 1});
            r.run(0.1);
            CHECK(r.at(i) == 0, "%s went back to off", tp::kParams[i].id);
            if (tp::kParams[i].code != tp::kActExport) CHECK(r.at(kSnLogSerial) != log, "%s is in the log", tp::kParams[i].id);
        }
    tp::prog::Progression p;
    CHECK(r.h->takeExport(p) && p.numChords > 0 && !std::strncmp(p.name, "TP ", 3), "a progression to export");
    CHECK(!r.h->takeExport(p), "taken once");
    char json[tp::prog::kJsonMax];
    CHECK(tp::prog::toJson(p, json, sizeof json) > 100 && std::strstr(json, "\"chords\""), "as a file");
    // volume
    Rig a, b;
    a.set("volume", 0); a.run(0.5); a.peak = 0; a.run(3);
    CHECK(a.peak == 0, "volume 0 is silent: %.5f", a.peak);
}

static void pads()
{
    Rig r;
    r.run(0.5);
    // the effects and the moves: held, let go
    for (int k = 16; k < 40; ++k)
    {
        r.pad(k, true); r.run(0.05);
        CHECK(tp::app::effectsHeld() != 0 || tp::app::perfMoves() != 0, "pad %d acts", k);
        CHECK(r.at(kSnPad) == 200 + k, "pad %d is shown", k);
        r.pad(k, false); r.run(0.05);
        CHECK(tp::app::effectsHeld() == 0 && tp::app::perfMoves() == 0, "pad %d let go", k);
    }
    // two fingers and a MIDI note on one effect: it ends with the last of them
    r.pad(19, true); r.pad(19, true); r.bytes({0x90, 36 + 19, 100}); r.run(0.05);
    r.pad(19, false); r.bytes({0x80, 36 + 19, 0}); r.run(0.05);
    CHECK(tp::app::effectsHeld() != 0, "still held by one finger");
    r.pad(19, false); r.run(0.05);
    CHECK(tp::app::effectsHeld() == 0, "the last one lets go");
    r.pad(19, false); r.run(0.05);   // one too many
    CHECK(tp::app::effectsHeld() == 0, "a release too many does nothing");
    // the Lead
    for (int k : {0, 4, 7, 15})
    {
        r.pad(k, true); r.run(0.1);
        CHECK(tp::app::leadDegree() == k, "the Lead plays degree %d: %d", k, tp::app::leadDegree());
        r.pad(k, false); r.run(0.05);
    }
    // legato: the last pad held sounds, letting it go returns to the one before
    r.pad(2, true); r.run(0.05); r.pad(5, true); r.run(0.05);
    CHECK(tp::app::leadDegree() == 5, "legato up: %d", tp::app::leadDegree());
    r.pad(2, false); r.run(0.05);
    CHECK(tp::app::leadDegree() == 5, "the older one let go: %d", tp::app::leadDegree());
    r.h->send(Command{Command::ReleasePads, 0, 0}); r.run(0.05);
    // the note a pad says it plays is the note it sends, in every mode
    r.h->setMidiSinks(true); r.set("lead_out", 2); r.set("evolve", 0);
    for (int mode = 0; mode < 8; ++mode)
        for (int root : {0, 2, 11})
        {
            r.set("mode", mode); r.set("root", root); r.run(0.1);
            int base = 0;
            for (int k : {0, 1, 2, 5, 9, 15})
            {
                r.midi.clear(); r.pad(k, true); r.run(0.08); r.pad(k, false); r.run(0.04);
                int got = -1;
                for (auto& m : r.midi) if (m.status == 0x92) got = m.d1;
                const int want = leadNote(k, root, mode);
                if (k == 0) base = got - want;
                CHECK(got >= 0 && (got - want == base || got == 100) && base % 12 == 0,   // (the Lead ends at note 100)
                      "mode %d root %d pad %d: %d, said %d", mode, root, k, got, want);
            }
        }
    r.set("lead_out", 0);
    CHECK(!std::strcmp(padName(16), "Repeat") && !std::strcmp(padName(32), "Rise"), "pads are named: %s, %s", padName(16), padName(32));
    // everything held, then a session loaded: nothing stays held, late releases do nothing
    for (int k = 0; k < 40; ++k) r.pad(k, true);
    r.run(0.1);
    Session s; r.h->session(s);
    CHECK(r.h->load(s), "loads"); r.run(0.2);
    CHECK(tp::app::effectsHeld() == 0 && tp::app::perfMoves() == 0, "a load lets go");
    for (int k = 0; k < 40; ++k) r.pad(k, false);
    r.run(0.1);
    CHECK(tp::app::effectsHeld() == 0, "late releases");
}

static void midiin()
{
    Rig r;
    r.run(0.5);
    r.bytes({0x90, 36, 100}); r.run(0.05);
    CHECK(tp::app::leadDegree() == 0, "note 36 is the Lead's first degree");
    r.bytes({0x90, 36, 0}); r.run(0.05);
    // running status, a clock in the middle of a note, SysEx, two notes in one packet
    r.bytes({0x90, 38, 0xF8, 100}); r.run(0.05);
    CHECK(tp::app::leadDegree() == 2, "a clock inside a note: %d", tp::app::leadDegree());
    r.bytes({0xF0, 1, 2, 3, 0xF7, 0x80, 38, 0, 0x90, 40, 90, 41, 90}); r.run(0.05);
    CHECK(tp::app::leadDegree() == 5, "running status: %d", tp::app::leadDegree());
    r.bytes({0xB0, 123, 0}); r.run(0.05);
    r.bytes({0x90, 52 + 3, 100}); r.run(0.05);
    CHECK(tp::app::effectsHeld() == 1u << 3, "note 55 is Shimmer");
    r.h->midiSourceGone(); r.run(0.05);
    CHECK(tp::app::effectsHeld() == 0, "a cable pulled lets go");
    // the pad base moves the banks, and lets go of what is held
    r.bytes({0x90, 52, 100}); r.run(0.05);
    r.set("pad_base", 0); r.run(0.05);
    CHECK(tp::app::effectsHeld() == 0, "a new pad base lets go");
    r.bytes({0x90, 16, 100}); r.run(0.05);
    CHECK(tp::app::effectsHeld() == 1u, "note 16 is Repeat now");
    r.bytes({0x80, 16, 0}); r.run(0.05);
    // Keys: Lead
    r.set("keymode", 1); r.bytes({0x90, 62, 100}); r.run(0.05);
    CHECK(r.at(kSnPad) == 63, "note 62 plays the Lead: %d", r.at(kSnPad));
    r.bytes({0x80, 62, 0}); r.run(0.05);
    // clock with Sync off is not heard
    for (int i = 0; i < 48; ++i) { r.bytes({0xF8}); r.run(0.02); }
    CHECK(r.at(kSnExternal) == 0 && r.at(kSnClock) == 0, "Sync off: no clock is followed");
    r.bytes({0xFC}); r.run(0.1);
    CHECK(r.at(kSnPlaying) == 1, "nor a stop");
}

// ---- a leader with a clock of its own, jitter included ----
struct Leader
{
    Rig& r;
    std::mt19937 g{5};
    double next, period, jitter;
    std::vector<double> ticks;   // when each clock was meant
    Leader(Rig& rig, double bpm, double jitterMs) : r(rig), next((double)rig.now + 1e6), period(60e9 / 24 / bpm), jitter(jitterMs * 1e6) {}
    // Clocks for `seconds`; `events`: a status byte put before the clock of that number.
    void run(double seconds, std::vector<std::pair<int, std::vector<int>>> events = {}, bool send = true)
    {
        const int64_t end = r.now + (int64_t)(seconds * 1e9);
        int k = 0;
        std::normal_distribution<double> n(0, 1);
        while (r.now < end)
        {
            while (next <= (double)r.now)
            {
                const double late = std::fabs(n(g)) * jitter;
                for (auto& e : events) if (e.first == k) { std::vector<uint8_t> b(e.second.begin(), e.second.end()); r.h->midiBytes(b.data(), (int)b.size(), (int64_t)(next + late), 2); }
                if (send) { const uint8_t c = 0xF8; r.h->midiBytes(&c, 1, (int64_t)(next + late), 2); ticks.push_back(next); }
                next += period;
                ++k;
            }
            r.run(0.004);
        }
    }
};

// Follows the piece's sixteenths (en_bars counts them) as they are heard, and compares them with the leader's grid.
static void watchGrid(Rig& r, Leader& l, double seconds, double from, double& mean, double& worst, int& n)
{
    uint32_t was = en_bars;
    double sum = 0; worst = 0; n = 0;
    const int64_t end = r.now + (int64_t)(seconds * 1e9);
    while (r.now < end)
    {
        while (l.next <= (double)r.now) { const uint8_t c = 0xF8; std::normal_distribution<double> d(0, 1); r.h->midiBytes(&c, 1, (int64_t)(l.next + std::fabs(d(l.g)) * l.jitter), 2); l.next += l.period; }
        const int64_t heard = r.now + r.latency;
        r.run(256.0 / kRate, 256);
        if (en_bars != was)
        {
            const double six = l.period * 6, x = ((double)heard - from) / six, err = (x - std::round(x)) * six / 1e6;
            sum += err; worst = std::max(worst, std::fabs(err)); ++n;
            was = en_bars;
        }
    }
    mean = n ? sum / n : 0;
}

static void syncin()
{
    for (double bpm : {70.0, 120.0, 153.0})
        for (double jit : {0.0, 1.5})
        {
            Rig r;
            r.run(0.5);
            r.set("sync", 1); r.run(0.3);
            CHECK(r.at(kSnPlaying) == 0 && r.at(kSnClock) == 1, "Sync on rests and waits: playing %d, clock %d", r.at(kSnPlaying), r.at(kSnClock));
            Leader l(r, bpm, jit);
            l.run(2.0);
            CHECK(r.at(kSnPlaying) == 0 && r.at(kSnClock) == 2, "a clock alone does not start it: %d %d", r.at(kSnPlaying), r.at(kSnClock));
            CHECK(std::abs(r.at(kSnClockBpm) / 100.0 - bpm) < (jit > 0 ? 1.5 : 0.1), "tempo %.2f reads %.2f", bpm, r.at(kSnClockBpm) / 100.0);
            l.run(0.02); l.r.run(0.0);
            const double first = l.next;   // the clock after the start is the first beat
            { const uint8_t s = 0xFA; r.h->midiBytes(&s, 1, r.now, 2); }
            l.run(3.0);
            CHECK(r.at(kSnPlaying) == 1 && r.at(kSnClock) == 4 && r.at(kSnExternal) == 1, "Start plays: %d %d", r.at(kSnPlaying), r.at(kSnClock));
            double mean, worst; int n;
            watchGrid(r, l, 6, first, mean, worst, n);
            CHECK(n > 20 && std::fabs(mean) < 4.0 && worst < (jit > 0 ? 9.0 : 7.0), "%.0f BPM, jitter %.1f ms: %d sixteenths, mean %.2f ms, worst %.2f ms", bpm, jit, n, mean, worst);
            std::printf("  follow %.0f BPM, jitter %.1f ms: mean %+.2f ms, worst %.2f ms\n", bpm, jit, mean, worst);
            const long six = std::lround(((double)r.now + (double)r.latency - first) / (l.period * 6));
            CHECK(std::labs((long)en_bars - six) <= 1, "in step: %u sixteenths, the leader %ld", en_bars, six);
            // the echo follows the leader, the project does not
            CHECK(r.value("tempo") == 96, "the piece's own tempo stays: %d", r.value("tempo"));
            { const uint8_t s = 0xFC; r.h->midiBytes(&s, 1, r.now, 2); }
            l.run(0.5);
            CHECK(r.at(kSnPlaying) == 0, "Stop rests");
        }
    {   // stop and continue: it goes on where it was, still in step
        Rig r; r.run(0.2); r.set("sync", 1); Leader l(r, 124, 0.5); l.run(1);
        l.run(4, {{0, {0xFA}}}); const uint32_t a = en_bars;
        l.run(1, {{0, {0xFC}}}); const uint32_t b = en_bars;
        CHECK(b - a <= 1, "it stands still while stopped: %u %u", a, b);
        l.run(4, {{0, {0xFB}}});
        const double six = 4.0 / (l.period * 6e-9);
        CHECK(std::fabs((double)(en_bars - b) - six) < 2.5, "it goes on: %u more, %.1f expected", en_bars - b, six);
        // a tempo change on the way
        l.period = 60e9 / 24 / 90; l.run(3);
        CHECK(std::fabs(r.at(kSnClockBpm) / 100.0 - 90) < 1.0, "the new tempo: %.2f", r.at(kSnClockBpm) / 100.0);
        // position 0 and Continue is a start from the top; position 20 waits for the bar
        l.run(0.3, {{0, {0xFC}}}); l.run(1.0, {{0, {0xF2, 0, 0, 0xFB}}});
        CHECK(en_bars < 9, "position 0 + Continue starts from the top: %u", en_bars);
        l.run(0.3, {{0, {0xFC}}}); l.run(0.6, {{0, {0xF2, 20, 0, 0xFB}}});
        CHECK(r.at(kSnPlaying) == 0 && r.at(kSnClock) == 3, "mid-bar it waits: %d %d", r.at(kSnPlaying), r.at(kSnClock));
        l.run(2.5);
        CHECK(r.at(kSnPlaying) == 1 && en_bars < 16, "and starts on the bar: %u", en_bars);
        // the clock goes away: it plays on in the last tempo, and says so
        l.run(1.5, {}, false);
        CHECK(r.at(kSnClock) == 5 && r.at(kSnPlaying) == 1 && r.at(kSnExternal) == 0, "lost: %d %d %d", r.at(kSnClock), r.at(kSnPlaying), r.at(kSnExternal));
        l.run(1.0);
        CHECK(r.at(kSnClock) == 4 && r.at(kSnExternal) == 1, "back again: %d", r.at(kSnClock));
        r.set("sync", 0); r.run(0.3);
        CHECK(r.at(kSnClock) == 0 && r.at(kSnPlaying) == 1, "Sync off plays on by itself");
        const uint32_t c = en_bars; r.run(5);
        CHECK(std::fabs((double)(en_bars - c) - 5 * 96 / 15.0) < 2.1, "on its own tempo: %u in 5 s", en_bars - c);
        CHECK(r.bad == 0, "%d bad samples", r.bad);
    }
    {   // a leader that sends its clock only while it plays
        Rig r; r.run(0.2); r.set("sync", 1); Leader l(r, 110, 0);
        l.next = (double)r.now + 1e6;
        l.run(4, {{0, {0xFA}}});
        CHECK(r.at(kSnPlaying) == 1 && std::fabs((double)en_bars - 4 * 110 / 15.0) < 2.5, "clock from the start on: %u", en_bars);
    }
    {   // offset: 30 ms later
        Rig r; r.run(0.2); r.h->setClockOffsets(30, 0); r.set("sync", 1); Leader l(r, 120, 0); l.run(2);
        l.run(0.02); const double first = l.next; { const uint8_t s = 0xFA; r.h->midiBytes(&s, 1, r.now, 2); } l.run(2);
        double mean, worst; int n; watchGrid(r, l, 4, first, mean, worst, n);
        CHECK(std::fabs(mean - 30) < 5, "offset 30 ms: %.2f", mean);
    }
}

static void clockout()
{
    Rig r;
    r.h->setMidiSinks(true); r.h->setClockOut(true);
    r.run(0.2);
    CHECK(r.count(0xFA) == 1, "a Start as it begins to play: %d", r.count(0xFA));
    r.midi.clear(); r.run(20);
    std::vector<double> t;
    for (auto& m : r.midi) if (m.status == 0xF8) t.push_back((double)m.ns);
    const double want = 60e9 / 24 / 96;
    double worst = 0;
    for (size_t i = 1; i < t.size(); ++i) worst = std::max(worst, std::fabs(t[i] - t[i - 1] - want));
    CHECK(t.size() > 760 && t.size() < 780, "%zu clocks in 20 s", t.size());
    CHECK(worst < 0.1e6, "even clocks: worst %.3f ms off", worst / 1e6);
    CHECK(std::fabs((t.back() - t[0]) / (double)(t.size() - 1) / want - 1) < 2e-5, "at the piece's tempo");
    std::printf("  clock out: %zu clocks, worst interval error %.4f ms\n", t.size(), worst / 1e6);
    r.midi.clear(); r.set("play", 0); r.run(0.5);
    CHECK(r.count(0xFC) == 1 && r.count(0xFA) == 0, "Stop: %d", r.count(0xFC));
    r.midi.clear(); r.set("play", 1); r.run(0.5);
    CHECK(r.count(0xFA) == 1, "Start again");
    r.midi.clear(); r.h->suspend(r.now);
    MidiOut m; while (r.h->pollMidi(m)) r.midi.push_back(m);
    CHECK(r.count(0xFC) == 1, "the sound taken away stops the others");
    r.h->resume(); r.midi.clear(); r.run(0.5);
    CHECK(r.count(0xFB) == 1 && r.count(0xF8) > 10, "and Continue when it is back");
    r.midi.clear(); r.h->setClockOut(false); r.run(0.3);
    CHECK(r.count(0xFC) == 1, "clock out off: a Stop"); r.midi.clear(); r.run(1);
    CHECK(r.midi.empty(), "then nothing: %zu", r.midi.size());
    // following and leading at once is refused: a leader's clock is not sent back
    r.h->setClockOut(true); r.run(0.2); r.set("sync", 1); r.midi.clear(); Leader l(r, 120, 0); l.run(3, {{10, {0xFA}}});
    CHECK(r.count(0xF8) == 0 && r.count(0xFA) == 0, "no clock back to the leader: %d", r.count(0xF8));
}

static void layers()
{
    static const char* const kOut[] = {"drone_out", "seq_out", "lead_out", "seq2_out"};
    Rig r;
    r.h->setMidiSinks(true);
    r.run(3);
    CHECK(r.midi.empty(), "all on Sound: nothing goes out");
    for (const char* o : kOut) r.set(o, 2, 0.01);
    // (the Lead comes in late by itself, and the Drone's chord lasts: a hand on the Lead, and a minute)
    for (int i = 0; i < 30; ++i) { r.pad(i % 8, true); r.run(0.6); r.pad(i % 8, false); r.run(1.4); }
    for (int ch = 0; ch < 4; ++ch) CHECK(r.count(0x90 | ch) > 0, "channel %d sends notes: %d", ch + 1, r.count(0x90 | ch));
    CHECK(r.count(0xF8) == 0, "no clock without clock out");
    // times never run backwards by more than a block, and lie where the sound does
    int64_t last = 0; int back = 0;
    for (auto& m : r.midi) { if (m.ns < last - 6000000) ++back; last = std::max(last, m.ns); }
    CHECK(back == 0, "%d events out of order", back);
    r.midi.clear();
    for (const char* o : kOut) r.set(o, 0, 0.01);
    r.run(0.1);
    for (int ch = 0; ch < 4; ++ch) CHECK(r.count(0xB0 | ch, 123) >= 1, "channel %d: all notes off", ch + 1);
    r.midi.clear(); r.run(3);
    CHECK(r.midi.empty(), "Sound again: quiet");
    // on and off match for every note, over a stretch with a piece change, a stop and a suspend
    std::vector<int> on(16 * 128, 0); int hang = 0;
    for (const char* o : kOut) r.set(o, 1, 0.01);
    r.run(10); r.set("piece", 4); r.run(8); r.set("play", 0); r.run(1); r.set("play", 1); r.run(5); r.h->suspend(r.now);
    MidiOut m; while (r.h->pollMidi(m)) r.midi.push_back(m);
    for (auto& e : r.midi)
    {
        const int ch = e.status & 15, type = e.status & 0xF0;
        if (type == 0x90) on[(size_t)(ch * 128 + e.d1)] = 1;
        else if (type == 0x80) on[(size_t)(ch * 128 + e.d1)] = 0;
        else if (type == 0xB0 && e.d1 == 123) for (int n = 0; n < 128; ++n) on[(size_t)(ch * 128 + n)] = 0;
    }
    for (int x : on) hang += x;
    CHECK(hang == 0, "%d notes hang", hang);
    // idle blocks send nothing
    r.midi.clear(); for (int i = 0; i < 400; ++i) r.h->idle(r.now);
    while (r.h->pollMidi(m)) r.midi.push_back(m);
    CHECK(r.midi.empty(), "idle: %zu events", r.midi.size());
    // MIDI only: the layers are silent
    Rig q; for (const char* o : kOut) q.set(o, 1, 0.01);
    q.set("mute_atmos", 1); q.set("echo", 0); q.set("reverb", 0); q.run(25); q.peak = 0; q.run(5);
    CHECK(q.peak < 0.003, "MIDI only is silent: %.4f", q.peak);
    // its own notes come back through another device: not played
    Rig e; e.h->setMidiSinks(true); e.set("seq_out", 2); e.run(1); int came = 0;
    for (int i = 0; i < 6000 && came < 5; ++i) { e.midi.clear(); e.run(0.004); for (auto& x : e.midi) if ((x.status & 0xF0) == 0x90) { const int pad = e.at(kSnPad); e.bytes({x.status, x.d1, x.d2}, 0, 3); e.run(0.01); CHECK(e.at(kSnPad) == pad, "an echo was played"); ++came; } }
    CHECK(came > 0, "there were echoes to test: %d", came);
}

static void session()
{
    Rig r;
    r.run(0.3);
    r.set("piece", 2); r.set("tempo", 133); r.set("density", 20); r.set("volume", 150); r.set("lane", 1); r.set("chord_slot", 3);
    r.set("mute_lead", 1); r.set("solo_seq", 1); r.set("lock", 1); r.set("hold", 1); r.set("filter", -20); r.set("keymode", 1); r.set("pad_base", 48); r.set("seq2_out", 2);
    // (written by hand, the pattern is the project's; left alone, it is a new one after a power-on, as on the FM-1)
    r.set("step3", !r.value("step3")); r.set("step4", !r.value("step4")); r.set("chord_kind", 2); r.set("chord_root", 5);
    r.set("piece", 6); r.set("arc", 77); r.set("piece", 2);
    r.set("mute_lead", 1); r.run(0.3);
    Session s; CHECK(r.h->session(s), "the state is there");
    const auto file = encodeSession(s);
    CHECK(s.projectLen > 1000, "a project of %d bytes", s.projectLen);
    std::vector<int> before; for (int i = 0; i < kNumControls; ++i) before.push_back(r.at(i));
    const std::string path = gDir + "/session.tpa";
    CHECK(writeFileSafely(path, file, true), "written");
    std::vector<uint8_t> back; Session t;
    CHECK(readFile(path, back, 65536) && decodeSession(back.data(), back.size(), t), "read again");
    {   // a new process
        Rig q; CHECK(q.h->load(t), "load"); q.run(0.4);
        for (int i = 0; i < kNumControls; ++i)
        {
            const auto& d = tp::kParams[i]; if (d.kind == tp::Kind::Action) continue;
            if (d.kind == tp::Kind::Knob && (d.code == tp::app::kKnobEnergy || d.code == tp::app::kKnobWet)) continue;
            CHECK(q.at(i) == before[(size_t)i], "%s came back as %d, was %d", d.id, q.at(i), before[(size_t)i]);
        }
        q.set("piece", 6); CHECK(q.value("arc") == 77, "the other piece as it was left: %d", q.value("arc"));
    }
    {   // left resting, it comes back resting
        Rig q; q.run(0.2); q.set("play", 0); q.run(0.2); Session u; CHECK(q.h->session(u), "the state is there"); Rig w; w.h->load(u); w.run(1);
        CHECK(w.at(kSnPlaying) == 0 && w.value("play") == 0, "rests after a restart"); w.set("play", 1); w.run(0.5); CHECK(w.at(kSnPlaying) == 1, "and plays when asked");
    }
    // damage: every byte, every length
    int taken = 0; Session u;
    for (size_t i = 0; i < back.size(); i += 7) { auto x = back; x[i] ^= 0x10; taken += decodeSession(x.data(), x.size(), u) ? 1 : 0; }
    for (size_t n = 0; n < back.size(); n += 13) taken += decodeSession(back.data(), n, u) ? 1 : 0;
    CHECK(taken == 0, "%d damaged files were taken", taken);
    CHECK(!decodeSession(nullptr, 0, u), "nothing is no session");
    // a project from another version of the engine: the recipes, not a crash
    Session odd = t; odd.project[4] ^= 0xFF; Rig q; q.h->load(odd); q.run(0.5);
    CHECK(q.value("piece") == 0 && q.at(kSnPlaying) == 1, "a foreign project gives the recipes");
    // the copy before stays
    s.value[0] = 33; CHECK(writeFileSafely(path, encodeSession(s), true), "written again");
    std::vector<uint8_t> bak; CHECK(readFile(path + ".bak", bak, 65536) && bak == back, "the one before is kept");
    CHECK(!writeFileSafely(gDir + "/no/such/dir/x", back, true), "a write that cannot be is reported");
    CHECK(access((path + ".tmp").c_str(), F_OK) != 0, "nothing left behind");
}

// ---- what a review found: each of these went wrong once ----
static int hanging(std::vector<MidiOut> e)
{
    std::stable_sort(e.begin(), e.end(), [](const MidiOut& a, const MidiOut& b) { return a.ns < b.ns; });   // (as Android delivers them)
    std::vector<int> on(16 * 128, 0);
    for (auto& x : e)
    {
        const int ch = x.status & 15, type = x.status & 0xF0;
        if (type == 0x90) on[(size_t)(ch * 128 + x.d1)] = 1;
        else if (type == 0x80) on[(size_t)(ch * 128 + x.d1)] = 0;
        else if (type == 0xB0 && x.d1 == 123) for (int n = 0; n < 128; ++n) on[(size_t)(ch * 128 + n)] = 0;
    }
    int k = 0;
    for (int x : on) k += x;
    return k;
}
static void review()
{
    {   // the state is the state from the first block on, or there is none: never one without the pieces
        Rig a; a.run(0.3); a.set("volume", 50); a.set("arc", 77); a.set("piece", 3); a.set("arc", 12); a.run(0.3);
        Session s, t; CHECK(a.h->session(s) && s.projectLen > 1000, "a state to load");
        Rig q; CHECK(!q.h->session(t), "nothing has run: no state");
        CHECK(q.h->load(s) && !q.h->session(t), "a load waits: no state");
        q.run(0.0001, 64);
        CHECK(q.h->session(t) && t.projectLen == s.projectLen, "after one block all of it: %d bytes of %d", t.projectLen, s.projectLen);
        CHECK(t.value[0] == 50 && std::memcmp(t.project, s.project, 64) == 0, "volume %d, and the project", t.value[0]);
        Rig w; w.h->load(t); w.run(0.3); CHECK(w.value("arc") == 12, "arc %d", w.value("arc")); w.set("piece", 0); CHECK(w.value("arc") == 77, "the first piece's arc %d", w.value("arc"));
        // while it runs and another one is loaded: never the one's settings with the other's pieces
        Session other; Rig o; o.run(0.3); o.set("volume", 120); o.set("piece", 5); o.set("arc", 3); o.run(0.3); o.h->session(other); const auto like = [](const Session& x, const Session& y) { int n = 0; for (int i = 0; i < x.projectLen; ++i) n += x.project[i] == y.project[i]; return n; }; int mixed = 0, none = 0;
        for (int i = 0; i < 60; ++i)
        {
            const bool first = i & 1; w.h->load(first ? s : other);
            for (int k = 0; k < 12; ++k)
            {
                if (!w.h->session(t)) ++none; else { const Session &x = first ? s : other, &y = first ? other : s; if (t.value[0] != x.value[0] || like(t, x) <= like(t, y)) ++mixed; }
                w.run(0.0001, 128);
            }
        }
        CHECK(mixed == 0 && none > 0, "%d mixed states, %d times none", mixed, none);
    }
    {   // the sound stops while notes wait to be heard: their note-offs come after them
        Rig r; r.latency = 180000000; r.h->setMidiSinks(true); r.h->setClockOut(true); for (const char* o : {"drone_out", "seq_out", "lead_out", "seq2_out"}) r.set(o, 2, 0.01);
        int hang = 0, sent = 0, late = 0;
        for (int i = 0; i < 60; ++i)
        {
            r.midi.clear(); r.run(0.21 + 0.013 * i); r.h->suspend(r.now); MidiOut m; while (r.h->pollMidi(m)) r.midi.push_back(m);
            hang += hanging(r.midi); sent += r.count(0x91); int64_t end = 0, top = 0; for (auto& x : r.midi) { top = std::max(top, x.ns); if (x.status == 0xFC) end = x.ns; }
            late += end < top; r.h->resume();
        }
        CHECK(hang == 0 && sent > 20 && late == 0, "%d of %d notes hang, Stop overtaken %d times", hang, sent, late);
    }
    {   // MIDI that came in while nobody listened is not played back later
        Rig r; r.run(0.3); r.set("keymode", 0); r.set("pad_base", 36); r.run(0.1); const int pad = r.at(kSnPad);
        for (int i = 0; i < 2500; ++i) r.bytes({i & 1 ? 0x80 : 0x90, 36 + 16 + i / 2 % 16, 100});
        r.bytes({0x90, 60, 100}); r.h->drain(); r.run(0.2); CHECK(r.at(kSnPad) == pad && tp::app::effectsHeld() == 0, "played afterwards: pad %d, %u effects", r.at(kSnPad), tp::app::effectsHeld());
        // more at once than the queue holds, and the note-offs are what is lost
        for (int i = 0; i < 1100; ++i) r.bytes({0xB0, 1, i & 127});
        for (int i = 0; i < 8; ++i) r.bytes({0x90, 36 + 16 + i, 100});
        r.run(0.1); for (int i = 0; i < 8; ++i) r.bytes({0x90, 36 + 16 + i, 100}); for (int i = 0; i < 1100; ++i) r.bytes({0xB0, 1, i & 127}); for (int i = 0; i < 8; ++i) r.bytes({0x80, 36 + 16 + i, 0});
        r.run(0.2); CHECK(tp::app::effectsHeld() == 0, "note-offs lost: %u effects held", tp::app::effectsHeld());
    }
    {   // several wishes in one block: the last one counts
        const auto wish = [](Rig& r, std::initializer_list<std::pair<const char*, int>> w) { for (auto& x : w) r.h->send(Command{Command::Control, (int16_t)findControl(x.first), (int16_t)x.second}); r.run(1); return r.at(kSnPlaying); };
        Rig r; r.run(0.3); r.set("sync", 1); r.run(0.3); CHECK(r.at(kSnPlaying) == 0, "Sync on: rests");
        CHECK(wish(r, {{"play", 0}, {"sync", 0}, {"play", 0}}) == 0, "Sync off and Stop: rests");
        CHECK(wish(r, {{"play", 1}, {"play", 0}}) == 0, "on, off: rests"); CHECK(wish(r, {{"play", 1}}) == 1, "on: plays"); CHECK(wish(r, {{"play", 0}, {"play", 1}}) == 1, "off, on: plays"); CHECK(wish(r, {{"play", 0}}) == 0, "off: rests");
        wish(r, {{"sync", 1}}); CHECK(wish(r, {{"sync", 0}}) == 1, "Sync off alone: plays, as on the MPC");
        Rig q; Session none; q.h->load(none); CHECK(wish(q, {{"play", 0}}) == 0, "Stop with the very first block: rests");
    }
    for (int64_t latency : {20000000LL, 180000000LL})   // echoes, whatever the output's latency; a player's note is no echo
    {
        Rig e; e.latency = latency; e.h->setMidiSinks(true); e.set("seq_out", 2); e.run(1); std::vector<MidiOut> way; int came = 0, played = 0; int pad = e.at(kSnPad);
        for (int i = 0; i < 1500; ++i)
        {
            e.midi.clear(); e.run(0.005); way.insert(way.end(), e.midi.begin(), e.midi.end());
            for (auto it = way.begin(); it != way.end();) if (it->ns + 8000000 <= e.now) { e.bytes({it->status, it->d1, it->d2}, e.now, 3); if ((it->status & 0xF0) == 0x90) ++came; it = way.erase(it); } else ++it;
            if (e.at(kSnPad) != pad) ++played, pad = e.at(kSnPad);
        }
        CHECK(came > 10 && played == 0, "latency %lld ms: %d of %d echoes were played", (long long)latency / 1000000, played, came);
        e.bytes({0x95, 61, 77}, 0, 2); e.run(0.05); CHECK(e.at(kSnPad) != pad, "a player's note is heard"); e.bytes({0x85, 61, 0}, 0, 2); e.run(0.05);
    }
    for (int how = 0; how < 3; ++how)   // an echo's note-on dropped, its note-off never seen: the next note-off on that key is a player's and counts
    {
        Rig e; e.h->setMidiSinks(true); e.set("seq_out", 2); e.midi.clear(); MidiOut x{}; for (int i = 0; i < 4000 && !x.status; ++i) { e.run(0.004); for (auto& m : e.midi) if ((m.status & 0xF0) == 0x90 && m.d1 >= 36) x = m; }
        CHECK(x.status != 0, "a note to echo"); const int pad = e.at(kSnPad); e.bytes({x.status, x.d1, x.d2}, 0, 3); e.run(0.01); CHECK(e.at(kSnPad) == pad, "the echo is dropped");
        if (how == 0) e.h->drain(); else if (how == 1) { e.h->suspend(e.now); e.h->resume(); }
        e.set("seq_out", 0); e.run(1); e.set("keymode", 0); e.set("pad_base", x.d1 - 20); e.bytes({x.status, x.d1, 3}, 0, 2); e.run(0.1); CHECK(tp::app::effectsHeld() != 0, "the player's key holds an effect");
        e.bytes({0x80 | (x.status & 15), x.d1, 0}, 0, 2); e.run(0.1); CHECK(tp::app::effectsHeld() == 0, "and lets go (%d)", how);
    }
    {   // nothing sounds: the piece stands still, a hand's change still shows
        Rig r; r.run(3); Session a, b; CHECK(r.h->session(a), "a"); for (int i = 0; i < 2000; ++i) r.h->idle(r.now); const int ring = r.at(kSnRing), step = r.at(kSnStep0);
        for (int i = 0; i < 2000; ++i) r.h->idle(r.now);
        CHECK(r.at(kSnRing) == ring && r.at(kSnStep0) == step, "it stands still"); r.h->send(Command{Command::Control, (int16_t)findControl("arc"), 31}); for (int i = 0; i < 10; ++i) r.h->idle(r.now);
        CHECK(r.value("arc") == 31, "arc %d", r.value("arc")); CHECK(r.h->session(b), "b");
        std::vector<Session> kept(8); for (int k = 0; k < 8; ++k) { r.run(0.0001, 256); r.h->send(Command{Command::Control, (int16_t)findControl("arc"), (int16_t)(40 + k)}); for (int i = 0; i < 10; ++i) r.h->idle(r.now); CHECK(r.h->session(kept[(size_t)k]), "a state"); }
        Rig w; for (int k = 0; k < 8; ++k) { w.h->load(kept[(size_t)k]); w.run(0.1); CHECK(w.value("arc") == 40 + k, "changed in silence, saved, loaded: arc %d, not %d", w.value("arc"), 40 + k); }
    }
}

// ---- nonsense from every side, for a while ----
static void fuzz()
{
    std::mt19937 g(1234);
    Rig r; r.h->setMidiSinks(true); r.h->setClockOut(true);
    const auto rnd = [&](int n) { return (int)(g() % (unsigned)n); };
    for (int k = 0; k < 9000; ++k)
    {
        for (int j = rnd(4); j > 0; --j)
        {
            const int i = rnd(kNumControls); const auto& d = tp::kParams[i];
            const int lo = controlLo(d), hi = controlHi(d);
            if (rnd(3)) r.h->send(Command{Command::Control, (int16_t)i, (int16_t)(lo + rnd(hi - lo + 1))});
            else r.pad(rnd(40), rnd(2) != 0);
        }
        uint8_t b[16]; const int n = rnd(12); for (int j = 0; j < n; ++j) b[j] = (uint8_t)(rnd(4) ? rnd(128) : 128 + rnd(128));
        r.h->midiBytes(b, n, r.now - rnd(30000000), rnd(3));
        if (!rnd(400)) { Session s; if (r.h->session(s)) r.h->load(s); }
        if (!rnd(500)) { r.h->suspend(r.now); r.h->idle(r.now); r.h->resume(); }
        r.run(0.002, 32 + rnd(500));
        if (r.midi.size() > 100000) r.midi.clear();
    }
    CHECK(r.bad == 0, "%d bad samples", r.bad);
    r.h->send(Command{Command::ReleasePads, 0, 0}); r.h->midiSourceGone(); r.run(0.1);
    CHECK(tp::app::effectsHeld() == 0, "everything lets go in the end: %x", tp::app::effectsHeld());
}

// ---- to a device of another rate ----
static void feeder()
{
    for (int rate : {48000, 96000, 44100, 192000, 16000})
        for (int block : {96, 240, 960, 4096})
        {
            Feeder f;
            f.init(kRate, rate);
            // a sine that knows its own time: what comes out must be the sine at the time it is said to be heard
            std::vector<float> out((size_t)block * 2);
            const double hz = 997, amp = 0.5;
            double worst = 0, level = 0;
            int64_t ns = 0;
            long frames = 0, asked = 0, jumps = 0;
            int64_t expect = -1;
            while (frames < rate * 2)
            {
                f.feed(out.data(), block, ns, [&](float* o, int n, int64_t when) {
                    if (expect >= 0 && std::llabs(when - expect) > 2000000000LL / std::min(kRate, rate)) ++jumps;
                    const double t0 = (double)asked / kRate;
                    for (int i = 0; i < n; ++i) o[2 * i] = o[2 * i + 1] = (float)(amp * std::sin(2 * M_PI * hz * (t0 + (double)i / kRate)));
                    asked += n;
                    expect = when + (int64_t)(n * 1e9 / kRate);
                });
                for (int i = 0; i < block; ++i)
                {
                    const double t = (double)(frames + i) / rate - f.delayMs() / 1000;
                    if (t < 0.05) continue;
                    // (the first input sample lies half a filter before the first output one, less the samples it began with)
                    level = std::max(level, (double)std::fabs(out[(size_t)(2 * i)]));
                }
                if (frames > rate / 10)
                    for (int i = 2; i < block; ++i)   // a sine obeys x[n] = 2 cos(w) x[n-1] - x[n-2]: any gap or repeat breaks it
                        worst = std::max(worst, std::fabs((double)out[(size_t)(2 * i)] - 2 * std::cos(2 * M_PI * hz / rate) * out[(size_t)(2 * i - 2)] + out[(size_t)(2 * i - 4)]));
                frames += block;
                ns = (int64_t)((double)frames * 1e9 / rate);
            }
            CHECK(worst < 2e-4 && std::fabs(level - amp) < 0.002, "%d Hz, blocks of %d: off a pure tone by %.6f, level %.4f", rate, block, worst, level);
            CHECK(jumps == 0, "%d Hz, blocks of %d: %ld jumps in the times", rate, block, jumps);
            CHECK(std::labs(asked - (long)((double)frames * kRate / rate)) < 200, "%d Hz: %ld frames asked for %ld", rate, asked, frames);
        }
}

// ---- everybody at once, as in the app: sound, touches, MIDI from two sides, the screen, saving, loading ----
static void threads()
{
    Host h;
    h.setMidiSinks(true);
    h.setClockOut(true);
    std::atomic<bool> stop{false};
    std::atomic<int> loads{0}, bad{0}, sent{0};
    std::vector<std::thread> t;
    t.emplace_back([&] {
        std::vector<float> b(2 * 240);
        int64_t now = 1000000000;
        while (!stop) { tCount = true; h.render(b.data(), 240, now + 20000000, now); tCount = false; now += 5442176; for (float x : b) if (!(std::fabs(x) <= 1.0f)) ++bad; }
    });
    t.emplace_back([&] { std::mt19937 g(1); while (!stop) { h.send(Command{Command::Control, (int16_t)(g() % kNumControls), (int16_t)((int)(g() % 200) - 50)}); h.send(Command{Command::Pad, (int16_t)(g() % 40), (int16_t)(g() & 1)}); usleep(150); } });
    for (int s = 1; s < 3; ++s) t.emplace_back([&, s] { std::mt19937 g((unsigned)s); while (!stop) { uint8_t b[3] = {(uint8_t)(g() % 3 ? 0x90 : 0xF8), (uint8_t)(g() % 128), (uint8_t)(g() % 128)}; h.midiBytes(b, 3, 1000000000 + (int64_t)(g() % 1000000), s); if (g() % 500 == 0) h.midiSourceGone(); usleep(120); } });
    t.emplace_back([&] { MidiOut m; while (!stop) { while (h.pollMidi(m)) ++sent; usleep(500); } });
    t.emplace_back([&] { while (!stop) { usleep(3000); Session s; if (!h.session(s)) continue; const int32_t* p = h.picture(); if (p[kSnPlaying] < 0 || p[kSnPlaying] > 1) ++bad; const auto f = encodeSession(s); Session u; if (s.projectLen <= 0 || !decodeSession(f.data(), f.size(), u)) ++bad; if (h.load(s)) ++loads; } });
    sleep(6);
    stop = true;
    for (auto& x : t) x.join();
    CHECK(bad == 0 && loads > 100 && sent > 100, "%d wrong, %d loads, %d MIDI events sent", bad.load(), loads.load(), sent.load());
}

static void perf()
{
    Rig r; r.set("piece", 2); r.run(2);
    timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a); r.run(30); clock_gettime(CLOCK_MONOTONIC, &b);
    const double s = (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) * 1e-9;
    std::printf("  30 s of sound in %.2f s: %.1f%% of real time\n", s, s / 0.3);
    CHECK(s < 15, "fast enough");
}

int main(int argc, char** argv)
{
    gDir = argc > 1 ? argv[1] : ".";
    struct { const char* name; void (*f)(); } all[] = {{"blocks", blocks}, {"controls", controls}, {"pads", pads}, {"midiin", midiin}, {"sync", syncin},
        {"clockout", clockout}, {"layers", layers}, {"session", session}, {"review", review}, {"fuzz", fuzz}, {"feeder", feeder}, {"threads", threads}, {"perf", perf}};
    for (auto& t : all)
    {
        bool want = argc < 3;
        for (int i = 2; i < argc; ++i) want = want || !std::strcmp(argv[i], t.name);
        if (!want) continue;
        const int f = gFail, p = gPass;
        t.f();
        std::printf("%s %s: %d checks, %d failed\n", gFail == f ? "PASS" : "FAIL", t.name, gPass + gFail - p - f, gFail - f);
        std::fflush(stdout);
    }
    CHECK(gAllocs == 0, "%d allocations in the audio thread", gAllocs.load());
    return gFail ? 1 : 0;
}
