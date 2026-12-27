// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
#include "usb_io.h"
#include <cerrno>
#include <poll.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

namespace tp::usb {

static int xioctl(int fd, unsigned long rq, void* arg) { int r; do r = ::ioctl(fd, rq, arg); while (r == -1 && errno == EINTR); return r < 0 ? -errno : r; }

int UsbFd::submit(usbdevfs_urb* u) { return xioctl(fd_, USBDEVFS_SUBMITURB, u); }
int UsbFd::reap(void** u) { return xioctl(fd_, USBDEVFS_REAPURBNDELAY, u); }
int UsbFd::discard(usbdevfs_urb* u) { return xioctl(fd_, USBDEVFS_DISCARDURB, u); }
int UsbFd::wait(int ms) {
  pollfd p{fd_, POLLOUT, 0}; int r = ::poll(&p, 1, ms);              // usbfs reports finished transfers as writable
  if (r < 0) return errno == EINTR ? 0 : -errno;
  if (p.revents & POLLNVAL) return -EBADF;
  if (p.revents & (POLLERR | POLLHUP)) return -ENODEV;
  return r > 0 ? 1 : 0;
}
int UsbFd::control(int type, int request, int value, int index, void* data, int len) {
  usbdevfs_ctrltransfer c{}; c.bRequestType = uint8_t(type); c.bRequest = uint8_t(request); c.wValue = uint16_t(value); c.wIndex = uint16_t(index); c.wLength = uint16_t(len); c.timeout = 1000; c.data = data;
  return xioctl(fd_, USBDEVFS_CONTROL, &c);
}
int UsbFd::setAlt(int iface, int alt) { usbdevfs_setinterface s{}; s.interface = unsigned(iface); s.altsetting = unsigned(alt); return xioctl(fd_, USBDEVFS_SETINTERFACE, &s); }
int64_t UsbFd::now() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return int64_t(t.tv_sec) * 1000000000LL + t.tv_nsec; }
int UsbFd::speed() { int r = xioctl(fd_, _IO('U', 31), nullptr); return r > 0 ? r : 0; }
int UsbFd::reset() { return xioctl(fd_, USBDEVFS_RESET, nullptr); }

int setupDevice(UsbIo& io, Plan& p) {
  auto adopt = [&](int hz) { if (hz >= 8000 && hz <= 384000) p.rate = hz; };
  if (p.uac == 2) {
    // The clock is changed while nothing streams: several devices refuse it otherwise.
    io.setAlt(p.out.iface, 0); if (p.in.on() && p.in.iface != p.out.iface) io.setAlt(p.in.iface, 0);
    if (p.clockSel && p.acIface >= 0) {                              // the clock that is chosen on the device, not the first of its list
      uint8_t pin = 0; int r = io.control(0xA1, 1, 0x0100, (p.clockSel & 255) << 8 | p.acIface, &pin, 1);
      if (r == 1 && pin >= 1 && pin <= 4 && (uint32_t(p.clockPins) >> (8 * (pin - 1)) & 255)) { p.clockId = int(uint32_t(p.clockPins) >> (8 * (pin - 1)) & 255); p.clockWritable = p.clockSel >> (7 + pin) & 1; }
    }
    if (p.clockId && p.acIface >= 0) {
      const int index = p.clockId << 8 | p.acIface;
      auto get = [&] { uint8_t b[4] = {0}; int r = io.control(0xA1, 1, 0x0100, index, b, 4); return r == 4 ? int(uint32_t(u16(b)) | uint32_t(u16(b + 2)) << 16) : 0; };
      int cur = get();
      if (p.clockWritable && cur != p.rate) { uint8_t b[4] = {uint8_t(p.rate), uint8_t(p.rate >> 8), uint8_t(p.rate >> 16), 0}; bool set = io.control(0x21, 1, 0x0100, index, b, 4) == 4; int r = get();
        for (int k = 0; set && k < 6 && r != p.rate; ++k) { usleep(10000); r = get(); }          // a clock may need a moment before it tells the new rate
        if (r) cur = r; }
      adopt(cur);                                                 // a device with a fixed clock (Elektron 48000, Akai 44100) tells its rate here
    }
  }
  int r = io.setAlt(p.out.iface, p.out.alt); if (r < 0) return r;
  if (p.in.on() && io.setAlt(p.in.iface, p.in.alt) < 0) p.in = Stream();
  if (p.uac == 1) {
    auto set = [&](int ep) {
      uint8_t b[3] = {uint8_t(p.rate), uint8_t(p.rate >> 8), uint8_t(p.rate >> 16)}; io.control(0x22, 1, 0x0100, ep, b, 3);
      uint8_t g[3] = {0, 0, 0}; if (ep == p.out.ep && io.control(0xA2, 0x81, 0x0100, ep, g, 3) == 3) adopt(u24(g));
    };
    if (p.rateCtl & 2) set(p.out.ep);
    if (p.in.on() && (p.rateCtl & 1)) set(p.in.ep);
  }
  if (p.in.on() && !Plan::fits(p.in, p.rate, p.high)) p.in = Stream();
  return Plan::fits(p.out, p.rate, p.high) ? 0 : -EINVAL;
}

}  // namespace tp::usb
