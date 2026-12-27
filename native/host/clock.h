// SPDX-License-Identifier: GPL-3.0-only
// MIDI clock, both ways.
//
// ClockFollower: another instrument leads. Its clocks come in with jitter and are heard here only after the output's
// latency, so they are not passed on as they come. The follower keeps an estimate of the leader's grid (a least
// squares line through the last clocks) and gives the engine each clock when its time is due at the *output*: a
// little before the leader sends it. What sounds is then in step with the leader instead of late by the latency.
//
// ClockMarks: Third Planet leads. The engine sends its clocks from inside a block of 256 samples without saying where
// in the block. The marks put them back on the grid of its tempo, so the port sends them evenly.
#pragma once
#include <cmath>
#include <cstdint>

namespace tp::host {

enum class ClockEvent : uint8_t { Tick, Start, Continue, Stop };

class ClockFollower
{
public:
    static constexpr int kSpan = 32;                      // clocks the line is drawn through (a beat and a third)
    static constexpr int64_t kLostNs = 400000000;         // no clock for this long: lost (the engine's own limit is 580 ms)
    static constexpr double kMinPeriod = 60e9 / 24 / 400, kMaxPeriod = 60e9 / 24 / 20;   // 400 .. 20 BPM

    void reset() { *this = ClockFollower(); }

    // ---- what comes in, at its time stamp ----
    void tick(int64_t ns)
    {
        if (got_ == 0 || ns - last_ > kLostNs || ns < last_ - kLostNs) relock(ns);
        else measure(ns);
        last_ = ns;
        ++got_;
        rephase_ = false;
    }
    void start() { begin(0, true); }
    void cont()
    {
        // A position was sent: the leader starts somewhere in its song. As with the MPC, the piece then starts from the
        // top on the leader's next bar line (4/4). Without one it goes on where it stopped.
        const int spp = spp_;
        spp_ = -1;
        if (spp < 0) { begin(0, false); return; }
        begin(((16 - spp % 16) % 16) * 6, true);
    }
    void stop()
    {
        if (running_)   // (clocks the engine is ahead of the leader: not played again on a continue)
        {
            ahead_ = played_ - (got_ - base_);
            if (ahead_ < 0 || ahead_ > kSpan) ahead_ = 0;
        }
        running_ = false, pending_ = false, fire_ = -1;
        stopPending_ = true;
    }
    void position(int sixteenths) { spp_ = sixteenths; }

    // ---- what goes to the engine ----
    // Every event due for a block whose first sample is heard at `ns`; `nowNs`: the time now. f(ClockEvent).
    template <class F>
    void advance(int64_t ns, int64_t nowNs, F&& f)
    {
        if (stopPending_) { stopPending_ = false; f(ClockEvent::Stop); }
        if (got_ == 0) return;
        if (nowNs - last_ > kLostNs) { lost_ = true; return; }
        lost_ = false;
        if (pending_ && dueAt(fire_, ns))
        {
            f(fromTop_ ? ClockEvent::Start : ClockEvent::Continue);
            pending_ = false, running_ = true;
            played_ = fromTop_ ? 0 : ahead_;
            base_ = fire_, sent_ = fire_ + played_;
            fire_ = -1;
        }
        if (sent_ < got_ - kSpan) sent_ = got_;   // (far behind, after a stall: no burst)
        for (int k = 0; k < 8 && dueAt(sent_, ns); ++k)
        {
            f(ClockEvent::Tick);
            ++sent_;
            if (running_) ++played_;
        }
    }

    bool locked() const { return got_ > 1 && !lost_; }
    bool lost() const { return lost_; }
    bool running() const { return running_; }
    bool waiting() const { return pending_; }
    double bpm() const { return got_ > 1 && period_ > 0 ? 60e9 / 24 / period_ : 0; }

private:
    void relock(int64_t ns)   // the first clock, or the first after a gap
    {
        grid_ = (double)ns, period_ = 0, n_ = 1, off_ = 0;
        // (the count goes on, so a piece that plays through a gap goes on from this clock)
        sent_ = got_;
        lost_ = false;
    }
    // grid_: where the line puts the last clock. Growing gains draw the least squares line through n_ clocks; from
    // kSpan on they stay, and the line follows slow changes.
    void measure(int64_t ns)
    {
        if (n_ == 1)
        {
            const double p = (double)(ns - last_);
            if (p < kMinPeriod * 0.5) return;   // (two in one packet: no period yet)
            period_ = p, grid_ = (double)ns, n_ = 2;
            return;
        }
        const double pred = grid_ + period_, err = (double)ns - pred;
        if (rephase_ && std::fabs(err) > period_ * 0.10)   // (some leaders start their clock afresh on a start)
        {
            grid_ = (double)ns, off_ = 0;
            if (n_ > kSpan / 2) n_ = kSpan / 2;
            return;
        }
        // Clocks that keep missing the line on one side: the tempo changed. The line is drawn anew from here.
        const bool far = std::fabs(err) > period_ * 0.30;
        off_ = far ? (err > 0 ? (off_ > 0 ? off_ + 1 : 1) : (off_ < 0 ? off_ - 1 : -1)) : 0;
        if (off_ >= 3 || off_ <= -3)
        {
            const double p = (double)(ns - last_);
            grid_ = (double)ns, n_ = 2, off_ = 0;
            period_ = p < kMinPeriod ? kMinPeriod : p > kMaxPeriod ? kMaxPeriod : p;
            return;
        }
        ++n_;
        const double n = n_ > kSpan ? kSpan : n_;
        const double a = 2.0 * (2.0 * n - 1.0) / (n * (n + 1.0)), b = 6.0 / (n * (n + 1.0));
        grid_ = pred + a * err;
        period_ += b * err;
        period_ = period_ < kMinPeriod ? kMinPeriod : period_ > kMaxPeriod ? kMaxPeriod : period_;
    }
    // Clock k (counted from 0; got_ - 1 is the last that came) belongs in a block heard at ns?
    bool dueAt(int64_t k, int64_t ns) const
    {
        const int64_t late = got_ - 1 - k;
        if (n_ < 4 || period_ <= 0) return late >= 0;       // no line yet: as they come
        const double at = grid_ - (double)late * period_;
        if (late < 0 && at > grid_ + kMaxAheadNs) return false;
        if (-late > (int64_t)(kMaxAheadNs / period_) + 1) return false;   // (a leader that fell silent is not run ahead of)
        return at <= (double)ns;
    }
    // The next clock is the leader's play position; `wait` clocks after it is where the piece starts.
    void begin(int wait, bool fromTop)
    {
        running_ = false, pending_ = true, rephase_ = true;
        fromTop_ = fromTop;
        fire_ = got_ + wait;
        spp_ = -1;
    }

    static constexpr double kMaxAheadNs = 150e6;
    int64_t got_ = 0, sent_ = 0, last_ = 0, base_ = 0, fire_ = -1, played_ = 0, ahead_ = 0;
    double grid_ = 0, period_ = 0;
    int n_ = 0, off_ = 0, spp_ = -1;
    bool pending_ = false, fromTop_ = true, running_ = false, stopPending_ = false, lost_ = false, rephase_ = false;
};

class ClockMarks
{
public:
    void reset() { known_ = false; }
    void start() { known_ = false; }   // (the engine's first clock after a start is the block's first sample)
    // A clock sent from the block that begins at absolute sample `block` (n samples long); step: samples a clock.
    // Returns its place in the block.
    double tick(int64_t block, int n, double step)
    {
        double at = known_ ? last_ + step - (double)block : 0.0;
        if (at < 0) at = 0;
        if (at > n - 1) at = n - 1;
        last_ = (double)block + at;
        known_ = true;
        return at;
    }

private:
    double last_ = 0;
    bool known_ = false;
};

} // namespace tp::host
