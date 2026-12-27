// SPDX-License-Identifier: GPL-3.0-only
// See controls.h. The texts and ranges are the MPC port's (third-planet/src/ThirdPlanet.cpp), by Shostak.
#include "controls.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tp::host {

namespace {
const char* const kKeyModes[] = {"Pads", "Lead"};
const char* const kLayerOuts[] = {"Sound", "MIDI", "Both"};
const char* const kNoteName[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
} // namespace

const char* controlName(const ParamDef& d) { return d.name ? d.name : en_param_info(d.code)->name; }

bool isSwitch(const ParamDef& d)
{
    return d.kind == Kind::Sync || d.kind == Kind::Link || d.kind == Kind::Switch || d.kind == Kind::Action ||
           d.kind == Kind::Step || d.kind == Kind::Accent;
}

bool isChoice(const ParamDef& d)
{
    return !isSwitch(d) && d.kind != Kind::PadBase && d.kind != Kind::Master && controlHi(d) - controlLo(d) < 25;
}

bool isOwn(const ParamDef& d)
{
    return d.kind == Kind::Master || d.kind == Kind::Sync || d.kind == Kind::Link || d.kind == Kind::KeyMode ||
           d.kind == Kind::PadBase || d.kind == Kind::LayerOut;
}

bool isSessionValue(const ParamDef& d)
{
    return isOwn(d) || d.kind == Kind::Switch ||
           (d.kind == Kind::Knob && (d.code == kKnobFilter || d.code == kKnobWet || d.code == kKnobEnergy ||
                                     d.code == kKnobLane || d.code == kKnobSlot));
}

int findControl(const char* id)
{
    for (int i = 0; i < kNumControls; ++i)
        if (!std::strcmp(kParams[i].id, id)) return i;
    return -1;
}

void controlText(const ParamDef& d, int v, char* buf, size_t n)
{
    switch (d.kind)
    {
        case Kind::Master: std::snprintf(buf, n, "%d%%", v); return;
        case Kind::Piece: std::snprintf(buf, n, "%s", en_piece_name(v)); return;
        case Kind::Walk: std::snprintf(buf, n, "%s", EN_WALK_NAME[(unsigned)v % EN_NWALK]); return;
        case Kind::KeyMode: std::snprintf(buf, n, "%s", kKeyModes[v ? 1 : 0]); return;
        case Kind::PadBase: std::snprintf(buf, n, "%d", v); return;
        case Kind::LayerOut: std::snprintf(buf, n, "%s", kLayerOuts[v == 1 || v == 2 ? v : 0]); return;
        case Kind::Sync:
        case Kind::Link:
        case Kind::Switch:
        case Kind::Action:
        case Kind::Step:
        case Kind::Accent: std::snprintf(buf, n, "%s", v ? "On" : "Off"); return;
        case Kind::ChordRoot: std::snprintf(buf, n, "%s", v >= 0 && v < 12 ? kNoteName[v] : "-"); return;
        case Kind::Voice:
        case Kind::Knob: break;
    }
    const int c = d.code;
    if (c < P_NPARAMS)
    {
        char t[16];
        en_param_text(c, v, t);
        std::snprintf(buf, n, "%s", t[0] == '+' ? t + 1 : t);   // (the FM-1 drops a leading '+')
        return;
    }
    switch (c)
    {
        case kKnobFilter:
            if (v == 0) std::snprintf(buf, n, "Off");
            else std::snprintf(buf, n, "%s %d", v < 0 ? "Shut" : "Open", std::abs(v) * 2);
            return;
        case kKnobWet: std::snprintf(buf, n, "%+d", v * 2); return;
        case kKnobEnergy: std::snprintf(buf, n, "%+d", v); return;
        case kKnobMode: std::snprintf(buf, n, "%s", EN_MODE_NAME[modeAt(v)]); return;
        case kKnobLoop: std::snprintf(buf, n, "%s", v ? "Loop" : "Endless"); return;
        case kKnobSlot: std::snprintf(buf, n, "%d", v + 1); return;
        case kKnobChord: std::snprintf(buf, n, "%s", EN_CQ_NAME[(unsigned)v % EN_NCQ]); return;
        case kKnobType: std::snprintf(buf, n, "%s", EN_CX_NAME[(unsigned)v % EN_NCX]); return;
        case kKnobLane: std::snprintf(buf, n, "%s", laneName(v)); return;
        default: std::snprintf(buf, n, "%d", v); return;
    }
}

int controlLo(const ParamDef& d)
{
    if (d.kind == Kind::ChordRoot) return -1;
    if (d.kind != Kind::Knob && d.kind != Kind::Voice) return 0;
    if (d.code < P_NPARAMS) return en_param_info(d.code)->lo;
    return d.code >= kKnobFilter && d.code <= kKnobSpace ? -50 : 0;
}

int controlHi(const ParamDef& d)
{
    switch (d.kind)
    {
        case Kind::Master: return 200;
        case Kind::Piece: return EN_NPIECES - 1;
        case Kind::Walk: return EN_NWALK - 1;
        case Kind::PadBase: return 128 - kPadSpan;
        case Kind::LayerOut: return 2;
        case Kind::ChordRoot: return 11;
        case Kind::Sync:
        case Kind::Link:
        case Kind::KeyMode:
        case Kind::Switch:
        case Kind::Action:
        case Kind::Step:
        case Kind::Accent: return 1;
        case Kind::Voice:
        case Kind::Knob: break;
    }
    if (d.code < P_NPARAMS) return en_param_info(d.code)->hi;
    switch (d.code)
    {
        case kKnobFilter: case kKnobWet: case kKnobEnergy: case kKnobSpace: return 50;
        case kKnobMode: return EN_NMODES - 1;
        case kKnobLoop: return 1;
        case kKnobSlot: return EN_NPROG - 1;
        case kKnobChord: return EN_NCQ - 1;
        case kKnobType: return EN_NCX - 1;
        case kKnobLane: return EN_NDRUM - 1;
        case kKnobLaneChance: return 100;
        default: return 0;
    }
}

int controlDef(const ParamDef& d)
{
    if (d.kind == Kind::Master) return 100;
    if (d.kind == Kind::PadBase) return 36;
    if (d.kind == Kind::Switch) return d.code == kSwPlay ? 1 : 0;
    if ((d.kind == Kind::Knob || d.kind == Kind::Voice) && d.code < P_NPARAMS) return en_param_info(d.code)->def;
    return 0;
}

int controlDefIn(const ParamDef& d, int piece)
{
    int16_t par[P_NPARAMS];
    uint16_t pool;
    en_piece(piece, par, &pool);
    if ((d.kind == Kind::Knob || d.kind == Kind::Voice) && d.code < P_NPARAMS)   // (Tune is the instrument's, not the piece's)
        return d.code == P_TUNE ? 0 : par[d.code];
    if (d.kind == Kind::Walk) return par[P_PMODE] & 3;
    if (d.kind == Kind::Knob && d.code == kKnobLoop) return par[P_PMODE] & EN_PLOOP ? 1 : 0;
    if (d.kind == Kind::Knob && d.code == kKnobMode)
        for (int v = 0; v < EN_NMODES; ++v)
            if (modeAt(v) == par[P_MODE]) return v;
    if (d.kind == Kind::Knob && d.code == kKnobLaneChance) return par[P_SCH0];
    return controlDef(d);
}

int leadNote(int pad, int root, int modeValue)
{
    const uint32_t pool = EN_MODE_POOL[modeAt(modeValue)];
    int steps[12], n = 0;
    for (int i = 0; i < 12; ++i)
        if (pool >> i & 1u) steps[n++] = i;
    return n ? root + 12 * (pad / n) + steps[pad % n] : root;
}

const char* padName(int k)
{
    return k < kPadLeadN ? "" : k < kPadLeadN + kPadFxN ? fxName(k - kPadLeadN) : moveName(k - kPadLeadN - kPadFxN);
}

} // namespace tp::host
