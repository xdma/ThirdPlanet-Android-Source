// SPDX-License-Identifier: GPL-3.0-only
#include "session.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace tp::host {

uint32_t crc32(const uint8_t* p, size_t n, uint32_t seed)
{
    uint32_t c = ~seed;
    while (n--)
    {
        c ^= *p++;
        for (int k = 0; k < 8; ++k) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

namespace {

constexpr uint32_t kVersion = 1;

void put32(std::vector<uint8_t>& v, uint32_t x)
{
    for (int k = 0; k < 4; ++k) v.push_back((uint8_t)(x >> (8 * k)));
}

struct Reader
{
    const uint8_t* p;
    size_t n;
    bool ok = true;
    const uint8_t* take(size_t k)
    {
        if (!ok || k > n) { ok = false; return nullptr; }
        const uint8_t* r = p;
        p += k, n -= k;
        return r;
    }
    uint32_t u32()
    {
        const uint8_t* b = take(4);
        return b ? (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24 : 0u;
    }
};

bool syncDir(const std::string& path)
{
    const size_t slash = path.rfind('/');
    const int d = ::open(slash == std::string::npos ? "." : path.substr(0, slash + 1).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (d < 0) return false;
    const bool ok = ::fsync(d) == 0;
    ::close(d);
    return ok;
}

} // namespace

std::vector<uint8_t> encodeSession(const Session& s)
{
    std::vector<uint8_t> v = {'T', 'P', 'A', '1'};
    put32(v, kVersion);
    uint32_t count = 0;
    for (int i = 0; i < kNumControls; ++i) count += s.has[i] && isSessionValue(kParams[i]) ? 1u : 0u;
    put32(v, count);
    for (int i = 0; i < kNumControls; ++i)
    {
        if (!s.has[i] || !isSessionValue(kParams[i])) continue;
        const size_t len = std::strlen(kParams[i].id);
        v.push_back((uint8_t)len);
        v.insert(v.end(), kParams[i].id, kParams[i].id + len);
        put32(v, (uint32_t)s.value[i]);
    }
    const int len = s.projectLen > 0 && s.projectLen <= tp::app::kStoreMax ? s.projectLen : 0;
    put32(v, (uint32_t)len);
    v.insert(v.end(), s.project, s.project + len);
    put32(v, crc32(v.data(), v.size()));
    return v;
}

bool decodeSession(const uint8_t* data, size_t size, Session& out)
{
    if (!data || size < 20 || std::memcmp(data, "TPA1", 4) != 0) return false;
    Reader tail{data + size - 4, 4};
    if (tail.u32() != crc32(data, size - 4)) return false;
    Reader r{data + 4, size - 8};
    if (r.u32() != kVersion) return false;
    Session s;
    const uint32_t count = r.u32();
    if (count > 1024) return false;
    for (uint32_t k = 0; k < count; ++k)
    {
        const uint8_t* len = r.take(1);
        const uint8_t* id = len ? r.take(*len) : nullptr;
        const int32_t value = (int32_t)r.u32();
        if (!r.ok) return false;
        char name[256];
        std::memcpy(name, id, *len);
        name[*len] = 0;
        const int i = findControl(name);   // (an id this version does not know is passed over)
        if (i < 0 || !isSessionValue(kParams[i])) continue;
        const int lo = controlLo(kParams[i]), hi = controlHi(kParams[i]);
        s.has[i] = true;
        s.value[i] = value < lo ? lo : value > hi ? hi : value;
    }
    const uint32_t len = r.u32();
    const uint8_t* p = len <= (uint32_t)tp::app::kStoreMax ? r.take(len) : nullptr;
    if (!r.ok || !p || r.n != 0) return false;
    s.projectLen = len > 0 ? (int)len : -1;
    std::memcpy(s.project, p, len);
    out = s;
    return true;
}

bool writeFileSafely(const std::string& path, const std::vector<uint8_t>& data, bool keepBackup)
{
    const std::string tmp = path + ".tmp";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    size_t done = 0;
    bool ok = true;
    while (ok && done < data.size())
    {
        const ssize_t k = ::write(fd, data.data() + done, data.size() - done);
        if (k > 0) done += (size_t)k;
        else if (k < 0 && errno != EINTR) ok = false;
        else if (k == 0) ok = false;
    }
    ok = ::fsync(fd) == 0 && ok;
    ok = ::close(fd) == 0 && ok;
    if (!ok) { ::unlink(tmp.c_str()); return false; }
    if (keepBackup)
    {   // (a hard link where the file system allows one: there is never a moment without the file)
        const std::string bak = path + ".bak", next = path + ".bak.tmp";
        ::unlink(next.c_str());
        if (::link(path.c_str(), next.c_str()) == 0) { if (::rename(next.c_str(), bak.c_str()) != 0) ::unlink(next.c_str()); }
        else
        {
            std::vector<uint8_t> old;
            if (readFile(path, old, 1 << 20)) writeFileSafely(bak, old, false);
        }
    }
    if (::rename(tmp.c_str(), path.c_str()) != 0) { ::unlink(tmp.c_str()); return false; }
    syncDir(path);
    return true;
}

bool readFile(const std::string& path, std::vector<uint8_t>& data, size_t limit)
{
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    std::vector<uint8_t> v;
    uint8_t b[4096];
    bool ok = true;
    for (;;)
    {
        const ssize_t k = ::read(fd, b, sizeof b);
        if (k > 0)
        {
            if (v.size() + (size_t)k > limit) { ok = false; break; }
            v.insert(v.end(), b, b + k);
        }
        else if (k == 0) break;
        else if (errno != EINTR) { ok = false; break; }
    }
    ::close(fd);
    if (ok) data.swap(v);
    return ok;
}

} // namespace tp::host
