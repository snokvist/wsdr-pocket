// SPDX-License-Identifier: GPL-2.0-only
// The LCD while the app runs. The Cardputer Zero's launcher (M5CardputerZero-APPLaunch) draws to the
// same framebuffer and keeps the keyboard open without a grab, so a launched app shares the screen
// with it. The lease stops the launcher (SIGSTOP) and leaves a watchdog behind: when this process ends,
// for any reason, the watchdog writes back what the screen showed before and lets the launcher go on.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pocket {

class ScreenLease {
public:
  // mem/len: the mapped framebuffer; saved: its contents before the app drew (the same size).
  void take(uint8_t *mem, size_t len, const std::vector<uint8_t> &saved);
  int paused() const { return _paused; } // launcher processes stopped

private:
  int _paused = 0;
  int _pipe_w = -1; // held open for the app's lifetime: the watchdog acts when it closes
};

} // namespace pocket
