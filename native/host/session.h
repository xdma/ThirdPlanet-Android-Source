// SPDX-License-Identifier: GPL-3.0-only
// A session: everything needed to come back to the instrument as it was left. The FM-1's own project (every piece with
// its patterns) and the values the FM-1 does not save (controls.h isSessionValue), as a file that is checked when read.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "controls.h"

namespace tp::host {

struct Session
{
    int projectLen = -1;                        // -1: none, the pieces start from their recipes
    uint8_t project[tp::app::kStoreMax] = {};
    bool has[kNumControls] = {};                // which session values are known
    int32_t value[kNumControls] = {};
};

// File format "TPA1": version, the values by their ids (so a later version may add or move controls), the project,
// CRC-32 of all of it. Little-endian.
std::vector<uint8_t> encodeSession(const Session& s);
// False: not a session, or damaged. `out` is then untouched.
bool decodeSession(const uint8_t* data, size_t size, Session& out);

// Written beside the file, synced, then renamed over it: after a crash or a power cut the file is the old one or the new
// one, whole. With keepBackup the file that was there becomes <path>.bak.
bool writeFileSafely(const std::string& path, const std::vector<uint8_t>& data, bool keepBackup);
bool readFile(const std::string& path, std::vector<uint8_t>& data, size_t limit);

uint32_t crc32(const uint8_t* p, size_t n, uint32_t seed = 0);

} // namespace tp::host
