// SPDX-License-Identifier: GPL-2.0-only
#include "elrs_page.h"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace pocket {
namespace {
constexpr size_t kLongest = 128; // of a phrase
constexpr char kNoWifi[] = "The Wi-Fi did not come back: restart the board";

std::string phrase_file() {
  const char *home = std::getenv("HOME");
  return std::string(home ? home : "/tmp") + "/.config/wsdr-pocket/elrs-phrase";
}

std::string save_phrase(const std::string &s) { // what failed, or ""
  const std::string f = phrase_file(), dir = f.substr(0, f.rfind('/'));
  ::mkdir(dir.substr(0, dir.rfind('/')).c_str(), 0755);
  ::mkdir(dir.c_str(), 0700);
  const int fd = ::open(f.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  const std::string l = s + "\n";
  const bool ok = fd >= 0 && ::fchmod(fd, 0600) == 0 && ::write(fd, l.data(), l.size()) == static_cast<ssize_t>(l.size());
  const std::string why = ok ? "" : std::strerror(errno);
  if (fd >= 0)
    ::close(fd);
  return why;
}
} // namespace

bool ElrsPage::installed(const std::string &receiver) { return ::access(receiver.c_str(), X_OK) == 0; }

ElrsPage::ElrsPage(std::string receiver) : _receiver(std::move(receiver)) {
  std::getline(std::ifstream(phrase_file()), _phrase);
}
ElrsPage::~ElrsPage() {
  stop();
  for (const Ending &e : _ending)
    ::close(e.out);
}

void ElrsPage::enter() {
  _typing = _phrase.empty(), _typed.clear();
  if (!_typing)
    start();
}
void ElrsPage::leave() { stop(); }

void ElrsPage::start() {
  stop();
  _state = "starting", _error.clear(), _line.clear(), _sticks = false, _link = {};
  int in[2], out[2];
  if (::pipe2(in, O_CLOEXEC) != 0)
    return void(_error = std::strerror(errno));
  if (::pipe2(out, O_CLOEXEC) != 0) {
    ::close(in[0]), ::close(in[1]);
    return void(_error = std::strerror(errno));
  }
  _pid = ::fork();
  if (_pid == 0) {
    ::dup2(in[0], 0), ::dup2(out[1], 1), ::dup2(out[1], 2);
    std::signal(SIGPIPE, SIG_DFL);
    ::execlp("sudo", "sudo", "-n", _receiver.c_str(), static_cast<char *>(nullptr));
    ::_exit(127);
  }
  ::close(in[0]), ::close(out[1]);
  _in = in[1], _out = out[0];
  ::fcntl(_out, F_SETFL, O_NONBLOCK);
  const std::string l = _phrase + "\n"; // (over the pipe: arguments are for everybody to see)
  if (_pid < 0 || ::write(_in, l.data(), l.size()) < 0)
    _error = std::strerror(errno);
}

// The end of its input ends it, and its script then brings the Wi-Fi back: about 5 s, which nobody has to wait for
void ElrsPage::stop() {
  if (_in >= 0)
    ::close(_in);
  if (_pid > 0)
    _ending.push_back({_pid, _out, {}});
  else if (_out >= 0)
    ::close(_out);
  _in = _out = -1, _pid = -1, _state.clear();
}

std::string ElrsPage::tidy() {
  std::string say;
  std::erase_if(_ending, [&](Ending &e) {
    const bool ended = ::waitpid(e.pid, nullptr, WNOHANG) != 0;
    char b[1024];
    for (ssize_t n; (n = ::read(e.out, b, sizeof b)) > 0;)
      e.line.append(b, static_cast<size_t>(n));
    for (size_t nl; (nl = e.line.find('\n')) != std::string::npos; e.line.erase(0, nl + 1))
      if (e.line.rfind("wifi ", 0) == 0)
        say = kNoWifi;
    if (ended)
      ::close(e.out);
    return ended;
  });
  return say;
}

void ElrsPage::take(const std::string &l) {
  if (l.rfind("state ", 0) == 0) {
    _state = l.substr(6), _error.clear();
  } else if (l.rfind("error ", 0) == 0) {
    _error = l.substr(6);
  } else if (l.rfind("wifi ", 0) == 0) { // (the last line: what went wrong before it stays)
    _error += (_error.empty() ? "" : ". ") + std::string(kNoWifi);
  } else if (l.rfind("sticks ", 0) == 0) {
    _sticks = std::sscanf(l.c_str(), "sticks %d %d %d %d %d", &_ch[0], &_ch[1], &_ch[2], &_ch[3], &_switches) == 5;
  } else if (l.rfind("link ", 0) == 0) {
    std::sscanf(l.c_str(), "link %d %d %llu %llu %d %lf %d %lf %lf %d", &_link.rate, &_link.quality, &_link.read, &_link.sent, &_link.tlm, &_link.ppm, &_link.gain, &_link.dbm,
                &_link.cfo, &_link.channel);
  } else if (!l.empty() && _state == "starting") {
    _error = l; // (sudo's own words, or the script's)
  }
}

void ElrsPage::update() {
  if (_out < 0)
    return;
  char b[1024];
  ssize_t n;
  while ((n = ::read(_out, b, sizeof b)) > 0)
    _line.append(b, static_cast<size_t>(n));
  for (size_t nl; (nl = _line.find('\n')) != std::string::npos; _line.erase(0, nl + 1))
    take(_line.substr(0, nl));
  if (n == 0) { // it has ended
    const std::string e = _error.empty() ? "the receiver ended" : _error;
    stop();
    _error = e;
  }
}

bool ElrsPage::key(const KeyEvent &e) {
  if (_typing) {
    if (e.ch == '\b') {
      if (!_typed.empty())
        _typed.pop_back();
    } else if (e.key == Key::Enter && e.ch != ' ') {
      if (_typed.empty())
        return true;
      _phrase = _typed, _typed.clear(), _typing = false;
      if (const std::string w = save_phrase(_phrase); !w.empty())
        toast.show("the phrase is not kept: " + w, 4000);
      start();
    } else if (e.ch >= ' ') {
      if (e.repeat) // (the E that opened the page, still held)
        return true;
      if (_typed.size() < kLongest)
        _typed += e.ch;
      else
        toast.show("no phrase longer than this");
    } else if (e.key == Key::Back && !_phrase.empty()) {
      _typing = false;
    } else if (e.key == Key::Back || e.key == Key::Page || e.key == Key::Shot) {
      return false;
    }
    return true;
  }
  if (e.key == Key::Peak) {
    _typing = true, _typed.clear();
    return true;
  }
  if (e.key == Key::Enter) {
    if (_out < 0 || !_error.empty()) // (with an error it may still be trying: a new one then)
      start();
    return true;
  }
  return false;
}

void ElrsPage::draw(Canvas &c) {
  c.clear(kBg);
  c.fill(0, 0, kScreenW, kHeadH, kPanel);
  c.text(4, 0, "ExpressLRS", kText, Font::Big);
  const bool locked = _state == "locked";
  const std::string st = _typing ? "" : !_error.empty() ? "stopped" : _state;
  c.text(kScreenW - 4 - Canvas::text_w(st), 2, st, !_error.empty() ? kErr : locked ? kOk : kWarn);
  std::string keys = "P phrase  Tab back  Esc Esc exit";
  if (_typing) {
    draw_box(c, 8, 34, kScreenW - 16, 88);
    c.text(16, 42, "Binding phrase of the radio", kText);
    std::string shown = _typed + "_"; // (its end, when it is longer than the box)
    while (Canvas::text_w(shown, Font::Big) > kScreenW - 32)
      shown.erase(0, 1);
    c.text(16, 62, shown, kHold, Font::Big);
    draw_wrapped(c, 16, 88, kScreenW - 32, "As it was set in the ExpressLRS configurator. Capitals count.", kDim, 120);
    keys = _phrase.empty() ? "Enter use it  Tab back" : "Enter use it  Esc keep the old one";
  } else if (!_error.empty()) {
    draw_box(c, 8, 34, kScreenW - 16, 88);
    draw_wrapped(c, 16, 42, kScreenW - 32, _error, kText, 118);
    keys = "Enter again  P phrase  Tab back";
  } else if (!locked) {
    draw_box(c, 8, 34, kScreenW - 16, 88);
    const int y = draw_wrapped(c, 16, 42, kScreenW - 32, _state == "starting" ? "Turning the board's Wi-Fi chip into a receiver..." : "Listening for the radio...", kText, 118);
    draw_wrapped(c, 16, y + 4, kScreenW - 32, _state == "starting" ? "The board has no Wi-Fi until this page is left." : "ExpressLRS 3.x, 2.4 GHz, 50 Hz. Take the battery out of anything bound to it.", kDim, 118);
  } else {
    // mode 2: the left stick is yaw (4) and throttle (3), the right one roll (1) and pitch (2)
    const auto stick = [&](int x, int h, int v, const char *name) {
      constexpr int kSize = 92, kTop = 24;
      c.frame(x, kTop, kSize, kSize, kGrid);
      c.hline(x + 1, kTop + kSize / 2, kSize - 2, kGrid), c.vline(x + kSize / 2, kTop + 1, kSize - 2, kGrid);
      const auto at = [](int ch) { return std::clamp(ch, 0, 1023) * (kSize - 9) / 1023; };
      if (_sticks)
        c.fill(x + 1 + at(_ch[h]), kTop + kSize - 8 - at(_ch[v]), 7, 7, kTrace);
      c.text(x, kTop + kSize + 3, name, kDim);
      char b[32];
      std::snprintf(b, sizeof b, "%4d %4d", _ch[h], _ch[v]);
      c.text(x, kTop + kSize + 15, b, _sticks ? kText : kDim);
    };
    stick(6, 3, 2, "yaw thr");
    stick(106, 0, 1, "roll pitch");
    const int x = 208;
    int y = 24;
    char b[48];
    std::snprintf(b, sizeof b, "%d%%", _link.quality);
    c.text_scaled(x, y, b, _link.quality >= 90 ? kOk : _link.quality >= 60 ? kWarn : kErr, 2);
    y += 36;
    const auto row = [&](const char *name, const char *v) { c.text(x, y, name, kDim), c.text(x + 44, y, v, kText), y += 13; };
    std::snprintf(b, sizeof b, "%d Hz", _link.rate), row("rate", b);
    std::snprintf(b, sizeof b, "~%.0f dBm", _link.dbm), row("level", b);
    std::snprintf(b, sizeof b, "%.1f", 2400.4 + _link.channel), row("MHz", b);
    std::snprintf(b, sizeof b, "%llu", _link.sent - _link.read), row("lost", b);
    std::snprintf(b, sizeof b, "of %llu", _link.sent), row("", b);
    if (_link.tlm)
      std::snprintf(b, sizeof b, "1:%d", _link.tlm), row("telem.", b);
  }
  c.text(4, kScreenH - 12, keys, kDim);
  toast.draw(c, 60);
}

} // namespace pocket
