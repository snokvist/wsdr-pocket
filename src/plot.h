// SPDX-License-Identifier: GPL-2.0-only
// What both pages share: palette, spans, the dB scale and trace, waterfall colours and rows, the
// channel axis, the stream state, the toast and the page interface.
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>

#include "fb.h"
#include "input.h"
#include "radio.h"

namespace pocket {

constexpr int kScreenW = 320, kScreenH = 170;
constexpr int kHeadH = 16;
constexpr float kNoDb = -200; // "no value" in a column

const Px kBg = rgb(0, 0, 0), kPanel = rgb(18, 22, 30), kGrid = rgb(40, 48, 60), kDim = rgb(110, 120, 135),
         kText = rgb(225, 230, 235), kTrace = rgb(80, 200, 255), kFillC = rgb(20, 60, 90),
         kHold = rgb(255, 210, 60), kWarn = rgb(255, 170, 40), kErr = rgb(255, 80, 70), kOk = rgb(90, 220, 120),
         kMark = rgb(255, 120, 200);

// A span the radio offers: a rate, continuous or gapped.
struct Span {
  int rate_sel;
  bool gapped;
  double fs() const { return wsdr::Receiver::rate_of(rate_sel); }
};
std::string span_name(const Span &s); // "2.5 MHz", "40 MHz gap"
// The spans an adapter offers, narrowest first: its continuous rates up to max_cont_msps (and at
// least min_fs), then its gapped ones.
std::vector<Span> spans_for(const wsdr::RxCaps &c, double max_cont_msps, double min_fs = 0);
// The 8812EU's board has no 2.4 GHz front end.
inline bool five_ghz_only(const wsdr::RxCaps &c) { return c.pid == wsdr::kPid8812eu; }

// The 20th percentile of the columns that hold a value: the noise floor (kNoDb if none).
float noise_floor(std::vector<float> v);
// Max-merge a spectrum row into columns spanning [f0, f1) Hz (the row may cover part of it).
void merge_columns(const studio::Row &r, double f0, double f1, std::vector<float> &cols);
inline int x_of(double hz, double f0, double f1, int w) {
  return static_cast<int>(std::floor((hz - f0) / (f1 - f0) * w));
}

// A dB axis over a plot area: 60 dB from 10 dB below the floor.
struct DbScale {
  int y, h;
  float top;
  DbScale(int y_, int h_, float floor) : y(y_), h(h_), top((floor <= kNoDb ? -90 : floor) + 50) {}
  int y_of(float db) const;
};
// Grid (10 dB lines, labels every 20 dB if asked), the line filled below, max hold dots (if given).
void draw_trace(Canvas &c, const DbScale &s, const std::vector<float> &line, const std::vector<float> *hold,
                bool labels);

Px heat(float db, float floor); // waterfall colour: 45 dB from 3 dB below the floor

// A ring of screen-wide pixel rows, newest first.
class PixelRing {
public:
  explicit PixelRing(int rows) : _n(rows), _px(static_cast<size_t>(rows) * kScreenW, kBg) {}
  Px *push() { // the next row to fill (the oldest one)
    Px *r = &_px[static_cast<size_t>(_head) * kScreenW];
    _head = (_head + 1) % _n;
    return r;
  }
  const Px *back(int i) const { return &_px[static_cast<size_t>(((_head - 1 - i) % _n + _n) % _n) * kScreenW]; }
  void clear() { std::fill(_px.begin(), _px.end(), kBg); }
  // Rows newest first from y down to the bottom of the screen, each px_per_row tall.
  void draw(Canvas &c, int y, int px_per_row = 1) const;

private:
  int _n, _head = 0;
  std::vector<Px> _px;
};

// Channel numbers along [f0, f1] Hz at y (h px tall), at the finest step leaving >= 30 px per label.
void draw_channel_axis(Canvas &c, int y, int h, double f0, double f1);

// The stream state ("opening", "live", "gapped", "tuning", errors), right-aligned in the header.
void draw_state(Canvas &c, Radio &radio, bool gapped);

void draw_box(Canvas &c, int x, int y, int w, int h); // a framed panel
// s word-wrapped into lines at most w px wide from y down, while above y_end; returns the y after it.
int draw_wrapped(Canvas &c, int x, int y, int w, const std::string &s, Px fg, int y_end = kScreenH);

class Toast {
public:
  void show(const std::string &s, int ms = 2500);
  void draw(Canvas &c, int y) const; // centred box, top at y, while it lasts

private:
  std::string _s;
  std::chrono::steady_clock::time_point _until{};
};

class Page {
public:
  virtual ~Page() = default;
  virtual void enter() {} // the page becomes visible (it may retune the radio)
  virtual void leave() {} // another page takes over
  virtual bool key(const KeyEvent &e) = 0; // false: not used (Esc, Tab: main's)
  virtual void update() = 0;               // take the radio's lines
  virtual void draw(Canvas &c) = 0;
  Toast toast;
};

} // namespace pocket
