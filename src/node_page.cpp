// SPDX-License-Identifier: GPL-2.0-only
#include "node_page.h"

namespace pocket {

bool NodePage::key(const KeyEvent &e) {
  if (e.key != Key::Enter)
    return false;
  if (_st.pairing != "looking" && _st.pairing != "code") // (one at a time)
    _api.pair();
  return true;
}

void NodePage::update() {
  if (NodeState s = _api.state(); s.gen != _st.gen)
    _st = std::move(s);
}

void NodePage::draw(Canvas &c) {
  c.clear(kBg);
  c.fill(0, 0, kScreenW, kHeadH, kPanel);
  c.text(4, 0, "Fleet node", kText, Font::Big);
  const NodeState &s = _st;
  const std::string link = !s.reached ? "waiting for the node" : !s.paired ? "not paired" : s.up ? "joined" : "looking for its hub";
  c.text(kScreenW - 4 - Canvas::text_w(link), 2, link, !s.reached ? kErr : s.up ? kOk : kWarn);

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
      c.text(64, y, s.up ? "none plugged in" : "none open (lent while joined)", kDim);
    for (size_t i = 0; i < s.adapters.size() && i < 3; i++, y += 13)
      c.text(64, y, s.adapters[i] + "  lent", kText);
  }

  y = 82;
  draw_box(c, 2, y - 4, kScreenW - 4, 74);
  const int x = 8, w = kScreenW - 16, end = y + 68;
  std::string keys = "Enter pair  Esc Esc exit";
  if (!s.reached) {
    draw_wrapped(c, x, y, w, "Waiting for the wsdr-node service (it may be starting). See wsdr-node status.", kWarn, end);
  } else if (s.pairing == "looking") {
    y = draw_wrapped(c, x, y, w, "Looking for a hub that is pairing...", kText, end);
    draw_wrapped(c, x, y + 2, w, "In the studio: Fleet > Add a node.", kDim, end);
  } else if (s.pairing == "code" && s.code.size() == 6) {
    c.text(x, y, "Code from " + s.pair_hub.substr(0, 38), kDim);
    c.text_scaled(x + 20, y + 15, s.code.substr(0, 3) + " " + s.code.substr(3), kHold, 3);
    keys = "Pair in the studio if the codes match";
  } else {
    if (!s.pair_error.empty())
      y = draw_wrapped(c, x, y, w, s.pair_error, kWarn, end);
    else if (s.pairing == "paired")
      y = draw_wrapped(c, x, y, w, "Paired with " + s.pair_hub + ".", kOk, end);
    else if (s.pairing == "refused")
      y = draw_wrapped(c, x, y, w, s.pair_hub + " refused pairing.", kWarn, end);
    else if (s.pairing == "failed")
      y = draw_wrapped(c, x, y, w, "Pairing failed: " + s.pair_msg, kWarn, end);
    y = draw_wrapped(c, x, y + 2, w, s.paired ? "Enter: pair with another hub" : "Enter: start pairing", kText, end);
    draw_wrapped(c, x, y, w, "First, in the studio: Fleet > Add a node.", kDim, end);
  }
  c.text(4, kScreenH - 12, keys, kDim);
  toast.draw(c, 60);
}

} // namespace pocket
