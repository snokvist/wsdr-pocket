// SPDX-License-Identifier: GPL-2.0-only
// RGB565 drawing into a back buffer, shown on a Linux framebuffer (the Cardputer Zero's 320x170 LCD,
// /dev/fb_lcd). Without a framebuffer (--fb none) it only draws into memory, for screenshots.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pocket {

using Px = uint16_t; // RGB565

constexpr Px rgb(int r, int g, int b) {
  return static_cast<Px>(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

enum class Font { Small, Big }; // Terminus 6x12 / 8x16

class Canvas {
public:
  Canvas(int w, int h) : _w(w), _h(h), _px(static_cast<size_t>(w) * h, 0) {}
  int w() const { return _w; }
  int h() const { return _h; }
  Px *row(int y) { return &_px[static_cast<size_t>(y) * _w]; }
  const Px *row(int y) const { return &_px[static_cast<size_t>(y) * _w]; }

  void clear(Px c) { std::fill(_px.begin(), _px.end(), c); }
  void pixel(int x, int y, Px c) {
    if (x >= 0 && y >= 0 && x < _w && y < _h)
      row(y)[x] = c;
  }
  void fill(int x, int y, int w, int h, Px c);
  void hline(int x, int y, int w, Px c) { fill(x, y, w, 1, c); }
  void vline(int x, int y, int h, Px c) { fill(x, y, 1, h, c); }
  void frame(int x, int y, int w, int h, Px c); // 1-px outline
  // Mix c over the rectangle at alpha/256 (shading).
  void shade(int x, int y, int w, int h, Px c, int alpha);
  // Text at (x, y) = top-left; returns the x after the last glyph.
  int text(int x, int y, const std::string &s, Px fg, Font f = Font::Small);
  void text_scaled(int x, int y, const std::string &s, Px fg, int k); // the big font, each pixel k x k
  static int text_w(const std::string &s, Font f = Font::Small);

  bool save_png(const std::string &path) const;

private:
  int _w, _h;
  std::vector<Px> _px;
};

class Framebuffer {
public:
  ~Framebuffer();
  // Opens and maps dev; false (with err) if it cannot or the mode is not 16 bpp.
  bool open(const std::string &dev, std::string &err);
  // Copies the canvas (clipped) to the screen: only the rows that changed since the last call (the
  // LCD's fbdev flushes the pages written to it, so an unchanged row costs nothing).
  void show(const Canvas &c);
  // The mapping, and what it held when opened (for ScreenLease to put back).
  uint8_t *mem() const { return _mem; }
  size_t len() const { return _len; }
  const std::vector<uint8_t> &saved() const { return _saved; }

private:
  std::vector<uint8_t> _saved;
  std::vector<Px> _shown; // what the screen holds (w * h)
  uint8_t *_mem = nullptr;
  size_t _len = 0;
  int _w = 0, _h = 0, _stride = 0;
};

} // namespace pocket
