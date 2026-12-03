// Browser stand-in for the ESP32 Preferences (NVS) store.
//
// Held in memory for the life of the page and never written anywhere: the
// browser build keeps nothing in cookies or browser storage. A reload is a
// fresh device, so the best night and the settings start over.
#pragma once

#include <stdint.h>

#include <map>
#include <string>

class Preferences {
 public:
  bool begin(const char* ns, bool readOnly = false) {
    ns_ = ns ? ns : "";
    // A namespace nobody wrote to does not exist, as on the board, so the
    // rename carry-over in app.cpp finds nothing to carry.
    return !readOnly || store().count(ns_) != 0;
  }
  void end() {}

  uint32_t getUInt(const char* k, uint32_t d = 0) { return (uint32_t)get(k, d); }
  int32_t  getInt(const char* k, int32_t d = 0)   { return (int32_t)get(k, d); }
  bool     getBool(const char* k, bool d = false) { return get(k, d ? 1 : 0) != 0; }

  size_t putUInt(const char* k, uint32_t v) { put(k, v); return 4; }
  size_t putInt(const char* k, int32_t v)   { put(k, v); return 4; }
  size_t putBool(const char* k, bool v)     { put(k, v ? 1 : 0); return 1; }

 private:
  using Ns = std::map<std::string, int64_t>;
  static std::map<std::string, Ns>& store() {
    static std::map<std::string, Ns> s;
    return s;
  }
  int64_t get(const char* k, int64_t d) {
    auto n = store().find(ns_);
    if (n == store().end()) return d;
    auto v = n->second.find(k);
    return v == n->second.end() ? d : v->second;
  }
  void put(const char* k, int64_t v) { store()[ns_][k] = v; }

  std::string ns_;
};
