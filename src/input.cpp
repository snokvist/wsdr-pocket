// SPDX-License-Identifier: GPL-2.0-only
#include "input.h"

#include <cctype>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace pocket {

namespace {
std::string find_by_name(const char *want) {
  DIR *d = opendir("/dev/input");
  if (!d)
    return {};
  std::string hit;
  while (dirent *e = readdir(d)) {
    if (std::strncmp(e->d_name, "event", 5) != 0)
      continue;
    const std::string p = std::string("/dev/input/") + e->d_name;
    const int fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
      continue;
    char name[128] = {0};
    ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
    ::close(fd);
    if (std::strstr(name, want)) {
      hit = p;
      break;
    }
  }
  closedir(d);
  return hit;
}

Key map(int code) {
  switch (code) {
  case KEY_LEFT: case KEY_Z: return Key::Left; // the Zero's arrows are Fn+Z/X/C/F
  case KEY_RIGHT: case KEY_C: return Key::Right;
  case KEY_UP: case KEY_F: return Key::Up;
  case KEY_DOWN: case KEY_X: return Key::Down;
  case KEY_S: return Key::Span;
  case KEY_G: case KEY_A: return Key::Agc;
  case KEY_P: return Key::Peak;
  case KEY_B: return Key::Band;
  case KEY_H: case KEY_HELP: return Key::Help;
  case KEY_TAB: return Key::Page;
  case KEY_N: return Key::Node;
  case KEY_E: return Key::Elrs;
  case KEY_ENTER: case KEY_SPACE: return Key::Enter;
  case KEY_ESC: case KEY_BACKSPACE: return Key::Back;
  case KEY_F12: return Key::Shot; // Fn+P
  case KEY_Q: return Key::Quit;
  default: return Key::None;
  }
}

char typed(int code, bool shift) { // a US keyboard's
  static const char *const rows[] = {"1234567890-=", "!@#$%^&*()_+", "qwertyuiop[]", "QWERTYUIOP{}", "asdfghjkl;'`", "ASDFGHJKL:\"~", "\\zxcvbnm,./", "|ZXCVBNM<>?"};
  const auto in = [&](int first, int last, int row) { return code >= first && code <= last ? rows[row + shift][code - first] : '\0'; };
  if (code == KEY_SPACE || code == KEY_BACKSPACE)
    return code == KEY_SPACE ? ' ' : '\b';
  for (const char c : {in(KEY_1, KEY_EQUAL, 0), in(KEY_Q, KEY_RIGHTBRACE, 2), in(KEY_A, KEY_GRAVE, 4), in(KEY_BACKSLASH, KEY_SLASH, 6)})
    if (c)
      return c;
  return 0;
}

Key map_name(const std::string &n0, bool &shift) {
  std::string n;
  for (char c : n0)
    n += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  shift = false;
  if (n.rfind("shift+", 0) == 0) {
    shift = true;
    n = n.substr(6);
  }
  static const struct {
    const char *name;
    Key key;
  } names[] = {{"left", Key::Left}, {"right", Key::Right}, {"up", Key::Up},       {"down", Key::Down},
               {"s", Key::Span},    {"g", Key::Agc},     {"p", Key::Peak},      {"b", Key::Band},
               {"h", Key::Help},    {"tab", Key::Page},  {"n", Key::Node}, {"e", Key::Elrs},      {"enter", Key::Enter},
               {"esc", Key::Back},  {"shot", Key::Shot}, {"q", Key::Quit}};
  for (const auto &e : names)
    if (n == e.name)
      return e.key;
  return Key::None;
}

} // namespace

Input::~Input() {
  if (_fd >= 0) {
    ioctl(_fd, EVIOCGRAB, 0);
    ::close(_fd);
  }
  if (_fifo >= 0) {
    ::close(_fifo);
    unlink(_fifo_path.c_str());
  }
}

void Input::open(const std::string &kbd, const std::string &fifo, std::string &err) {
  if (!kbd.empty()) {
    const std::string dev = kbd == "auto" ? find_by_name("tca8418") : kbd;
    if (dev.empty()) {
      err = "no tca8418 keyboard under /dev/input";
    } else {
      _fd = ::open(dev.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
      if (_fd < 0)
        err = dev + ": " + std::strerror(errno);
      else
        ioctl(_fd, EVIOCGRAB, 1); // the launcher behind us must not act on our keys
    }
  }
  if (!fifo.empty()) {
    unlink(fifo.c_str());
    if (mkfifo(fifo.c_str(), 0600) == 0) {
      _fifo_path = fifo;
      // O_RDWR: the FIFO never reports EOF when a writer goes away
      _fifo = ::open(fifo.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    }
    if (_fifo < 0)
      err += (err.empty() ? "" : "; ") + fifo + ": " + std::strerror(errno);
  }
}

std::vector<KeyEvent> Input::poll() {
  std::vector<KeyEvent> out;
  if (_fd >= 0) {
    input_event ev[32];
    ssize_t n;
    while ((n = ::read(_fd, ev, sizeof ev)) > 0)
      for (ssize_t i = 0; i < n / static_cast<ssize_t>(sizeof ev[0]); i++) {
        if (ev[i].type != EV_KEY)
          continue;
        if (ev[i].code == KEY_LEFTSHIFT || ev[i].code == KEY_RIGHTSHIFT) {
          _shift = ev[i].value != 0;
          continue;
        }
        if (ev[i].value == 0) // release
          continue;
        const Key k = map(ev[i].code);
        const char ch = typed(ev[i].code, _shift);
        if (k != Key::None || ch)
          out.push_back({k, _shift, ch, ev[i].value == 2});
      }
  }
  if (_fifo >= 0) {
    char buf[256];
    ssize_t n;
    while ((n = ::read(_fifo, buf, sizeof buf)) > 0)
      _line.append(buf, static_cast<size_t>(n));
    size_t nl;
    while ((nl = _line.find_first_of("\n ")) != std::string::npos) {
      const std::string w = _line.substr(0, nl);
      _line.erase(0, nl + 1);
      if (w.rfind("type:", 0) == 0) {
        for (const char ch : w.substr(5))
          out.push_back({Key::None, false, ch});
        continue;
      }
      bool shift = false;
      const Key k = w.empty() ? Key::None : map_name(w, shift);
      if (k != Key::None)
        out.push_back({k, shift});
    }
  }
  return out;
}

} // namespace pocket
