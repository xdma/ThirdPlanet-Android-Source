// SPDX-License-Identifier: GPL-3.0-only
// Third Planet for Android: NACHTFAHRT's engine (third-planet/src/nachtfahrt, by Cranky Man, GPL-3.0-only) as one
// translation unit, exactly as the MPC port's engine_unit.cpp builds it: C++17, no fused multiply-add, EN_HOST.
// The only difference is where the engine's MIDI goes. On the MPC the host is the clock, so the port drops clock and
// transport; here Third Planet may lead other instruments, as the FM-1 does, so everything goes to the host layer.
#define EN_HOST 1
#pragma clang fp contract(off)

#include "../third-planet/src/power.h"
#include "engine_midi.h"

extern "C" {
TP_SECTIONS_BEGIN   // every engine variable, for power_on() (power.h)
#include "../third-planet/src/nachtfahrt/dsp/amb.c"
TP_SECTIONS_END

void en_midi_out(uint32_t st, uint32_t d1, uint32_t d2) { tp::host::engineMidi(st, d1, d2); }
}
