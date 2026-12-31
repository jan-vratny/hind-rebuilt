#pragma once
#include <vector>

namespace platform::joy {

// Whether a device has spoken yet, for learning the axes: untouched since it was plugged in, it
// gives made-up positions, and with its first report every axis jumps to where it really is (the
// toe brakes to a stop, when it was the rudder that moved). So the first change only says where
// the axes rest: true from then on, `rest` set to it.
inline bool spoken(bool before, std::vector<float>& rest, const std::vector<float>& now) {
  if (before || now == rest) return before;
  rest = now;
  return true;
}

}  // namespace platform::joy
