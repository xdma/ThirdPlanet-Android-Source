// SPDX-License-Identifier: GPL-3.0-only
// What the engine sends as MIDI, called from inside en_render on the audio thread (engine_android.cpp -> host.cpp).
#pragma once
#include <cstdint>

namespace tp::host {
void engineMidi(uint32_t status, uint32_t d1, uint32_t d2);
}
