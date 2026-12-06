// SPDX-License-Identifier: GPL-2.0-only
#include "plot.h"

#include <cstdio>

#include "channels.h"

namespace pocket {

std::string span_name(const Span &s) {
  char b[32];
  std::snprintf(b, sizeof b, s.fs() < 5e6 ? "%.1f MHz%s" : "%.0f MHz%s", s.fs() / 1e6, s.gapped ? " gap" : "");
  return b;
}

std::vector<Span> spans_for(const wsdr::RxCaps &c, double max_cont_msps, double min_fs) {
  std::vector<Span> v;
  for (int r = 5; r >= c.min_rate_sel; r--) {
    const Span s{r, false};
    if (s.fs() >= min_fs && s.fs() <= max_cont_msps * 1e6 + 1)
      v.push_back(s);
  }
  for (int r = c.min_rate_sel - 1; r >= c.gapped_min_rate_sel; r--)
    v.push_back({r, true});
  return v;
}

float noise_floor(std::vector<float> v) {
  v.erase(std::remove_if(v.begin(), v.end(), [](float x) { return x <= kNoDb; }), v.end());
  if (v.empty())
    return kNoDb;
  std::nth_element(v.begin(), v.begin() + static_cast<long>(v.size() / 5), v.end());
  return v[v.size() / 5];
}

void merge_columns(const studio::Row &r, double f0, double f1, std::vector<float> &cols) {
  const int n = static_cast<int>(r.avg.size()), w = static_cast<int>(cols.size());
  if (n == 0)
    return;
  const double lo = r.f0 - r.df / 2; // the row's lower edge
  const int x0 = std::max(0, x_of(lo, f0, f1, w)), x1 = std::min(w, x_of(lo + r.df * n, f0, f1, w) + 1);
  for (int x = x0; x < x1; x++) {
    // the bins under this column (at least one)
    const double a = f0 + (f1 - f0) * x / w, b = f0 + (f1 - f0) * (x + 1) / w;
    const int b0 = std::clamp(static_cast<int>((a - lo) / r.df), 0, n - 1);
    const int b1 = std::clamp(static_cast<int>((b - lo) / r.df), b0 + 1, n);
    float &v = cols[static_cast<size_t>(x)];
    v = std::max(v, *std::max_element(r.avg.begin() + b0, r.avg.begin() + b1));
  }
}

int DbScale::y_of(float db) const { return y + std::clamp(static_cast<int>((top - db) / 60 * h), 0, h - 1); }

void draw_trace(Canvas &c, const DbScale &s, const std::vector<float> &line, const std::vector<float> *hold,
                bool labels) {
  for (int db = static_cast<int>(std::ceil((s.top - 60) / 10)) * 10; db <= s.top; db += 10) {
    const int y = s.y_of(static_cast<float>(db));
    c.hline(0, y, c.w(), kGrid);
    if (labels && db % 20 == 0 && y >= s.y + 11) // (lines 10 px apart, the font 12 px: every other one)
      c.text(1, y - 11, std::to_string(db), kDim);
  }
  int prev = -1;
  for (int x = 0; x < static_cast<int>(line.size()); x++) {
    const float v = line[static_cast<size_t>(x)];
    if (v > kNoDb) {
      const int y = s.y_of(v);
      c.vline(x, y + 1, s.y + s.h - y - 1, kFillC);
      const int yp = prev < 0 ? y : prev; // join steep steps
      c.vline(x, std::min(y, yp), std::abs(y - yp) + 1, kTrace);
      prev = y;
    } else {
      prev = -1;
    }
    if (hold && (*hold)[static_cast<size_t>(x)] > kNoDb)
      c.pixel(x, s.y_of((*hold)[static_cast<size_t>(x)]), kHold);
  }
}

Px heat(float db, float floor) {
  static const Px *lut = [] {
    static Px t[256];
    const int stops[][4] = {{0, 0, 0, 0}, {60, 10, 20, 140}, {120, 0, 170, 220}, {180, 240, 230, 40},
                            {225, 240, 60, 30}, {255, 255, 255, 255}};
    for (int k = 0; k < 5; k++)
      for (int v = stops[k][0]; v <= stops[k + 1][0]; v++) {
        const int a = v - stops[k][0], n = stops[k + 1][0] - stops[k][0];
        t[v] = rgb(stops[k][1] + (stops[k + 1][1] - stops[k][1]) * a / n,
                   stops[k][2] + (stops[k + 1][2] - stops[k][2]) * a / n,
                   stops[k][3] + (stops[k + 1][3] - stops[k][3]) * a / n);
      }
    return t;
  }();
  return lut[std::clamp(static_cast<int>((db - (floor - 3)) * 255 / 45), 0, 255)];
}

void PixelRing::draw(Canvas &c, int y, int px_per_row) const {
  for (int i = 0; y < c.h(); i++)
    for (int k = 0; k < px_per_row && y < c.h(); k++, y++)
      std::copy_n(back(i), kScreenW, c.row(y));
}

void draw_channel_axis(Canvas &c, int y, int h, double f0, double f1) {
  c.fill(0, y, c.w(), h, kPanel);
  if (f1 <= f0)
    return;
  const double px_per_mhz = c.w() / ((f1 - f0) / 1e6);
  const bool b24 = in_24(f0);
  int step = 160;
  for (int s : {5, 20, 40, 80, 160})
    if (s * px_per_mhz >= 30) {
      step = s;
      break;
    }
  if (b24 && step == 20)
    step = 25; // ch 1, 6, 11
  for (long m = static_cast<long>(std::ceil(f0 / 1e6)); m <= static_cast<long>(f1 / 1e6); m++) {
    const int ch = channel_at(m * 1e6);
    if (!ch)
      continue;
    if (b24 ? !(step <= 5 || (ch - 1) % (step / 5) == 0 || ch == 14) : (m - 5000) % step != 0)
      continue;
    const int x = x_of(m * 1e6, f0, f1, c.w());
    const std::string t = std::to_string(ch);
    c.vline(x, y, 3, kDim);
    c.text(std::clamp(x - Canvas::text_w(t) / 2, 0, c.w() - Canvas::text_w(t)), y, t, kText);
  }
}

void draw_state(Canvas &c, Radio &radio, bool gapped) {
  std::string st;
  Px col;
  if (!radio.opened()) {
    const bool err = !radio.open_error().empty();
    st = err ? "no adapter" : "opening";
    col = err ? kErr : kWarn;
  } else {
    const wsdr::RxStatus s = radio.status();
    switch (s.state) {
    case wsdr::RxState::Streaming:
      st = s.settling ? "tuning" : gapped ? "gapped" : "live";
      col = s.settling ? kWarn : kOk;
      break;
    case wsdr::RxState::Starting:
    case wsdr::RxState::Opening:
      st = "starting";
      col = kWarn;
      break;
    default:
      st = wsdr::rx_state_name(s.state);
      col = kErr;
    }
    if (s.restarts)
      st += " r" + std::to_string(s.restarts);
  }
  c.text(c.w() - Canvas::text_w(st) - 2, 3, st, col);
}

void draw_box(Canvas &c, int x, int y, int w, int h) {
  c.fill(x, y, w, h, kPanel);
  c.frame(x, y, w, h, kDim);
}

int draw_wrapped(Canvas &c, int x, int y, int w, const std::string &s, Px fg, int y_end) {
  const size_t per = static_cast<size_t>(std::max(1, w / Canvas::text_w("m")));
  std::string line;
  const auto flush = [&] {
    if (!line.empty() && y + 12 <= y_end)
      c.text(x, y, line, fg), y += 13;
    line.clear();
  };
  for (size_t i = 0; i < s.size();) {
    size_t e = s.find(' ', i);
    if (e == std::string::npos)
      e = s.size();
    std::string word = s.substr(i, e - i);
    if (!line.empty() && line.size() + 1 + word.size() > per)
      flush();
    for (; line.empty() && word.size() > per; word.erase(0, per)) { // (a word longer than a line: split)
      line = word.substr(0, per);
      flush();
    }
    line += (line.empty() ? "" : " ") + word;
    i = e + 1;
  }
  flush();
  return y;
}

void Toast::show(const std::string &s, int ms) {
  _s = s;
  _until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
}

void Toast::draw(Canvas &c, int y) const {
  if (std::chrono::steady_clock::now() >= _until)
    return;
  const int w = Canvas::text_w(_s) + 8, x = (c.w() - w) / 2;
  draw_box(c, x, y, w, 15);
  c.text(x + 4, y + 2, _s, kText);
}

} // namespace pocket
