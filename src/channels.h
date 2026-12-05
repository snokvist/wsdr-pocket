// SPDX-License-Identifier: GPL-2.0-only
// Wi-Fi channels and the bands wifi-sdr tunes: 2.4 GHz ch 1-14 and 5 GHz ch 16-233 (5080-6165 MHz,
// Receiver::channel_for's 20 MHz range) on the 5 MHz synthesizer grid. The mapping is devourer's.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "ChannelFreq.h" // devourer::freq_to_chan / chan_to_freq

namespace pocket {

struct BandRange {
  const char *name;
  double lo, hi;           // tunable centres, Hz
  double view_lo, view_hi; // the band map's edges, Hz
  double home;             // where the B key lands
};
constexpr BandRange kBand24{"2.4 GHz", 2412e6, 2484e6, 2400e6, 2495e6, 2437e6};
constexpr BandRange kBand5{"5 GHz", 5080e6, 6165e6, 5070e6, 6175e6, 5180e6};

inline bool in_24(double f) { return f < 3e9; }
inline const BandRange &band_of(double f) { return in_24(f) ? kBand24 : kBand5; }

// Channel number at f, or 0 when f is not a channel centre in our bands.
inline int channel_at(double f) {
  const long mhz = std::lround(f / 1e6);
  if (mhz <= 0 || mhz > 6165)
    return 0;
  const int ch = devourer::freq_to_chan(static_cast<uint16_t>(mhz));
  return ch && devourer::chan_to_freq(ch) == mhz ? ch : 0;
}

// Step f by n steps of step_hz inside its band (2.4 GHz: ch 13 -> 14 is the 2484 MHz jump).
inline double step_freq(double f, int n, double step_hz) {
  const BandRange &b = band_of(f);
  if (in_24(f)) {
    f = f >= 2484e6 && n < 0 ? 2472e6 + step_hz * (n + 1) : f + step_hz * n;
    if (f > 2472e6 && f < 2484e6)
      f = n > 0 ? 2484e6 : 2472e6;
  } else {
    f += step_hz * n;
  }
  return std::clamp(f, b.lo, b.hi);
}

inline std::string mhz(double f, int decimals = 1) {
  char b[32];
  std::snprintf(b, sizeof b, "%.*f", decimals, f / 1e6);
  return b;
}

} // namespace pocket
