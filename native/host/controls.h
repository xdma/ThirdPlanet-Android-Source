// SPDX-License-Identifier: GPL-3.0-only
// The controls (third-planet/src/params.h) as values: their ranges, defaults and texts. From the MPC port's
// ThirdPlanet.cpp (label, rangeLo, rangeHi, rangeDef), so a value reads the same here as on the MPC.
#pragma once
#include <cstddef>

#include "../third-planet/src/params.h"

namespace tp::host {

constexpr int kPadLeadN = 16, kPadFxN = tp::app::kNumFx, kPadMoveN = tp::app::kNumMoves;
constexpr int kPadSpan = kPadLeadN + kPadFxN + kPadMoveN;   // 40: the Lead's degrees, the effects, the moves

const char* controlName(const ParamDef& d);
void controlText(const ParamDef& d, int v, char* buf, size_t n);
int controlLo(const ParamDef& d);
int controlHi(const ParamDef& d);
int controlDef(const ParamDef& d);
int controlDefIn(const ParamDef& d, int piece);   // ... in this piece: its recipe's value
int leadNote(int pad, int root, int modeValue);   // semitones above the lowest C of the Lead's pad (0: the piece's root), as the scale has it
const char* padName(int k);                       // "Shimmer", "Rise"; "" for the Lead's
bool isSwitch(const ParamDef& d);           // two states, or a one-shot
bool isChoice(const ParamDef& d);           // a few named values: a list
// Not in the FM-1's own project, so the session file keeps it: the plugin's own settings, the switches, the three
// macros, the Pattern lane and the chord slot on show.
bool isSessionValue(const ParamDef& d);
bool isOwn(const ParamDef& d);              // Third Planet's own: never the FM-1 app's
int findControl(const char* id);            // -1: none

} // namespace tp::host
