// SPDX-License-Identifier: GPL-2.0-only
// The local wsdr-node service (wsdr-studio's backend as a fleet node, docs/NODE.md there), seen through
// its HTTP API on 127.0.0.1: GET /api/node for its state, POST /api/node/pair to start pairing with a hub,
// POST /api/node/pair/cancel to stop.
// Starting pairing needs the node's pair token (/run/wsdr-node/pair-token, readable by plugdev).
//
// A thread polls the state twice a second and sends a pairing request; the page reads the latest copy.
#pragma once

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace pocket {

// A JSON value (the API's answers are small): enough to read what the node says.
struct JVal {
  enum class T { Null, Bool, Num, Str, Arr, Obj } t = T::Null;
  bool b = false;
  double n = 0;
  std::string s;
  std::vector<JVal> a;
  std::map<std::string, JVal> o;
  const JVal &operator[](const std::string &k) const; // (a missing key: Null)
  std::string str(const std::string &k) const;        // (not a string: "")
  bool flag(const std::string &k) const;              // (not a bool: false)
};
bool parse_json(const std::string &text, JVal &out);

struct NodeState {
  bool reached = false;  // the service answered
  bool paired = false, up = false;
  bool not_paired = false; // its hub said it does not know this node
  std::string node, hub_host, hub_name, hub_error; // hub_error: why it has not joined
  std::vector<std::string> adapters; // "RTL8822C …22:9b"
  std::string pairing = "idle";      // idle, looking, code, paired, refused, failed, cancelled
  std::string code, pair_hub, pair_msg;
  int left = -1;                     // (code) seconds left to answer in the studio
  std::string pair_error;            // why our last request did not start pairing
  unsigned gen = 0;                  // counts the polls (the page copies a new one only)
};

class NodeApi {
public:
  NodeApi();
  ~NodeApi();
  // Does the wsdr-node service hold this board's adapters: running, starting or restarting (or, while
  // systemd boots, enabled)? The app shows the node then, never the radio.
  static bool installed();
  static int find(); // the port of the node service answering here, or 0
  static bool exists(); // is wsdr-node installed here (running or not)? installed(): does it hold the adapters
  // Node mode on or off for good: systemctl enable/disable --now wsdr-node, through the sudo rule
  // install.sh adds (those two commands only). Waits until the service has started or stopped.
  // "" once done, else why not (one short line).
  static std::string set_service(bool on);
  NodeState state() const;
  void pair() { _pair = true; }     // start pairing (by the hubs' beacons): the poll thread asks
  void cancel() { _cancel = true; } // stop pairing

private:
  void run();
  // a POST with the pair token: "" once done, else why not (what: "pair", "cancel")
  std::string post(const std::string &path, const std::string &what);

  mutable std::mutex _m;
  NodeState _st;
  std::atomic<int> _port{0}; // the service's (8073, or the next free one it took); 0: not found yet
  std::string _err_state;    // (poll thread) the node's pairing state when our last error came
  std::chrono::steady_clock::time_point _err_until{};
  std::atomic<bool> _stop{false}, _pair{false}, _cancel{false};
  std::thread _t;
};

} // namespace pocket
