// SPDX-License-Identifier: GPL-2.0-only
#include "lease.h"

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <string>

namespace pocket {

namespace {
// Processes (other than us) running the launcher.
std::vector<pid_t> launcher_pids() {
  std::vector<pid_t> v;
  DIR *d = opendir("/proc");
  if (!d)
    return v;
  while (const dirent *e = readdir(d)) {
    const pid_t pid = static_cast<pid_t>(std::atoi(e->d_name));
    if (pid <= 0 || pid == getpid())
      continue;
    char exe[512];
    const ssize_t n = readlink(("/proc/" + std::string(e->d_name) + "/exe").c_str(), exe, sizeof exe - 1);
    if (n <= 0)
      continue;
    exe[n] = 0;
    const char *base = std::strrchr(exe, '/');
    if (std::strcmp(base ? base + 1 : exe, "M5CardputerZero-APPLaunch") == 0)
      v.push_back(pid);
  }
  closedir(d);
  return v;
}
} // namespace

void ScreenLease::take(uint8_t *mem, size_t len, const std::vector<uint8_t> &saved) {
  int p[2];
  if (!mem || saved.size() != len || pipe2(p, O_CLOEXEC) != 0)
    return;
  const std::vector<pid_t> pids = launcher_pids();
  const pid_t child = fork();
  if (child < 0) {
    close(p[0]);
    close(p[1]);
    return;
  }
  if (child == 0) { // the watchdog: its own session, so Ctrl-C or a group kill of the app spares it
    setsid();
    prctl(PR_SET_NAME, "pocket-lease"); // (not "wsdr-pocket": `pkill wsdr-pocket` must leave it alone)
    for (int s : {SIGINT, SIGTERM, SIGHUP, SIGQUIT})
      signal(s, SIG_IGN);
    close(p[1]);
    char c;
    while (read(p[0], &c, 1) != 0) {
    } // EOF: the app has ended (all its copies of the write end are closed)
    std::memcpy(mem, saved.data(), len); // (the mapping is shared: this is the screen)
    for (pid_t pid : pids)
      kill(pid, SIGCONT);
    _exit(0);
  }
  close(p[0]);
  _pipe_w = p[1];
  for (pid_t pid : pids)
    _paused += kill(pid, SIGSTOP) == 0;
}

} // namespace pocket
