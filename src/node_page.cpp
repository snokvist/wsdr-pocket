// SPDX-License-Identifier: GPL-2.0-only
#include "node_page.h"

#include <cstdio>

namespace pocket {

bool NodePage::key(const KeyEvent &e) {
  // (just asked: the node's state comes with the next poll; Esc cancels meanwhile too)
  const bool pairing = _st.pairing == "looking" || _st.pairing == "code" ||
                       std::chrono::steady_clock::now() - _asked < std::chrono::seconds(2);
  if (e.key == Key::Enter) {
    if (_radio) { // (main's: it stops the node and opens the radio)
      _radio = false;
      return false;
    }
    if (!pairing) // (one at a time)
      _api.pair(), _asked = std::chrono::steady_clock::now();
    return true;
  }
  if (e.key == Key::Back && (pairing || _radio)) { // (not toward Esc Esc exit)
    _radio ? void(_radio = false) : _api.cancel(); // (the help first: the code stays)
    return true;
  }
  if (e.key == Key::Page) {
    _radio = !_radio;
    return true;
  }
  return false;
}

namespace {
// The node's own words for a failure, or ours where its advice does not fit a board with no address entry
std::string failure(const std::string &msg) {
  if (msg.rfind("no hub is pairing", 0) == 0)
    return "No hub is pairing. Studio: Fleet > Add a node, then Enter. Another network: over SSH, sudo wsdr-node pair "
           "ADDR (the studio shows it).";
  return "Pairing failed: " + msg;
}
} // namespace

void NodePage::update() {
  if (NodeState s = _api.state(); s.gen != _st.gen)
    _st = std::move(s);
}

void NodePage::draw(Canvas &c) {
  c.clear(kBg);
  c.fill(0, 0, kScreenW, kHeadH, kPanel);
  c.text(4, 0, "Fleet node", kText, Font::Big);
  const NodeState &s = _st;
  const std::string link = !s.reached ? "waiting for the node" : !s.paired ? "not paired" : s.up ? "joined"
                           : s.not_paired ? "its hub does not know it" : "looking for its hub";
  c.text(kScreenW - 4 - Canvas::text_w(link), 2, link, s.up ? kOk : kWarn);

  int y = 21;
  if (s.reached) {
    c.text(4, y, "Hub", kDim);
    if (!s.paired)
      c.text(64, y, "none", kDim);
    else
      c.text(64, y, (s.hub_name.size() ? s.hub_name + (s.hub_host.size() ? " (" + s.hub_host + ")" : "")
                     : s.hub_host.size() ? s.hub_host : "by its beacon").substr(0, 42), kText);
    y += 13;
    c.text(4, y, "Adapters", kDim);
    if (s.adapters.empty())
      c.text(64, y, s.up ? "none (see wsdr-node logs)" : "none open (lent while joined)", kDim);
    for (size_t i = 0; i < s.adapters.size() && i < 3; i++, y += 13)
      c.text(64, y, s.adapters[i] + "  lent", kText);
  }

  y = 82;
  draw_box(c, 2, y - 4, kScreenW - 4, 74);
  const int x = 8, w = kScreenW - 16, end = y + 68;
  std::string keys = "Enter pair  Tab radio  Esc Esc exit";
  if (_radio) {
    y = draw_wrapped(c, x, y, w, "Use the radio here? The node stops and gives its adapters back; it leaves the fleet "
                                 "and stays off, also after a reboot.", kText, end);
    draw_wrapped(c, x, y + 2, w, "Node mode again: N twice on the radio's pages.", kDim, end);
    keys = "Enter stop the node  Tab or Esc back";
  } else if (!s.reached) {
    draw_wrapped(c, x, y, w, "Waiting for the wsdr-node service (it may be starting). See wsdr-node status.", kWarn, end);
  } else if (s.pairing == "looking") {
    y = draw_wrapped(c, x, y, w, "Looking for a hub that is pairing...", kText, end);
    draw_wrapped(c, x, y + 2, w, "In the studio: Fleet > Add a node.", kDim, end);
    keys = "Esc cancel";
  } else if (s.pairing == "code" && s.code.size() == 6) {
    c.text(x, y, "Code from " + s.pair_hub.substr(0, 38), kDim);
    c.text_scaled(x + 20, y + 15, s.code.substr(0, 3) + " " + s.code.substr(3), kHold, 3);
    if (char t[24]; s.left >= 0 && std::snprintf(t, sizeof t, "%d:%02d left", s.left / 60, s.left % 60) > 0)
      c.text(x, y + 52, t, kDim);
    keys = "Pair in the studio if the codes match  Esc cancel";
  } else {
    if (!s.pair_error.empty())
      y = draw_wrapped(c, x, y, w, s.pair_error, kWarn, end);
    else if (s.pairing == "paired")
      y = draw_wrapped(c, x, y, w, "Paired with " + s.pair_hub + ".", kOk, end);
    else if (s.pairing == "refused")
      y = draw_wrapped(c, x, y, w, s.pair_hub + " refused pairing.", kWarn, end);
    else if (s.pairing == "failed")
      y = draw_wrapped(c, x, y, w, failure(s.pair_msg), kWarn, end);
    else if (s.pairing == "cancelled")
      y = draw_wrapped(c, x, y, w, "Pairing cancelled.", kDim, end);
    else if (s.paired && !s.up && s.not_paired)
      y = draw_wrapped(c, x, y, w, "Its hub does not know this node (forgotten there, or its studio was reset): pair again.", kWarn, end);
    else if (s.paired && !s.up && !s.hub_error.empty())
      y = draw_wrapped(c, x, y, w, "Not joined: " + s.hub_error, kDim, end);
    y = draw_wrapped(c, x, y + 2, w, s.paired && !s.not_paired ? "Enter: pair with another hub" : "Enter: start pairing", kText, end);
    if (s.pairing != "failed") // (its message says it)
      draw_wrapped(c, x, y, w, "First, in the studio: Fleet > Add a node.", kDim, end);
  }
  c.text(4, kScreenH - 12, keys, kDim);
  toast.draw(c, 60);
}

} // namespace pocket
