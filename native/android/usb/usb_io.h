// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
// The few usbfs calls the driver needs, behind an interface: the tests put a simulated device here. Errors are negative errno values.
#pragma once
#include <cstdint>
#include <linux/usbdevice_fs.h>
#include "usb_desc.h"
#include "usb_iso.h"

namespace tp::usb {

struct UsbIo {
  virtual ~UsbIo() = default;
  virtual int submit(usbdevfs_urb* u) = 0;
  virtual int reap(void** u) = 0;                                  // never blocks, -EAGAIN = nothing finished
  virtual int discard(usbdevfs_urb* u) = 0;
  virtual int wait(int ms) = 0;                                    // 1 something finished, 0 time is over
  virtual int control(int type, int request, int value, int index, void* data, int len) = 0;      // bytes moved
  virtual int setAlt(int iface, int alt) = 0;
  virtual int64_t now() = 0;                                       // CLOCK_MONOTONIC, ns
};

// A descriptor opened and claimed on the Kotlin side. It is never closed here.
class UsbFd final : public UsbIo {
  int fd_;
 public:
  explicit UsbFd(int fd) : fd_(fd) {}
  int submit(usbdevfs_urb* u) override;
  int reap(void** u) override;
  int discard(usbdevfs_urb* u) override;
  int wait(int ms) override;
  int control(int type, int request, int value, int index, void* data, int len) override;
  int setAlt(int iface, int alt) override;
  int64_t now() override;
  int speed();                                                     // 0 when the kernel cannot tell
  int reset();                                                     // the kernel re-reads the device and its own audio driver binds again
};

// Number of the configuration in use, 0 = the device does not say.
inline int activeConfig(UsbIo& io) { uint8_t c = 0; return io.control(0x80, 8, 0, 0, &c, 1) == 1 ? c : 0; }
// Selects the stream settings and the sample rate. The plan is changed to what the device really does. 0 or a negative errno.
int setupDevice(UsbIo& io, Plan& p);

}  // namespace tp::usb
