// SPDX-License-Identifier: GPL-2.0-only
#include "radio.h"

#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>

#include "logger.h"

namespace pocket {

namespace {
uint16_t read_hex(const std::string &path) {
  std::ifstream f(path);
  std::string s;
  return f >> s ? static_cast<uint16_t>(std::strtoul(s.c_str(), nullptr, 16)) : 0;
}

// The first supported adapter on the USB bus (sysfs), as the Realtek pid wifi-sdr opens (an OEM
// board's alias resolved by wifi-sdr's own table, session.h); 0 if none.
uint16_t find_adapter() {
  DIR *d = opendir("/sys/bus/usb/devices");
  if (!d)
    return 0;
  uint16_t hit = 0;
  while (dirent *e = readdir(d)) {
    if (e->d_name[0] == '.' || std::strchr(e->d_name, ':')) // interfaces ("1-1.2:1.0") have no ids
      continue;
    const std::string dev = std::string("/sys/bus/usb/devices/") + e->d_name;
    const uint16_t p = wsdr::realtek_pid(read_hex(dev + "/idVendor"), read_hex(dev + "/idProduct"));
    if (p == wsdr::kPid8812bu || wsdr::jaguar3_pid(p)) {
      hit = p;
      break;
    }
  }
  closedir(d);
  return hit;
}
} // namespace

Radio::Radio(uint16_t pid, const wsdr::RxSettings &initial, int fft)
    : _pid(pid), _rx(std::make_shared<Logger>()), _next(initial), _pool(kPool) {
  for (Bank &b : _pool) {
    b.data.resize(0x10000); // one LA bank (Stream8822b::kBankBytes)
    _free.push_back(&b);
  }
  _dsp = std::thread([this, fft] { dsp_loop(fft); });
  _sup = std::thread([this] { supervise(); });
}

Radio::~Radio() {
  {
    std::lock_guard<std::mutex> l(_m);
    _quit = true;
  }
  _cv.notify_all();
  _sup_cv.notify_all();
  _sup.join();
  {
    std::unique_lock<std::shared_mutex> l(_rx_m);
    _opened = false;
    _rx.close(); // stops the stream: no sink calls after this
  }
  _dsp.join();
}

bool Radio::wait_quit(int ms) {
  std::unique_lock<std::mutex> l(_m);
  return _sup_cv.wait_for(l, std::chrono::milliseconds(ms), [this] { return _quit; });
}

void Radio::supervise() {
  while (!wait_quit(0)) {
    if (_paused) {
      if (_opened) {
        std::unique_lock<std::shared_mutex> l(_rx_m);
        _next = _rx.settings();
        _opened = false;
        _rx.close();
      }
      wait_quit(200);
      continue;
    }
    if (!_opened) {
      const uint16_t pid = _pid ? _pid : find_adapter();
      if (!pid) {
        {
          std::lock_guard<std::mutex> l(_m);
          _err = "no Wi-Fi adapter found: plug an RTL8812BU, CU or EU into the USB-A port";
        }
        wait_quit(2000);
        continue;
      }
      wsdr::RxSettings s;
      {
        std::shared_lock<std::shared_mutex> l(_rx_m);
        s = _next;
      }
      try {
        _rx.open(pid, s); // (_opened is false: no UI call touches _rx meanwhile)
        _rx.start([this](const uint8_t *b, size_t n, const wsdr::BankMeta &m) { sink(b, n, m); });
        std::unique_lock<std::shared_mutex> l(_rx_m);
        _caps = _rx.caps();
        _opened = true;
        _opens++;
        std::lock_guard<std::mutex> l2(_m);
        _err.clear();
      } catch (const std::exception &e) {
        _rx.close();
        {
          std::lock_guard<std::mutex> l(_m);
          _err = e.what();
        }
        wait_quit(3000);
      }
      continue;
    }
    const wsdr::RxStatus st = _rx.status();
    if (!st.running && (st.state == wsdr::RxState::Lost || st.state == wsdr::RxState::Error)) {
      // the worker has ended: reopen with the same settings (the adapter may be gone: then retry)
      std::unique_lock<std::shared_mutex> l(_rx_m);
      _next = _rx.settings();
      _opened = false;
      _rx.close();
      continue;
    }
    wait_quit(500);
  }
}

void Radio::pause(bool on) { _paused = on; }

std::string Radio::open_error() const {
  std::lock_guard<std::mutex> l(_m);
  return _err;
}

wsdr::RxCaps Radio::caps() const {
  std::shared_lock<std::shared_mutex> l(_rx_m);
  return _caps;
}

void Radio::set(const wsdr::RxSettings &s) {
  {
    std::shared_lock<std::shared_mutex> l(_rx_m);
    if (_opened) {
      _rx.set(s);
      return;
    }
  }
  std::unique_lock<std::shared_mutex> l(_rx_m); // closed: the next open uses it
  if (!_opened)
    _next = s;
  else
    _rx.set(s);
}

void Radio::sweep(const std::vector<double> &centres, double dwell_s, double gap_s) {
  std::shared_lock<std::shared_mutex> l(_rx_m);
  if (_opened)
    _rx.sweep(centres, dwell_s, gap_s);
}

wsdr::RxSettings Radio::settings() const {
  std::shared_lock<std::shared_mutex> l(_rx_m);
  return _opened ? _rx.settings() : _next;
}

wsdr::RxStatus Radio::status() const {
  std::shared_lock<std::shared_mutex> l(_rx_m);
  return _opened ? _rx.status() : wsdr::RxStatus{};
}

void Radio::sink(const uint8_t *bank, size_t bytes, const wsdr::BankMeta &m) {
  Bank *b = nullptr;
  {
    std::lock_guard<std::mutex> l(_m);
    if (_free.empty())
      return; // the DSP thread is behind: drop the bank
    b = _free.back();
    _free.pop_back();
  }
  b->bytes = std::min(bytes, b->data.size());
  std::memcpy(b->data.data(), bank, b->bytes);
  b->meta = m;
  {
    std::lock_guard<std::mutex> l(_m);
    _full.push_back(b);
  }
  _cv.notify_one();
}

void Radio::dsp_loop(int fft) {
  studio::Spectrum sp;
  studio::DspConfig c;
  c.fft = fft;
  c.rows_per_s = 20;
  c.paths = 1; // path A
  sp.configure(c);
  for (;;) {
    Bank *b = nullptr;
    {
      std::unique_lock<std::mutex> l(_m);
      _cv.wait(l, [this] { return _quit || !_full.empty(); });
      if (_quit)
        return;
      b = _full.front();
      _full.pop_front();
    }
    std::vector<Line> lines;
    sp.process(b->data.data(), b->bytes, b->meta, [&](const studio::Row &r) { lines.push_back({r, b->meta}); });
    std::lock_guard<std::mutex> l(_m);
    _free.push_back(b);
    for (auto &x : lines) {
      _lines.push_back(std::move(x));
      if (_lines.size() > kMaxLines)
        _lines.pop_front();
    }
  }
}

std::vector<Line> Radio::take_lines() {
  std::lock_guard<std::mutex> l(_m);
  std::vector<Line> out(std::make_move_iterator(_lines.begin()), std::make_move_iterator(_lines.end()));
  _lines.clear();
  return out;
}

} // namespace pocket
