// SPDX-License-Identifier: GPL-2.0-only
// The adapter and its spectrum: wsdr::Receiver (wifi-sdr) feeding studio::Spectrum (from wsdr-studio).
//
// Threads:
// - A supervisor finds the adapter (sysfs), opens it (~5 s) and starts the stream. It retries while
//   no adapter is there, and reopens one whose stream ended (Lost / Error: unplugged, USB trouble).
// - The Receiver's sink runs on the libusb event thread. It only copies each bank into a free buffer
//   of a small pool, or counts it as dropped.
// - A DSP thread turns banks into spectrum rows, which the UI thread takes.
// UI calls never reach the Receiver while the supervisor opens or closes it (they see "not open").
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

#include "dsp.h"
#include "receiver.h"

namespace pocket {

// A spectrum row with the metadata of the bank it ended in (centre, shift, cfg, sweep step...).
struct Line {
  studio::Row row;
  wsdr::BankMeta meta;
};

class Radio {
public:
  // pid 0: find the adapter (and find it again after it was unplugged).
  Radio(uint16_t pid, const wsdr::RxSettings &initial, int fft);
  ~Radio();

  bool opened() const { return _opened; }
  unsigned opens() const { return _opens; } // successful opens so far (a reopen may find another adapter)
  std::string open_error() const; // why it is not open ("" while opening or open)
  wsdr::RxCaps caps() const;      // valid once opened
  void set(const wsdr::RxSettings &s); // while closed: what the next open uses
  // Step through hardware centres (wsdr::Receiver::sweep); an empty list stops. Lost on a reopen.
  void sweep(const std::vector<double> &centres, double dwell_s, double gap_s);
  wsdr::RxSettings settings() const; // the open stream's, else the ones the next open uses
  wsdr::RxStatus status() const;
  void pause(bool on); // the adapter closed (within half a second) until it is wanted again: then it takes its 5 s to open

  std::vector<Line> take_lines(); // path A rows since the last call (at most kMaxLines)

private:
  struct Bank {
    std::vector<uint8_t> data;
    size_t bytes = 0;
    wsdr::BankMeta meta;
  };
  static constexpr size_t kPool = 64; // 4 MiB: ~210 ms of banks at 2.5 MS/s (305 banks/s)
  static constexpr size_t kMaxLines = 64;

  void supervise();
  void sink(const uint8_t *bank, size_t bytes, const wsdr::BankMeta &m);
  void dsp_loop(int fft);
  bool wait_quit(int ms); // true once quitting

  const uint16_t _pid;
  wsdr::Receiver _rx;
  mutable std::shared_mutex _rx_m; // exclusive: open/close; shared: UI calls on an open _rx
  std::atomic<bool> _opened{false}, _paused{false};
  std::atomic<unsigned> _opens{0};
  wsdr::RxSettings _next;          // what the next open uses (guarded by _rx_m)
  wsdr::RxCaps _caps;              // (guarded by _rx_m)

  std::thread _sup, _dsp;
  bool _quit = false;              // (guarded by _m)
  mutable std::mutex _m;           // _quit, _free, _full, _err, _lines
  std::condition_variable _cv;     // banks for the DSP thread, and quitting
  std::condition_variable _sup_cv; // quitting, for the supervisor's waits
  std::vector<Bank *> _free;
  std::deque<Bank *> _full;
  std::vector<Bank> _pool;
  std::string _err;
  std::deque<Line> _lines;
};

} // namespace pocket
