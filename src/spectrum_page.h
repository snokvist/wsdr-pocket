// SPDX-License-Identifier: GPL-2.0-only
// The spectrum + waterfall page: tune by Wi-Fi channel, pick a span, set the gain, watch.
//
//   y 0-15    header: frequency (big), channel, span, gain, stream state
//   y 17-76   spectrum (average; optional max hold), auto-scaled to the noise floor
//   y 77-88   channel axis
//   y 89-169  waterfall, newest row on top
//
// What the adapter itself sees stays visible: the 8822C/E centre notch in the gapped spans and the
// 8812BU's centre dip on 2.4 GHz at 10 MS/s and up are shaded and labelled, never hidden.
#pragma once

#include <vector>

#include "plot.h"

namespace pocket {

class SpectrumPage : public Page {
public:
  // max_cont_msps: the fastest continuous rate offered (the Cardputer Zero's launcher passes 2.5:
  // see README). Gapped spans are offered too, but only run when picked.
  SpectrumPage(Radio &radio, const wsdr::RxSettings &initial, double max_cont_msps);
  void enter() override;
  bool key(const KeyEvent &e) override;
  void update() override;
  void draw(Canvas &c) override;
  void tune(double hz); // from the band map

private:
  bool sync_spans(); // (re)build the spans after an open; false while there are none
  void apply();      // push _want to the radio
  void clear_hold() { std::fill(_held.begin(), _held.end(), kNoDb); }
  void draw_header(Canvas &c);
  void draw_spectrum(Canvas &c);
  void draw_help(Canvas &c);

  Radio &_radio;
  double _max_cont;
  std::vector<Span> _spans;
  int _span = 0;
  unsigned _opens = 0;    // Radio::opens() the spans were built for
  wsdr::RxSettings _want; // this page's tuning (the band map retunes the radio; enter() restores it)
  bool _help = false, _hold = false;

  // the latest line
  double _f0 = 0, _f1 = 0; // Hz at the left edge of x = 0 and the right edge of x = W-1
  double _df = 0;          // FFT bin spacing
  wsdr::BankMeta _meta;    // centre, shift, gapped, run
  std::vector<float> _avg, _held; // dBFS per column
  float _floor = kNoDb;           // smoothed noise floor
  PixelRing _wf;
};

} // namespace pocket
