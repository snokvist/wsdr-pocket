// SPDX-License-Identifier: GPL-2.0-only
// The band map: sweeps a whole band (2.4 GHz or 5 GHz) and stacks one row per sweep.
//
//   y 0-15    header: band, slice span, sweep progress, stream state
//   y 17-64   the latest sweep (and max hold), auto-scaled to its noise floor
//   y 65-76   channel axis
//   y 77-169  one 3-px row per sweep, newest on top; the sweep in progress fills the top row
//
// The Receiver steps the radio (wsdr::Receiver::sweep: a short idle gap between steps keeps the
// 8812BU's RX DMA from stalling); its banks carry the step and pass. The map starts idle and says
// what Enter will do: sweeping in gapped slices is fast (5 GHz at 40 MHz is ~28 steps) but, as
// everywhere else, gapped only when picked. A cursor (Z/C) marks a frequency; Tab takes the
// spectrum page there.
#pragma once

#include <chrono>
#include <vector>

#include "channels.h"
#include "plot.h"

namespace pocket {

class MapPage : public Page {
public:
  MapPage(Radio &radio, double max_cont_msps);
  void enter() override;
  void leave() override;
  bool key(const KeyEvent &e) override;
  void update() override;
  void draw(Canvas &c) override;
  double cursor() const { return _cursor; } // Hz, 0 = none

private:
  bool sync_spans(); // (re)build the spans after an open; false while there are none
  void start();
  void stop();
  void finish_sweep();
  void clear();      // forget the band's sweeps

  Radio &_radio;
  double _max_cont;
  std::vector<Span> _spans; // widest first
  int _span = 0;
  unsigned _opens = 0;      // Radio::opens() the spans were built for
  const BandRange *_band = &kBand5;
  bool _hold = false;
  double _cursor = 0;

  bool _sweeping = false;
  size_t _steps = 0;        // steps in a sweep
  int _step = -1;           // the step of the latest line
  int64_t _pass = -1;       // the pass in progress (-1: none seen yet)
  std::chrono::steady_clock::time_point _sweep_t0{};
  double _sweep_s = 0;      // the last full sweep's duration (0: none yet)

  std::vector<float> _cur, _last, _held; // dBFS per column: the sweep in progress, the last, max hold
  float _floor = kNoDb;
  PixelRing _rows;
};

} // namespace pocket
