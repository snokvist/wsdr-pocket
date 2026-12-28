// SPDX-License-Identifier: GPL-2.0-only
// The ELRS page's receiver (elrs_page.h), a program of its own because it needs root: packaging/elrs-rx.sh starts it once the
// board's Wi-Fi chip is in SDR mode, and gives the Wi-Fi back after it.
//   in:   the binding phrase, one line; the end of the input is the end of the program
//   out:  lines: "state searching|locked", "link RATE QUALITY READ SENT TLM CLOCK_PPM GAIN DBM CFO_KHZ CHANNEL" twice a second,
//         "sticks CH1 CH2 CH3 CH4 SWITCHES" at most 25 a second (0..1023 each; the packet's switch byte), "error TEXT"
// Receive only. The decoder and the hop follower are fpvNOW's.
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <deque>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>

#include "../external/fpvNOW/src/elrs_follow.h"
#include "cyw43.h"

namespace studio {
std::mutex &fftw_plan_mutex() { // (elrs.cpp asks for it)
  static std::mutex m;
  return m;
}
} // namespace studio

using namespace studio::elrs;

namespace {
std::atomic<bool> g_stop{false};

double now_s() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// Keeps the packets inside the 8 bits. Searching, it does not know how strong they will be: near, far and beside the board in
// turns, each for longer than the 3.2 s a 50 Hz link takes to come back to the sync channel.
class Gain {
public:
  static constexpr int kMost = 26, kNear = 14, kBeside = 6;
  int step = kNear;

  bool searching(double t) {
    if (_since < 0)
      _since = t;
    if (t - _since < 3.6)
      return false;
    _since = t, step = step == kNear ? kMost : step == kMost ? kBeside : kNear;
    return true;
  }
  bool slot(const Follower::Slot &s) {
    _since = -1;
    if (s.telemetry)
      return false;
    if (s.ok) {
      _missed = 0, _last = s.dbfs, _sum += s.dbfs;
      if (++_n < 8)
        return false;
      const float mean = _sum / static_cast<float>(_n);
      _n = 0, _sum = 0;
      return mean > -9 ? to(step - 2) : mean < -27 ? to(step + 2) : false;
    }
    if (++_missed < 10)
      return false;
    _missed = 0; // too strong, or too weak
    return to(_last > -14 ? step - 4 : step + 4);
  }

private:
  double _since = -1;
  int _n = 0, _missed = 0;
  float _sum = 0, _last = -20;
  bool to(int s) {
    s = std::max(2, std::min(s, kMost));
    const bool other = s != step;
    step = s;
    return other;
  }
};

// The chip's samples in order, taken by a thread that does nothing else (the chip holds 26 ms)
class Reader {
public:
  explicit Reader(wsdr::Cyw43Rx &rx) : _t([this, &rx] {
    const sched_param p{.sched_priority = 10}; // before everything else that wants a CPU
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);
    try {
      while (!_stop) {
        std::vector<int8_t> b(32768);
        b.resize(rx.read(b.data(), b.size()));
        std::lock_guard<std::mutex> l(_m);
        if (_held > 20000000) // (2 s)
          throw std::runtime_error("this CPU does not keep up");
        _held += b.size(), _q.push_back(std::move(b)), _cv.notify_one();
      }
    } catch (const std::exception &e) {
      std::lock_guard<std::mutex> l(_m);
      _error = e.what(), _cv.notify_one();
    }
  }) {}
  ~Reader() { _stop = true, _t.join(); }
  std::vector<int8_t> next() { // empty: nothing for 0.2 s
    std::unique_lock<std::mutex> l(_m);
    _cv.wait_for(l, std::chrono::milliseconds(200), [this] { return !_q.empty() || !_error.empty(); });
    if (_q.empty()) {
      if (!_error.empty())
        throw std::runtime_error(_error);
      return {};
    }
    std::vector<int8_t> b = std::move(_q.front());
    _q.pop_front(), _held -= b.size();
    return b;
  }

private:
  std::mutex _m;
  std::condition_variable _cv;
  std::deque<std::vector<int8_t>> _q;
  size_t _held = 0;
  std::string _error;
  std::atomic<bool> _stop{false};
  std::thread _t; // (last: it uses the others)
};

void receive(const Uid &uid, double &since) { // since: when the samples began to come
  wsdr::Cyw43Config c;
  c.centres_mhz.clear();
  for (int k = 0; k < kChannels; k++)
    c.centres_mhz.push_back(2400 + k); // (whole MHz: a channel's centre is 0.4 above)
  Gain gain;
  c.first = kSyncChannel, c.gain = gain.step;
  Follower link(uid, wsdr::Cyw43Rx::kFs, 0.4e6);
  wsdr::Cyw43Rx rx;
  rx.start(c);
  since = now_s();
  Reader reader(rx);
  std::puts("state searching");
  std::vector<std::complex<float>> x;
  std::vector<Follower::Slot> slots;
  std::vector<Follower::Hop> hops;
  double told = 0, stuck = 0;
  bool locked = false;
  Follower::Slot last;
  while (!g_stop) {
    const auto b = reader.next();
    x.resize(b.size() / 2);
    for (size_t i = 0; i < x.size(); i++)
      x[i] = {static_cast<float>(b[2 * i]) / 128, static_cast<float>(b[2 * i + 1]) / 128};
    slots.clear(), hops.clear();
    link.feed(x.data(), x.size(), slots, hops);
    for (const auto &h : hops) // (never more than the chip's queue holds: Follower::kMaxAhead)
      h.at ? void(rx.hop_at(h.at, h.channel)) : rx.hop_now(h.channel);
    const double t = now_s();
    const auto st = link.status();
    bool change = !st.locked && gain.searching(t);
    for (const auto &s : slots) {
      change |= gain.slot(s);
      if (!s.ok)
        continue;
      last = s;
      if (s.type == kSticks && t - stuck > 0.035)
        std::printf("sticks %d %d %d %d %d\n", s.sticks[0], s.sticks[1], s.sticks[2], s.sticks[3], s.bytes[6]), stuck = t;
    }
    if (change)
      rx.set_gain(gain.step);
    if (st.locked != locked)
      locked = st.locked, std::puts(locked ? "state locked" : "state searching"), told = 0;
    if (locked && t - told > 0.5) { // (dBm: from one access point's level as its own driver gave it; good to some 5 dB)
      std::printf("link %d %d %llu %llu %d %.1f %d %.0f %.1f %d\n", st.rate_hz, st.quality, static_cast<unsigned long long>(st.read), static_cast<unsigned long long>(st.sent),
                  st.tlm_ratio, st.clock_ppm, gain.step, static_cast<double>(last.dbfs) - 3 * (gain.step - 14) - 36, static_cast<double>(last.cfo_hz) / 1e3, last.channel);
      told = t;
    }
  }
  rx.stop(); // (the reader's last read ends by itself then)
}

// Is there still somebody at the other end of the input? (--wanted, for the script: the phrase stays in the pipe)
bool wanted() {
  pollfd p{0, POLLIN, 0};
  return ::poll(&p, 1, 0) < 0 || !(p.revents & (POLLHUP | POLLERR | POLLNVAL));
}
} // namespace

int main(int argc, char **argv) {
  if (argc > 1 && std::string(argv[1]) == "--wanted")
    return wanted() ? 0 : 1;
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  std::signal(SIGPIPE, SIG_IGN);
  for (const int s : {SIGTERM, SIGINT, SIGHUP})
    std::signal(s, [](int) { g_stop = true; });
  std::string phrase;
  if (!std::getline(std::cin, phrase) || phrase.empty())
    return std::puts("error no binding phrase"), 2;
  // From here on it ends by _exit(): exit() would wait for the lock on the input that the thread below holds while it reads
  std::thread([] { // the app is gone, or done with it
    for (std::string l; std::getline(std::cin, l);)
      ;
    g_stop = true;
    std::this_thread::sleep_for(std::chrono::seconds(3)); // (a start that does not succeed goes on for half a minute: not waited for)
    ::_exit(0);
  }).detach();
  int failed = 0;
  while (!g_stop) {
    double since = 0; // (a start alone can take 10 s to fail)
    try {
      receive(uid_of_phrase(phrase), since);
    } catch (const std::exception &e) {
      failed = since > 0 && now_s() - since > 10 ? 1 : failed + 1;
      std::printf("error %s\n", e.what());
      if (failed == 3)
        std::fflush(stdout), ::_exit(1);
      std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
  }
  std::fflush(stdout), ::_exit(0);
}
