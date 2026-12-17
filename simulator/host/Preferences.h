#pragma once
// No persistent settings on the host. Each render starts with firmware defaults.
struct Preferences {
  bool begin(const char*, bool) { return false; }
  void putInt(const char*, int) {}
  int getInt(const char*, int fallback) { return fallback; }
  void end() {}
};
