// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Stuk8 by Dima Shostak (docs/PROVENANCE.md).
// Streaming stereo resampler with an exact ratio (windowed sinc, one filter per phase). The engine always runs at 44.1 kHz,
// an interface may not: the device clock drives both sides, so the ratio never drifts.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace tp::usb {

class Resampler {
  std::vector<float> co_, h_; int taps_ = 0, ph_ = 0, at_ = 0, n_ = 0, cap_ = 0; int64_t L_ = 1, M_ = 1, num_ = 0;
  static double bessel(double x) { double s = 1, t = 1; for (int k = 1; k < 40; ++k) { t *= x / (2 * k) * (x / (2 * k)); s += t; if (t < 1e-14 * s) break; } return s; }

 public:
  bool active() const { return taps_ > 0; }
  void off() { taps_ = 0; }
  void init(int from, int to, int maxPush) {
    int64_t a = from, b = to; while (b) { int64_t t = a % b; a = b; b = t; } M_ = from / a; L_ = to / a;
    double r = std::max(1.0, double(from) / to); taps_ = std::min(384, int(std::ceil(64 * r / 4)) * 4); ph_ = int(std::min<int64_t>(L_, 1024));
    double fc = 0.4925 / r, beta = 9; co_.assign(size_t(ph_ + 1) * size_t(taps_), 0);
    for (int p = 0; p <= ph_; ++p) {
      double sum = 0, frac = double(p) / ph_, c = taps_ / 2 - 1 + frac; float* w = &co_[size_t(p) * size_t(taps_)];
      for (int i = 0; i < taps_; ++i) {
        double x = i - c, u = x / (taps_ / 2), v = u * u >= 1 ? 0 : bessel(beta * std::sqrt(1 - u * u)) / bessel(beta), s = std::fabs(x) < 1e-9 ? 2 * fc : std::sin(2 * M_PI * fc * x) / (M_PI * x);
        w[i] = float(s * v); sum += s * v;
      }
      for (int i = 0; i < taps_; ++i) w[i] = float(w[i] / sum);
    }
    cap_ = taps_ * 2 + maxPush * 2 + 64; h_.assign(size_t(cap_) * 2, 0); clear();
  }
  void clear() { std::fill(h_.begin(), h_.end(), 0.0f); at_ = 0; n_ = taps_ - 1; num_ = 0; }
  int delay() const { return taps_ / 2; }                          // in input frames
  int need(int out) const { if (out <= 0) return 0; int64_t last = at_ + (num_ + int64_t(out - 1) * M_) / L_ + taps_; return int(std::max<int64_t>(0, last - n_)); }
  void push(const float* in, int k) {
    if (n_ + k > cap_) { memmove(h_.data(), &h_[size_t(at_) * 2], size_t(n_ - at_) * 2 * sizeof(float)); n_ -= at_; at_ = 0; }
    if (n_ + k > cap_) k = cap_ - n_;
    if (in) memcpy(&h_[size_t(n_) * 2], in, size_t(k) * 2 * sizeof(float)); else memset(&h_[size_t(n_) * 2], 0, size_t(k) * 2 * sizeof(float));
    n_ += k;
  }
  int pull(float* out, int k) {
    int i = 0;
    for (; i < k && at_ + taps_ <= n_; ++i) {
      const float* x = &h_[size_t(at_) * 2]; float l = 0, r = 0;
      if (L_ <= 1024) { const float* w = &co_[size_t(num_) * size_t(taps_)]; for (int t = 0; t < taps_; ++t) { l += w[t] * x[2 * t]; r += w[t] * x[2 * t + 1]; } }
      else {
        double q = double(num_) / double(L_) * ph_; int p = int(q); float f = float(q - p); const float *w = &co_[size_t(p) * size_t(taps_)], *v = w + taps_;
        for (int t = 0; t < taps_; ++t) { float c = w[t] + f * (v[t] - w[t]); l += c * x[2 * t]; r += c * x[2 * t + 1]; }
      }
      out[2 * i] = l; out[2 * i + 1] = r; num_ += M_; at_ += int(num_ / L_); num_ %= L_;
    }
    return i;
  }
};

}  // namespace tp::usb
