// SPDX-License-Identifier: GPL-2.0-only
#include "fb.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "font_data.h"

namespace pocket {

void Canvas::fill(int x, int y, int w, int h, Px c) {
  const int x0 = std::max(x, 0), y0 = std::max(y, 0);
  const int x1 = std::min(x + w, _w), y1 = std::min(y + h, _h);
  for (int yy = y0; yy < y1; yy++)
    std::fill(row(yy) + x0, row(yy) + std::max(x0, x1), c);
}

void Canvas::frame(int x, int y, int w, int h, Px c) {
  hline(x, y, w, c);
  hline(x, y + h - 1, w, c);
  vline(x, y, h, c);
  vline(x + w - 1, y, h, c);
}

void Canvas::shade(int x, int y, int w, int h, Px c, int a) {
  const int cr = c >> 11, cg = (c >> 5) & 63, cb = c & 31;
  const int x0 = std::max(x, 0), y0 = std::max(y, 0);
  const int x1 = std::min(x + w, _w), y1 = std::min(y + h, _h);
  for (int yy = y0; yy < y1; yy++)
    for (int xx = x0; xx < x1; xx++) {
      Px &p = row(yy)[xx];
      const int r = p >> 11, g = (p >> 5) & 63, b = p & 31;
      p = static_cast<Px>(((r + (cr - r) * a / 256) << 11) | ((g + (cg - g) * a / 256) << 5) |
                          (b + (cb - b) * a / 256));
    }
}

int Canvas::text_w(const std::string &s, Font f) {
  return static_cast<int>(s.size()) * (f == Font::Big ? kBigW : kSmallW);
}

int Canvas::text(int x, int y, const std::string &s, Px fg, Font f) {
  const int gw = f == Font::Big ? kBigW : kSmallW, gh = f == Font::Big ? kBigH : kSmallH;
  for (unsigned char ch : s) {
    const int i = ch >= 32 && ch < 127 ? ch - 32 : '?' - 32;
    const uint16_t *g = f == Font::Big ? kBigGlyphs[i] : kSmallGlyphs[i];
    for (int yy = 0; yy < gh; yy++)
      for (int xx = 0; xx < gw; xx++)
        if (g[yy] >> (gw - 1 - xx) & 1)
          pixel(x + xx, y + yy, fg);
    x += gw;
  }
  return x;
}

void Canvas::text_scaled(int x, int y, const std::string &s, Px fg, int k) {
  Canvas g(text_w(s, Font::Big), kBigH);
  g.text(0, 0, s, 1, Font::Big);
  for (int yy = 0; yy < g.h(); yy++)
    for (int xx = 0; xx < g.w(); xx++)
      if (g.row(yy)[xx])
        fill(x + xx * k, y + yy * k, k, k, fg);
}

// PNG with stored (uncompressed) deflate blocks: no zlib needed, and screenshots are small anyway.
namespace {
uint32_t crc32(const uint8_t *p, size_t n, uint32_t c = 0) {
  static uint32_t t[256];
  if (!t[1])
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t v = i;
      for (int k = 0; k < 8; k++)
        v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
      t[i] = v;
    }
  c = ~c;
  while (n--)
    c = t[(c ^ *p++) & 0xff] ^ (c >> 8);
  return ~c;
}
void be32(std::vector<uint8_t> &v, uint32_t x) {
  for (int s = 24; s >= 0; s -= 8)
    v.push_back(static_cast<uint8_t>(x >> s));
}
void chunk(FILE *f, const char *type, const std::vector<uint8_t> &data) {
  std::vector<uint8_t> b;
  be32(b, static_cast<uint32_t>(data.size()));
  b.insert(b.end(), type, type + 4);
  b.insert(b.end(), data.begin(), data.end());
  be32(b, crc32(b.data() + 4, b.size() - 4));
  std::fwrite(b.data(), 1, b.size(), f);
}
} // namespace

bool Canvas::save_png(const std::string &path) const {
  std::vector<uint8_t> raw; // filter byte 0 + RGB per row
  raw.reserve(static_cast<size_t>(_h) * (1 + 3 * _w));
  for (int y = 0; y < _h; y++) {
    raw.push_back(0);
    for (int x = 0; x < _w; x++) {
      const Px p = row(y)[x];
      raw.push_back(static_cast<uint8_t>((p >> 11) * 255 / 31));
      raw.push_back(static_cast<uint8_t>(((p >> 5) & 63) * 255 / 63));
      raw.push_back(static_cast<uint8_t>((p & 31) * 255 / 31));
    }
  }
  std::vector<uint8_t> z = {0x78, 0x01};
  uint32_t a = 1, b = 0;
  for (uint8_t c : raw) {
    a = (a + c) % 65521;
    b = (b + a) % 65521;
  }
  for (size_t off = 0; off < raw.size(); off += 65535) { // (raw is never empty: h >= 1)
    const size_t n = std::min<size_t>(65535, raw.size() - off);
    z.push_back(off + n >= raw.size() ? 1 : 0);
    z.push_back(static_cast<uint8_t>(n));
    z.push_back(static_cast<uint8_t>(n >> 8));
    z.push_back(static_cast<uint8_t>(~n));
    z.push_back(static_cast<uint8_t>(~n >> 8));
    z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
  }
  be32(z, (b << 16) | a);
  std::vector<uint8_t> ihdr;
  be32(ihdr, static_cast<uint32_t>(_w));
  be32(ihdr, static_cast<uint32_t>(_h));
  ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0}); // 8-bit RGB
  FILE *f = std::fopen(path.c_str(), "wb");
  if (!f)
    return false;
  static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  std::fwrite(sig, 1, 8, f);
  chunk(f, "IHDR", ihdr);
  chunk(f, "IDAT", z);
  chunk(f, "IEND", {});
  return std::fclose(f) == 0;
}

Framebuffer::~Framebuffer() {
  if (_mem)
    munmap(_mem, _len);
}

bool Framebuffer::open(const std::string &dev, std::string &err) {
  const int fd = ::open(dev.c_str(), O_RDWR | O_CLOEXEC);
  if (fd < 0) {
    err = dev + ": " + std::strerror(errno);
    return false;
  }
  fb_var_screeninfo v{};
  fb_fix_screeninfo f{};
  void *m = MAP_FAILED;
  if (ioctl(fd, FBIOGET_VSCREENINFO, &v) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &f) < 0) {
    err = dev + ": not a framebuffer";
  } else if (v.bits_per_pixel != 16) {
    err = dev + ": " + std::to_string(v.bits_per_pixel) + " bpp (16 needed)";
  } else {
    _len = static_cast<size_t>(f.line_length) * v.yres_virtual;
    m = mmap(nullptr, _len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (m == MAP_FAILED)
      err = dev + ": mmap: " + std::strerror(errno);
  }
  ::close(fd); // (the mapping stays)
  if (m == MAP_FAILED)
    return false;
  _mem = static_cast<uint8_t *>(m);
  _w = static_cast<int>(v.xres);
  _h = static_cast<int>(v.yres);
  _stride = static_cast<int>(f.line_length);
  _shown.assign(static_cast<size_t>(_w) * _h, 0);
  _saved.assign(_mem, _mem + _len);
  std::memset(_mem, 0, _len); // the screen now matches _shown
  return true;
}

void Framebuffer::show(const Canvas &c) {
  if (!_mem)
    return;
  const int w = std::min(_w, c.w()), h = std::min(_h, c.h());
  const size_t bytes = static_cast<size_t>(w) * sizeof(Px);
  for (int y = 0; y < h; y++) {
    Px *shown = &_shown[static_cast<size_t>(y) * _w];
    if (std::memcmp(shown, c.row(y), bytes) != 0) {
      std::memcpy(shown, c.row(y), bytes);
      std::memcpy(_mem + static_cast<size_t>(y) * _stride, c.row(y), bytes);
    }
  }
}

} // namespace pocket
