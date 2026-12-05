// SPDX-License-Identifier: GPL-2.0-only
#include "spectrum_page.h"

#include <cstdio>

#include "channels.h"

namespace pocket {

namespace {
constexpr int kW = kScreenW;
constexpr int kSpecY = kHeadH + 1, kSpecH = 60;
constexpr int kAxisY = kSpecY + kSpecH, kAxisH = 12;
constexpr int kWfY = kAxisY + kAxisH;
} // namespace

SpectrumPage::SpectrumPage(Radio &radio, const wsdr::RxSettings &initial, double max_cont_msps)
    : _radio(radio), _max_cont(max_cont_msps), _want(initial), _avg(kW, kNoDb), _held(kW, kNoDb),
      _wf(kScreenH - kWfY) {}

bool SpectrumPage::sync_spans() {
  if (_radio.opened() && _radio.opens() != _opens) {
    _opens = _radio.opens();
    _spans = spans_for(_radio.caps(), _max_cont);
    const auto it = std::find_if(_spans.begin(), _spans.end(), [&](const Span &s) {
      return s.rate_sel == _want.rate_sel && s.gapped == _want.allow_gapped;
    });
    _span = it == _spans.end() ? 0 : static_cast<int>(it - _spans.begin());
    if (it == _spans.end() && !_spans.empty()) { // (another adapter, without the span we had)
      _want.rate_sel = _spans[0].rate_sel;
      _want.allow_gapped = _spans[0].gapped;
      apply();
    }
  }
  return !_spans.empty();
}

void SpectrumPage::apply() {
  _radio.set(_want);
  clear_hold();
}

void SpectrumPage::enter() {
  _radio.take_lines(); // lines of another page's tuning
  sync_spans();
  apply();
}

void SpectrumPage::tune(double hz) {
  const BandRange &b = band_of(hz);
  _want.freq = std::clamp(hz, b.lo, b.hi);
}

bool SpectrumPage::key(const KeyEvent &e) {
  if (e.key == Key::Help || (e.key == Key::Back && _help)) {
    _help = !_help;
    return true;
  }
  if (!sync_spans())
    return false; // nothing to tune before the adapter is open
  switch (e.key) {
  case Key::Left:
  case Key::Right: {
    const double step = (Span{_want.rate_sel, false}.fs() >= 20e6 ? 20e6 : 5e6) * (e.shift ? 4 : 1);
    _want.freq = step_freq(_want.freq, e.key == Key::Left ? -1 : 1, step);
    apply();
    break;
  }
  case Key::Up:
  case Key::Down:
    if (_want.agc) {
      toast.show("AGC is on: G for fixed gain");
      break;
    }
    _want.gain_db = std::clamp(_want.gain_db + (e.key == Key::Up ? 1 : -1) * (e.shift ? 6 : 2), 0.0,
                               _radio.caps().gain_max);
    apply();
    break;
  case Key::Span: {
    _span = (_span + 1) % static_cast<int>(_spans.size());
    const Span &s = _spans[static_cast<size_t>(_span)];
    _want.rate_sel = s.rate_sel;
    _want.allow_gapped = s.gapped;
    apply();
    toast.show(s.gapped ? "gapped: whole slices, with gaps between" : "continuous");
    break;
  }
  case Key::Agc:
    _want.agc = !_want.agc;
    apply();
    toast.show(_want.agc ? "chip AGC" : "fixed gain");
    break;
  case Key::Peak:
    _hold = !_hold;
    clear_hold();
    toast.show(_hold ? "max hold on" : "max hold off");
    break;
  case Key::Band:
    if (five_ghz_only(_radio.caps())) {
      toast.show("this adapter: 5 GHz only");
      break;
    }
    _want.freq = (in_24(_want.freq) ? kBand5 : kBand24).home;
    apply();
    break;
  default:
    return false;
  }
  return true;
}

void SpectrumPage::update() {
  sync_spans();
  for (const Line &l : _radio.take_lines()) {
    const studio::Row &r = l.row;
    const int n = static_cast<int>(r.avg.size());
    if (n == 0 || r.path != 0 || l.meta.step >= 0) // (sweep lines: the band map's)
      continue;
    const double lo = r.f0 - r.df / 2, hi = lo + r.df * n;
    if (l.meta.gen != _meta.gen || l.meta.cfg != _meta.cfg) { // a new run or tuning
      clear_hold();
      if (_f1 > _f0) // a dim line in the waterfall marks it
        std::fill_n(_wf.push(), kW, kGrid);
    }
    _meta = l.meta;
    _f0 = lo;
    _f1 = hi;
    _df = r.df;
    std::fill(_avg.begin(), _avg.end(), kNoDb);
    merge_columns(r, lo, hi, _avg);
    if (_hold)
      for (int x = 0; x < kW; x++)
        _held[static_cast<size_t>(x)] = std::max(_held[static_cast<size_t>(x)], _avg[static_cast<size_t>(x)]);
    const float p20 = noise_floor(_avg);
    _floor = _floor <= kNoDb || std::abs(p20 - _floor) > 20 ? p20 : _floor + 0.1f * (p20 - _floor);
    Px *row = _wf.push();
    for (int x = 0; x < kW; x++)
      row[x] = heat(_avg[static_cast<size_t>(x)], _floor);
  }
}

void SpectrumPage::draw(Canvas &c) {
  c.clear(kBg);
  draw_header(c);
  draw_spectrum(c);
  draw_channel_axis(c, kAxisY, kAxisH, _f0, _f1);
  _wf.draw(c, kWfY);
  toast.draw(c, kSpecY + kSpecH - 18);
  if (_help)
    draw_help(c);
}

void SpectrumPage::draw_header(Canvas &c) {
  c.fill(0, 0, kW, kHeadH, kPanel);
  int x = c.text(2, 0, mhz(_want.freq), kText, Font::Big);
  x = c.text(x + 2, 3, "MHz", kDim);
  if (const int ch = channel_at(_want.freq))
    x = c.text(x + 8, 3, "ch " + std::to_string(ch), kText);
  if (!_spans.empty()) {
    const Span &s = _spans[static_cast<size_t>(_span)];
    x = c.text(x + 10, 3, span_name(s), s.gapped ? kWarn : kText);
    char g[16];
    std::snprintf(g, sizeof g, "G%.0f", _want.gain_db);
    c.text(x + 10, 3, _want.agc ? "AGC" : g, kText);
  }
  draw_state(c, _radio, _meta.gapped);
}

void SpectrumPage::draw_spectrum(Canvas &c) {
  const DbScale s(kSpecY, kSpecH, _floor);
  const std::string err = _radio.opened() ? std::string() : _radio.open_error();
  if (!err.empty()) {
    draw_trace(c, s, {}, nullptr, true);
    int y = kSpecY + 4; // the error, wrapped into the plot
    for (size_t i = 0; i < err.size() && y < kSpecY + kSpecH - 12; i += 52, y += 12)
      c.text(4, y, err.substr(i, 52), kErr);
    return;
  }
  if (_f1 <= _f0) {
    draw_trace(c, s, {}, nullptr, true);
    return;
  }
  draw_trace(c, s, _avg, _hold ? &_held : nullptr, true);
  // chip artefacts at the hardware centre: shaded and labelled, never hidden
  const double centre = _meta.centre_hz, fs = _f1 - _f0;
  const bool cu = _radio.caps().cu;
  double half = 0;
  const char *label = nullptr;
  if (cu && _meta.gapped) {
    half = fs * 0.015;
    label = "chip notch";
  } else if (!cu && fs >= 10e6 && in_24(centre)) {
    half = 1e6;
    label = "centre dip";
  }
  if (label) {
    const int x0 = x_of(centre - half, _f0, _f1, kW), x1 = std::max(x_of(centre + half, _f0, _f1, kW), x0 + 1);
    c.shade(x0, kSpecY, x1 - x0, kSpecH, kWarn, 70);
    c.text(std::min(x1 + 2, kW - Canvas::text_w(label)), kSpecY + 1, label, kWarn);
  }
  // the requested frequency, when the radio sits beside it (its 5 MHz synthesizer grid)
  if (std::abs(_meta.shift_hz) > _df) {
    const int x = x_of(centre + _meta.shift_hz, _f0, _f1, kW);
    for (int y = kSpecY; y < kSpecY + kSpecH; y += 3)
      c.pixel(x, y, kMark);
  }
}

void SpectrumPage::draw_help(Canvas &c) {
  static const char *lines[] = {
      "Z / C  or  Fn+arrows   tune (Shift: x4)",
      "F / X                  gain (Shift: 6 dB)",
      "S   span (gapped spans only when picked)",
      "G   chip AGC / fixed gain",
      "P   max hold          B   2.4 / 5 GHz",
      "Tab band map          Fn+P  screenshot",
      "H   this help         Esc twice: exit",
  };
  const int n = static_cast<int>(sizeof lines / sizeof *lines);
  const int w = 262, h = n * 12 + 10, x = (kW - w) / 2, y = (kScreenH - h) / 2;
  draw_box(c, x, y, w, h);
  for (int i = 0; i < n; i++)
    c.text(x + 6, y + 5 + i * 12, lines[i], kText);
}

} // namespace pocket
