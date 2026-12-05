// SPDX-License-Identifier: GPL-2.0-only
#include "map_page.h"

#include <cstdio>

namespace pocket {

namespace {
constexpr int kW = kScreenW;
constexpr int kPlotY = kHeadH + 1, kPlotH = 48;
constexpr int kAxisY = kPlotY + kPlotH, kAxisH = 12;
constexpr int kRowsY = kAxisY + kAxisH;
constexpr int kRowPx = 3;          // screen rows per sweep
constexpr double kDwellS = 0.2;    // per step: a few spectrum rows (20/s) after the run starts
constexpr double kGapS = 0.03;     // idle between steps (wsdr::Receiver::sweep)
} // namespace

MapPage::MapPage(Radio &radio, double max_cont_msps)
    : _radio(radio), _max_cont(max_cont_msps), _cur(kW, kNoDb), _last(kW, kNoDb), _held(kW, kNoDb),
      _rows((kScreenH - kRowsY + kRowPx - 1) / kRowPx) {}

bool MapPage::sync_spans() {
  if (_radio.opened() && _radio.opens() != _opens) {
    _opens = _radio.opens();
    _sweeping = false; // a reopen ended any sweep
    // not 2.5 MS/s: on the 5 MHz grid its slices would sample half the band
    _spans = spans_for(_radio.caps(), _max_cont, 5e6);
    std::reverse(_spans.begin(), _spans.end());
    // 80 MS/s slices are ~5 % sampled on USB 2 and restart more: prefer 40
    const auto it = std::find_if(_spans.begin(), _spans.end(), [](const Span &s) { return s.rate_sel == 1; });
    _span = it == _spans.end() ? 0 : static_cast<int>(it - _spans.begin());
    if (five_ghz_only(_radio.caps()))
      _band = &kBand5;
  }
  return !_spans.empty();
}

void MapPage::enter() {
  _radio.take_lines();
  sync_spans(); // idle until Enter: the user picks the sweep
}

void MapPage::leave() {
  if (_sweeping)
    stop();
}

void MapPage::start() {
  const Span &s = _spans[static_cast<size_t>(_span)];
  wsdr::RxSettings w = _radio.settings();
  w.rate_sel = s.rate_sel;
  w.allow_gapped = s.gapped;
  _radio.set(w);
  // the hardware centres the radio tunes to (its 5 MHz grid, clamped per channel width)
  std::vector<double> centres;
  const bool cu = _radio.caps().cu;
  for (double c = _band->view_lo + s.fs() / 2; c - s.fs() / 2 < _band->view_hi; c += s.fs()) {
    w.freq = c;
    centres.push_back(wsdr::Receiver::centre_for(w, cu));
  }
  centres.erase(std::unique(centres.begin(), centres.end()), centres.end());
  _radio.sweep(centres, kDwellS, kGapS);
  _steps = centres.size();
  _step = -1;
  _pass = -1;
  std::fill(_cur.begin(), _cur.end(), kNoDb);
  _sweeping = true;
  _sweep_t0 = std::chrono::steady_clock::now();
}

void MapPage::stop() {
  _radio.sweep({}, 0, 0);
  _sweeping = false;
}

void MapPage::clear() {
  _rows.clear();
  for (auto *v : {&_cur, &_last, &_held})
    std::fill(v->begin(), v->end(), kNoDb);
  _sweep_s = 0;
  _floor = kNoDb;
  _cursor = 0;
}

void MapPage::finish_sweep() {
  const auto now = std::chrono::steady_clock::now();
  _sweep_s = std::chrono::duration<double>(now - _sweep_t0).count();
  _sweep_t0 = now;
  _last = _cur;
  _floor = noise_floor(_last);
  if (_hold)
    for (int x = 0; x < kW; x++)
      _held[static_cast<size_t>(x)] = std::max(_held[static_cast<size_t>(x)], _last[static_cast<size_t>(x)]);
  Px *row = _rows.push();
  for (int x = 0; x < kW; x++) {
    const float v = _last[static_cast<size_t>(x)];
    row[x] = v <= kNoDb ? kGrid : heat(v, _floor);
  }
  std::fill(_cur.begin(), _cur.end(), kNoDb);
}

bool MapPage::key(const KeyEvent &e) {
  if (!sync_spans())
    return false;
  switch (e.key) {
  case Key::Enter:
    if (_sweeping) {
      stop();
      toast.show("sweep stopped");
    } else {
      start();
    }
    break;
  case Key::Span:
    _span = (_span + 1) % static_cast<int>(_spans.size());
    if (_sweeping)
      start();
    break;
  case Key::Band:
    if (five_ghz_only(_radio.caps())) {
      toast.show("this adapter: 5 GHz only");
      break;
    }
    _band = _band == &kBand5 ? &kBand24 : &kBand5;
    clear();
    if (_sweeping)
      start();
    break;
  case Key::Left:
  case Key::Right:
    _cursor = _cursor == 0 ? _band->home
                           : step_freq(_cursor, e.key == Key::Left ? -1 : 1, (_band == &kBand24 ? 5e6 : 20e6) * (e.shift ? 4 : 1));
    break;
  case Key::Peak:
    _hold = !_hold;
    std::fill(_held.begin(), _held.end(), kNoDb);
    toast.show(_hold ? "max hold on (per sweep)" : "max hold off");
    break;
  default:
    return false;
  }
  return true;
}

void MapPage::update() {
  sync_spans();
  for (const Line &l : _radio.take_lines()) {
    if (!_sweeping || l.meta.step < 0 || l.row.path != 0)
      continue;
    if (_pass >= 0 && static_cast<int64_t>(l.meta.pass) != _pass)
      finish_sweep(); // the first line of the next pass: the last one is complete
    _pass = l.meta.pass;
    _step = l.meta.step;
    merge_columns(l.row, _band->view_lo, _band->view_hi, _cur);
  }
}

void MapPage::draw(Canvas &c) {
  c.clear(kBg);
  c.fill(0, 0, kW, kHeadH, kPanel);
  int x = c.text(2, 0, _band->name, kText, Font::Big);
  const bool built = !_spans.empty();
  if (built) {
    const Span &s = _spans[static_cast<size_t>(_span)];
    x = c.text(x + 8, 3, span_name(s), s.gapped ? kWarn : kText);
  }
  char b[48];
  if (_cursor > 0) {
    const int ch = channel_at(_cursor);
    std::snprintf(b, sizeof b, ch ? "@%s ch%d" : "@%s", mhz(_cursor, 0).c_str(), ch);
    x = c.text(x + 8, 3, b, kMark);
  } else {
    if (_sweeping && _step >= 0) {
      std::snprintf(b, sizeof b, "%d/%zu", _step + 1, _steps);
      x = c.text(x + 8, 3, b, kDim);
    }
    if (_sweep_s > 0) {
      std::snprintf(b, sizeof b, "%.0f s", _sweep_s);
      c.text(x + 8, 3, b, kDim);
    }
  }
  draw_state(c, _radio, _sweeping && _spans[static_cast<size_t>(_span)].gapped);

  draw_trace(c, DbScale(kPlotY, kPlotH, _floor), _sweep_s > 0 ? _last : _cur, _hold ? &_held : nullptr, false);
  draw_channel_axis(c, kAxisY, kAxisH, _band->view_lo, _band->view_hi);

  int y = kRowsY;
  if (_sweeping) { // the sweep in progress
    for (int i = 0; i < kW; i++) {
      const float v = _cur[static_cast<size_t>(i)];
      c.vline(i, y, kRowPx, v <= kNoDb ? kBg : heat(v, _floor));
    }
    y += kRowPx + 1;
  }
  _rows.draw(c, y, kRowPx);
  if (_cursor > 0) {
    const int cx = x_of(_cursor, _band->view_lo, _band->view_hi, kW);
    for (int yy = kPlotY; yy < kScreenH; yy += 2)
      c.pixel(cx, yy, kMark);
  }
  if (!built) {
    c.text(8, kRowsY + 20, _radio.open_error().empty() ? "waiting for the adapter" : "no adapter", kDim);
  } else if (!_sweeping) {
    std::snprintf(b, sizeof b, "Enter: sweep in %s slices", span_name(_spans[static_cast<size_t>(_span)]).c_str());
    const std::string l2 = "S slices  B band  Z/C cursor  Tab spectrum";
    const int w = std::max(Canvas::text_w(b), Canvas::text_w(l2)) + 10, bx = (kW - w) / 2, by = kRowsY + 20;
    draw_box(c, bx, by, w, 30);
    c.text(bx + 5, by + 3, b, kText);
    c.text(bx + 5, by + 15, l2, kDim);
  }
  toast.draw(c, kPlotY + kPlotH - 18);
}

} // namespace pocket
