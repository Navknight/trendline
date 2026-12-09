#include "trendline/event_log.hpp"

#include <cstdio>

namespace trendline {

std::string Event::get(const std::string& key) const {
  for (const auto& [k, v] : fields)
    if (k == key) return v;
  return "";
}

static std::string escape(const std::string& s) {
  std::string o;
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          o += buf;
        } else {
          o += static_cast<char>(c);
        }
    }
  }
  return o;
}

std::string JsonlFileLogger::to_json(const Event& e) {
  std::string s = "{\"time\":" + std::to_string(e.time) + ",\"kind\":\"" + escape(e.kind) + "\"";
  for (const auto& [k, v] : e.fields) s += ",\"" + escape(k) + "\":\"" + escape(v) + "\"";
  return s + "}";
}

void JsonlFileLogger::append(const Event& e) {
  out_ << to_json(e) << '\n';
  out_.flush();
}

}  // namespace trendline
