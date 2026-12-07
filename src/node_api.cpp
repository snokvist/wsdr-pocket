// SPDX-License-Identifier: GPL-2.0-only
#include "node_api.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace pocket {

// ------------------------------------------------------------------------------------------- JSON

const JVal &JVal::operator[](const std::string &k) const {
  static const JVal none;
  const auto it = o.find(k);
  return t == T::Obj && it != o.end() ? it->second : none;
}
std::string JVal::str(const std::string &k) const {
  const JVal &v = (*this)[k];
  return v.t == T::Str ? v.s : std::string();
}
bool JVal::flag(const std::string &k) const {
  const JVal &v = (*this)[k];
  return v.t == T::Bool && v.b;
}

namespace {

struct Parser {
  const std::string &s;
  size_t i = 0;
  int depth = 0;
  void ws() {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t'))
      i++;
  }
  bool lit(const char *w) {
    const size_t n = std::strlen(w);
    if (s.compare(i, n, w) != 0)
      return false;
    i += n;
    return true;
  }
  bool string(std::string &out) {
    if (i >= s.size() || s[i] != '"')
      return false;
    for (i++; i < s.size(); i++) {
      char c = s[i];
      if (c == '"') {
        i++;
        return true;
      }
      if (c == '\\') {
        if (++i >= s.size())
          return false;
        c = s[i];
        if (c == 'u') { // (\uXXXX: ASCII kept, the rest shown as '?': the screen's font is ASCII)
          if (i + 4 >= s.size())
            return false;
          const long u = std::strtol(s.substr(i + 1, 4).c_str(), nullptr, 16);
          out += u >= 32 && u < 127 ? static_cast<char>(u) : '?';
          i += 4;
          continue;
        }
        out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' || c == 'b' || c == 'f' ? ' ' : c;
      } else {
        out += c;
      }
    }
    return false;
  }
  bool value(JVal &v) {
    if (++depth > 16)
      return false;
    ws();
    bool ok = false;
    if (i >= s.size()) {
    } else if (s[i] == '{') {
      v.t = JVal::T::Obj;
      i++;
      ws();
      if (i < s.size() && s[i] == '}')
        ok = (i++, true);
      while (!ok && i < s.size()) {
        std::string k;
        ws();
        if (!string(k))
          break;
        ws();
        if (i >= s.size() || s[i++] != ':' || !value(v.o[k]))
          break;
        ws();
        if (i < s.size() && s[i] == ',') {
          i++;
          continue;
        }
        if (i < s.size() && s[i] == '}')
          ok = (i++, true);
        break;
      }
    } else if (s[i] == '[') {
      v.t = JVal::T::Arr;
      i++;
      ws();
      if (i < s.size() && s[i] == ']')
        ok = (i++, true);
      while (!ok && i < s.size()) {
        v.a.emplace_back();
        if (!value(v.a.back()))
          break;
        ws();
        if (i < s.size() && s[i] == ',') {
          i++;
          continue;
        }
        if (i < s.size() && s[i] == ']')
          ok = (i++, true);
        break;
      }
    } else if (s[i] == '"') {
      v.t = JVal::T::Str;
      ok = string(v.s);
    } else if (lit("true")) {
      v.t = JVal::T::Bool, v.b = ok = true;
    } else if (lit("false")) {
      v.t = JVal::T::Bool, ok = true;
    } else if (lit("null")) {
      ok = true;
    } else {
      char *end = nullptr;
      v.n = std::strtod(s.c_str() + i, &end);
      ok = end != s.c_str() + i;
      if (ok)
        v.t = JVal::T::Num, i = static_cast<size_t>(end - s.c_str());
    }
    depth--;
    return ok;
  }
};

constexpr int kFirstPort = 8073, kPorts = 10; // (the service takes the next free one when 8073 is taken)
const char *kPairToken = "/run/wsdr-node/pair-token";

// One HTTP/1.0 request to 127.0.0.1:port (the server closes after it); the body, status in status
// (0: no answer).
std::string http(int port, const char *method, const std::string &target, int &status) {
  status = 0;
  const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    return {};
  const timeval tv{0, 300000}; // (loopback: the connect and the send are instant or refused)
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(800); // (the whole answer)
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(static_cast<uint16_t>(port));
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  std::string resp;
  if (::connect(fd, reinterpret_cast<sockaddr *>(&a), sizeof a) == 0) {
    const std::string req = std::string(method) + " " + target + " HTTP/1.0\r\nHost: 127.0.0.1:" + std::to_string(port) +
                            "\r\nContent-Length: 0\r\n\r\n";
    if (::send(fd, req.data(), req.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(req.size())) {
      char b[4096];
      for (ssize_t n = 1; n > 0 && resp.size() < 65536;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
        pollfd p{fd, POLLIN, 0};
        if (left <= 0 || ::poll(&p, 1, static_cast<int>(left)) <= 0)
          break;
        if ((n = ::recv(fd, b, sizeof b, 0)) > 0)
          resp.append(b, static_cast<size_t>(n));
      }
    }
  }
  ::close(fd);
  if (resp.rfind("HTTP/1.", 0) != 0 || resp.size() < 12)
    return {};
  status = std::atoi(resp.c_str() + 9);
  const auto body = resp.find("\r\n\r\n");
  return body == std::string::npos ? std::string() : resp.substr(body + 4);
}

bool is_node(const std::string &body, JVal &j) { return parse_json(body, j) && j.t == JVal::T::Obj && !j.str("node").empty(); }

} // namespace

bool parse_json(const std::string &text, JVal &out) {
  Parser p{text};
  out = JVal();
  return p.value(out);
}

// ------------------------------------------------------------------------------------------ the API

int NodeApi::find() {
  for (int p = kFirstPort; p < kFirstPort + kPorts; p++) {
    int st;
    JVal j;
    if (const std::string b = http(p, "GET", "/api/node", st); st == 200 && is_node(b, j))
      return p;
  }
  return 0;
}

// The first line a command prints
static std::string first_line(const char *cmd) {
  std::string out;
  if (FILE *p = ::popen(cmd, "r")) {
    char b[64] = {};
    if (std::fgets(b, sizeof b, p))
      out = b;
    ::pclose(p);
  }
  return out.substr(0, out.find('\n'));
}

bool NodeApi::installed() {
  const std::string st = first_line("systemctl show -p ActiveState --value wsdr-node 2>/dev/null");
  if (st == "active" || st == "activating" || st == "deactivating" || st == "reloading") // (restarting: activating)
    return true;
  if (::access("/etc/systemd/system/multi-user.target.wants/wsdr-node.service", F_OK) == 0) { // (enabled)
    const std::string sys = first_line("systemctl is-system-running 2>/dev/null");
    if (sys == "initializing" || sys == "starting")
      return true; // (booting: it starts soon)
  }
  return find() != 0; // (one started by hand)
}

bool NodeApi::exists() { return first_line("systemctl show -p LoadState --value wsdr-node 2>/dev/null") == "loaded"; }

std::string NodeApi::set_service(bool on) {
  const std::string cmd = std::string("sudo -n /usr/bin/systemctl ") + (on ? "enable" : "disable") +
                          " --now wsdr-node </dev/null 2>&1";
  std::string out;
  if (FILE *p = ::popen(cmd.c_str(), "r")) {
    for (char b[256]; std::fgets(b, sizeof b, p);)
      out += b;
    if (::pclose(p) == 0)
      return "";
  }
  if (out.find("password is required") != std::string::npos)
    return "No sudo rule for it: run install.sh again";
  const std::string first = out.substr(0, out.find('\n'));
  return (std::string("Can't ") + (on ? "start" : "stop") + " the node" + (first.empty() ? "" : ": " + first)).substr(0, 50);
}

NodeApi::NodeApi() : _t([this] { run(); }) {}

NodeApi::~NodeApi() {
  _stop = true;
  _t.join();
}

NodeState NodeApi::state() const {
  std::lock_guard<std::mutex> l(_m);
  return _st;
}

std::string NodeApi::post(const std::string &path, const std::string &what) {
  const std::string cant = "Can't " + what + ": ";
  std::ifstream f(kPairToken);
  std::string token;
  if (!f)
    return cant + (errno == EACCES ? "no access to the pair token. Add this user to plugdev."
                                   : "the node has no pair token. Update wsdr-node, or see its log (wsdr-node logs).");
  if (!std::getline(f, token) || token.empty())
    return cant + "the node's pair token is empty. See its log (wsdr-node logs).";
  int st;
  const std::string b = http(_port, "POST", path + "?t=" + token, st);
  if (st / 100 == 2 || (st == 409 && path.ends_with("/cancel"))) // (a cancel when it has just ended: done)
    return {};
  JVal j;
  return st == 0 ? "The node does not answer." : cant + (parse_json(b, j) && !j.str("error").empty() ? j.str("error") : "refused (" + std::to_string(st) + ")");
}

void NodeApi::run() {
  while (!_stop) {
    std::string err;
    if (_pair.exchange(false))
      err = post("/api/node/pair", "pair");
    if (_cancel.exchange(false))
      err = post("/api/node/pair/cancel", "cancel");
    int st = 0;
    JVal j;
    bool ok = _port && is_node(http(_port, "GET", "/api/node", st), j) && st == 200;
    if (!ok && !_stop) // (not found yet, or it restarted on another port)
      if (const int p = find())
        _port = p, ok = is_node(http(p, "GET", "/api/node", st), j) && st == 200;
    NodeState s;
    s.reached = ok;
    if (ok) {
      const JVal &h = j["hub"], &pr = j["pairing"];
      s.node = j.str("node");
      s.paired = j.flag("paired");
      s.up = h.flag("up");
      s.hub_host = h.str("host");
      s.hub_name = h.str("name");
      s.hub_error = h.str("error");
      s.not_paired = h.flag("not_paired");
      for (const JVal &a : j["adapters"].a) {
        const std::string mac = a.str("mac");
        s.adapters.push_back(a.str("chip") + (mac.size() > 5 ? " .." + mac.substr(mac.size() - 5) : ""));
      }
      if (pr.t == JVal::T::Obj) {
        s.pairing = pr.str("state").empty() ? "idle" : pr.str("state");
        s.code = pr.str("code");
        s.pair_hub = pr.str("hub");
        s.pair_msg = pr.str("msg");
        if (pr["left"].t == JVal::T::Num)
          s.left = static_cast<int>(pr["left"].n);
      }
    }
    {
      std::lock_guard<std::mutex> l(_m);
      // (our error stays while the node's pairing state is what it was then, at most 10 s)
      const auto now = std::chrono::steady_clock::now();
      if (!err.empty())
        _err_state = s.pairing, _err_until = now + std::chrono::seconds(10);
      s.pair_error = !err.empty() ? err : s.pairing == _err_state && now < _err_until ? _st.pair_error : "";
      s.gen = _st.gen + 1;
      _st = s;
    }
    for (int k = 0; k < 5 && !_stop; k++) // (half a second)
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

} // namespace pocket
