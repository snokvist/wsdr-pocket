// SPDX-License-Identifier: GPL-2.0-only
// The node page: while the wsdr-node service runs on this board (its adapters lent to a wsdr-studio
// fleet), the app shows the node instead of opening the radio: its hub, its adapters, and pairing.
//
//   y 0-15     header: "Fleet node", the link state (joined, looking for its hub, not paired)
//   y 21-60    hub, adapters
//   y 78-152   pairing: what Enter does; looking; the code (large) to check in the studio, the time left;
//              the outcome; why it has not joined. Tab: use the radio here instead (Enter stops the node)
//   y 158-169  keys (Esc cancels pairing, and does not count toward Esc Esc exit then)
#pragma once

#include "node_api.h"
#include "plot.h"

namespace pocket {

class NodePage : public Page {
public:

  bool key(const KeyEvent &e) override;
  void update() override;
  void draw(Canvas &c) override; // (Enter in the radio panel is main's: it stops the node, opens the radio)

private:
  NodeApi _api;
  NodeState _st;
  bool _radio = false; // Tab: use the radio instead?
  std::chrono::steady_clock::time_point _asked{}; // Enter: pairing asked for
};

} // namespace pocket
