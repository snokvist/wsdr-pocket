// SPDX-License-Identifier: GPL-2.0-only
// wsdr-pocket: a Wi-Fi adapter as a pocket spectrum receiver on the M5Stack Cardputer Zero.
//
//   wsdr-pocket [--pid 0xb812] [--freq 5180e6] [--fb /dev/fb_lcd|none] [--kbd auto|PATH|none]
//               [--keys FIFO] [--shots DIR] [--max-cont-msps 2.5] [--elrs-rx PATH]
//
// --keys FIFO: key names written to the FIFO act as key presses (left, shift+right, s, g, shot, q...).
// --max-cont-msps: the fastest continuous rate offered (default: the adapter's own limit). The
// Cardputer Zero's launcher passes 2.5: its USB carries 2.5 MS/s but not 5 (measured, README).
// While the wsdr-node service runs here (the adapters lent to a wsdr-studio fleet), the app shows the
// node instead (node_page.h): its hub, adapters and pairing; also while the service is (re)starting, so the
// app never takes its adapters. --radio opens the radio anyway (stop the service first: wsdr-node).
// The app switches between the two itself (NodeApi::set_service; README).
// E, on any page: the ELRS page (elrs_page.h), which needs no adapter. --elrs-rx: its receiver, where it is not installed.
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "elrs_page.h"
#include "fb.h"
#include "input.h"
#include "lease.h"
#include "radio.h"
#include "map_page.h"
#include "node_page.h"
#include "spectrum_page.h"

using namespace pocket;

namespace {

volatile std::sig_atomic_t g_stop = 0;

// The radio and its two pages (not made while the node service holds the adapters)
struct RadioPages {
  Radio radio;
  SpectrumPage spectrum;
  MapPage map;
  RadioPages(uint16_t pid, const wsdr::RxSettings &set, double max_cont)
      : radio(pid, set, 1024), spectrum(radio, set, max_cont), map(radio, max_cont) {} // (pid 0: find the adapter, again after an unplug)
};

std::string shot_name(const std::string &dir) {
  char b[64];
  const std::time_t t = std::time(nullptr);
  std::strftime(b, sizeof b, "/wsdr-pocket-%Y%m%d-%H%M%S.png", std::localtime(&t));
  return dir + b;
}

} // namespace

int main(int argc, char **argv) {
  uint16_t pid = 0;
  std::string fbdev = "/dev/fb_lcd", kbd = "auto", fifo, shots;
  double max_cont = 80;
  bool radio_only = false;
  std::string elrs_rx = "/usr/local/lib/wsdr-pocket/elrs-rx.sh";
  wsdr::RxSettings set;
  set.freq = 5180e6;
  set.rate_sel = 5;
  for (int i = 1; i < argc; i++) {
    const std::string k = argv[i];
    const char *v = i + 1 < argc ? argv[i + 1] : "";
    if (k == "--pid") pid = static_cast<uint16_t>(std::strtoul(v, nullptr, 0)), i++;
    else if (k == "--freq") set.freq = std::strtod(v, nullptr), i++;
    else if (k == "--fb") fbdev = v, i++;
    else if (k == "--kbd") kbd = v, i++;
    else if (k == "--keys") fifo = v, i++;
    else if (k == "--shots") shots = v, i++;
    else if (k == "--max-cont-msps") max_cont = std::strtod(v, nullptr), i++;
    else if (k == "--elrs-rx") elrs_rx = v, i++;
    else if (k == "--radio") radio_only = true;
    else {
      std::fprintf(stderr, "usage: wsdr-pocket [--pid 0xb812] [--freq HZ] [--fb DEV|none] [--kbd auto|PATH|none]\n"
                           "                   [--keys FIFO] [--shots DIR] [--max-cont-msps N] [--radio]\n"
                           "                   [--elrs-rx PATH]\n");
      return 2;
    }
  }
  if (shots.empty()) {
    const char *home = std::getenv("HOME");
    shots = home ? home : "/tmp";
  }
  std::signal(SIGINT, [](int) { g_stop = 1; });
  std::signal(SIGTERM, [](int) { g_stop = 1; });
  std::signal(SIGPIPE, SIG_IGN); // (the ELRS page writes to a program that may have ended)

  Canvas canvas(kScreenW, kScreenH);
  Framebuffer fb;
  std::string err;
  ScreenLease lease;
  if (fbdev != "none" && !fb.open(fbdev, err))
    std::fprintf(stderr, "wsdr-pocket: %s (drawing off-screen)\n", err.c_str());
  else if (fbdev != "none")
    lease.take(fb.mem(), fb.len(), fb.saved()); // (the launcher pauses; the screen comes back at exit)
  Input in;
  err.clear();
  in.open(kbd == "none" ? "" : kbd, fifo, err);
  if (!err.empty())
    std::fprintf(stderr, "wsdr-pocket: %s\n", err.c_str());

  // the node service holds the adapters: show it (the radio is not opened at all)
  std::unique_ptr<NodePage> node = !radio_only && NodeApi::installed() ? std::make_unique<NodePage>() : nullptr;
  std::unique_ptr<RadioPages> rp;
  Page *page = node.get();
  ElrsPage elrs(elrs_rx);
  Page *under = nullptr; // the page E was pressed on
  const auto open_radio = [&] { // (it opens the adapter itself)
    rp = std::make_unique<RadioPages>(pid, set, max_cont);
    page = &rp->spectrum;
  };
  if (!node)
    open_radio();

  // node mode off or on: systemctl takes a few seconds, so say so on the screen first
  const auto busy = [&](const std::string &msg) {
    page->toast.show(msg);
    page->draw(canvas);
    fb.show(canvas);
  };
  const auto to_radio = [&] {
    busy("Stopping the node...");
    if (const std::string e = NodeApi::set_service(false); !e.empty())
      return node->toast.show(e, 5000);
    node.reset();
    open_radio();
  };
  const auto to_node = [&] {
    busy("Starting the node...");
    page->leave();
    rp.reset(); // (the adapter closed first: the node takes it)
    if (const std::string e = NodeApi::set_service(true); !e.empty()) {
      open_radio();
      return page->toast.show(e, 5000);
    }
    node = std::make_unique<NodePage>();
    page = node.get();
  };

  const auto frame = std::chrono::milliseconds(40); // 25 fps
  auto next = std::chrono::steady_clock::now();
  auto esc_at = next - std::chrono::hours(1), node_at = esc_at;
  // a key pressed twice within 1.5 s: the first press shows what the second one does
  const auto twice = [&](std::chrono::steady_clock::time_point &at, const char *msg) {
    const auto now = std::chrono::steady_clock::now();
    const bool again = now - at < std::chrono::milliseconds(1500);
    at = now;
    if (!again)
      page->toast.show(msg, 1500);
    return again;
  };
  bool quit = false;
  while (!g_stop && !quit) {
    for (const KeyEvent &e : in.poll()) {
      if (page->key(e))
        continue;
      if (e.key == Key::Elrs && e.repeat)
        continue; // (held: the page would come and go)
      if (under && (e.key == Key::Page || e.key == Key::Elrs)) {
        page->leave();
        page = std::exchange(under, nullptr);
        if (rp)
          rp->radio.pause(false);
        page->enter();
        continue;
      }
      if (e.key == Key::Elrs) {
        if (!ElrsPage::installed(elrs_rx)) {
          page->toast.show("the ELRS receiver is not installed (README)");
          continue;
        }
        page->leave();
        if (rp)
          rp->radio.pause(true); // the CPU is the ELRS receiver's
        under = std::exchange(page, &elrs);
        page->enter();
        continue;
      }
      if (e.key == Key::Enter && node && !under) { // (the node page's "use the radio here?" panel)
        to_radio();
        break; // (the keys after it were meant for the old page)
      } else if (e.key == Key::Node && rp && !under && NodeApi::exists()) {
        if (twice(node_at, "N again: fleet node mode (lends the adapter)")) {
          to_node();
          break;
        }
      } else if (e.key == Key::Shot) {
        const std::string p = shot_name(shots);
        page->toast.show(canvas.save_png(p) ? "saved " + p.substr(p.rfind('/') + 1) : "screenshot failed");
      } else if (e.key == Key::Page && rp) {
        if (page == &rp->map && rp->map.cursor() > 0)
          rp->spectrum.tune(rp->map.cursor());
        page->leave();
        page = page == &rp->map ? static_cast<Page *>(&rp->spectrum) : &rp->map;
        page->enter();
      } else if (e.key == Key::Back) {
        quit = twice(esc_at, "Esc again to exit");
      } else if (e.key == Key::Quit) {
        quit = true;
      }
    }
    if (const std::string s = elrs.tidy(); !s.empty())
      page->toast.show(s, 8000);
    page->update();
    page->draw(canvas);
    fb.show(canvas);
    next += frame;
    std::this_thread::sleep_until(next);
    if (std::chrono::steady_clock::now() > next + frame * 5)
      next = std::chrono::steady_clock::now(); // fell behind (e.g. suspended): don't race to catch up
  }
  return 0; // (the lease's watchdog puts the launcher's screen back)
}
