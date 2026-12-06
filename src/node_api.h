// SPDX-License-Identifier: GPL-2.0-only
// The local wsdr-node service (wsdr-studio's backend as a fleet node, docs/NODE.md there), seen through
// its HTTP API on 127.0.0.1: GET /api/node for its state, POST /api/node/pair to start pairing with a hub.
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
  std::string node, hub_host, hub_name;
  std::vector<std::string> adapters; // "RTL8822C …22:9b"
  std::string pairing = "idle";      // idle, looking, code, paired, refused, failed
  std::string code, pair_hub, pair_msg;
  std::string pair_error;            // why our last request did not start pairing
  unsigned gen = 0;                  // counts the polls (the page copies a new one only)
};

class NodeApi {
public:
  NodeApi();
  ~NodeApi();
  // Is the wsdr-node service set to run here (enabled)? Its adapters are its own then: the app shows the
  // node, not the radio, even while the service is starting or restarting.
  static bool installed();
  static int find(); // the port of the node service answering here, or 0
  NodeState state() const;
  void pair() { _pair = true; } // start pairing (by the hubs' beacons): the poll thread asks

private:
  void run();
  std::string start_pairing(); // "" once started, else why not

  mutable std::mutex _m;
  NodeState _st;
  std::atomic<int> _port{0}; // the service's (8073, or the next free one it took); 0: not found yet
  std::string _err_state;    // (poll thread) the node's pairing state when our last error came
  std::chrono::steady_clock::time_point _err_until{};
  std::atomic<bool> _stop{false}, _pair{false};
  std::thread _t;
};

} // namespace pocket
