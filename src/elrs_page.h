// SPDX-License-Identifier: GPL-2.0-only
// The ELRS page: an ExpressLRS 3.x radio at 50 Hz, heard by the board's own Wi-Fi chip (no adapter): its sticks, how much of it
// arrives, how strong. The receiver is a program of its own that needs root (elrs_rx.cpp, through packaging/elrs-rx.sh and
// sudo); it runs while the page shows, and the board has no Wi-Fi meanwhile.
//
//   y 0-15     header: "ExpressLRS", the state
//   y 22-142   the two sticks (mode 2), and beside them the link: quality, packets, level, channel
//   y 158-169  keys
// Without a phrase, or after P: a line to type it. It is kept in ~/.config/wsdr-pocket/elrs-phrase (mode 600).
#pragma once

#include <string>
#include <sys/types.h>
#include <vector>

#include "plot.h"

namespace pocket {

class ElrsPage : public Page {
public:
  explicit ElrsPage(std::string receiver); // the command, by its path; run with sudo -n
  ~ElrsPage() override;
  static bool installed(const std::string &receiver);
  void enter() override;
  void leave() override;
  bool key(const KeyEvent &e) override;
  void update() override;
  void draw(Canvas &c) override;
  std::string tidy(); // call it all the time, on other pages too: receivers that are ending. Returns what the user has to know, or ""

private:
  std::string _receiver, _phrase, _typed, _line, _state, _error;
  bool _typing = false;
  pid_t _pid = -1;
  struct Ending { // stopped, and still giving the Wi-Fi back
    pid_t pid;
    int out;
    std::string line;
  };
  std::vector<Ending> _ending;
  int _in = -1, _out = -1; // the receiver's
  int _ch[4] = {512, 512, 0, 512}, _switches = 0;
  bool _sticks = false;
  struct {
    int rate = 0, quality = 0, tlm = 0, gain = 0, channel = 0;
    unsigned long long read = 0, sent = 0;
    double ppm = 0, dbm = 0, cfo = 0;
  } _link;

  void start();
  void stop();
  void take(const std::string &line);
};

} // namespace pocket
