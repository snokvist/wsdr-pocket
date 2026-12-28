// SPDX-License-Identifier: GPL-2.0-only
// Key input: the Cardputer Zero's TCA8418 keyboard (evdev, grabbed so the launcher behind us does not
// see the keys), plus an optional FIFO of key names for driving the app remotely (tests, SSH).
//
// The keyboard driver does the Fn and Sym layers itself: Fn+Z/X/C/F arrive as KEY_LEFT/DOWN/RIGHT/UP.
// The app treats the plain letters the same way, so the arrows work with or without Fn.
#pragma once

#include <string>
#include <vector>

namespace pocket {

enum class Key {
  None, Left, Right, Up, Down, // tune / gain
  Span, Agc, Peak, Band, Help, Page, Node, Elrs, Enter, Back, Shot, Quit
};

struct KeyEvent {
  Key key = Key::None;
  bool shift = false; // Shift held (coarse steps)
  char ch = 0;        // what it types, for a page that takes text ('\b': backspace); 0: nothing
  bool repeat = false; // the key is being held
};

class Input {
public:
  ~Input();
  // kbd: an evdev path, or "auto" (the device named tca8418*), or "" (none). fifo: a path to create
  // and read key names from ("left", "S", "shift+right", ...; "type:abc" types), or "".
  // err: what failed (the keyboard and the FIFO are independent; either may work without the other).
  void open(const std::string &kbd, const std::string &fifo, std::string &err);
  std::vector<KeyEvent> poll(); // non-blocking; key presses and autorepeats since the last call

private:
  int _fd = -1, _fifo = -1;
  std::string _fifo_path, _line;
  bool _shift = false;
};

} // namespace pocket
