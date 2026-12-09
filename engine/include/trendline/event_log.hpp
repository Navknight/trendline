#pragma once
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "trendline/types.hpp"

namespace trendline {

struct Event {
  Seconds time = 0;
  std::string kind;  // "decision", "override_requested", "cancel", ...
  std::vector<std::pair<std::string, std::string>> fields;

  std::string get(const std::string& key) const;
};

class IEventLog {
 public:
  virtual ~IEventLog() = default;
  virtual void append(const Event& e) = 0;
};

class InMemoryEventLog : public IEventLog {
 public:
  void append(const Event& e) override { events_.push_back(e); }
  const std::vector<Event>& events() const { return events_; }

 private:
  std::vector<Event> events_;
};

// One JSON object per line, flushed on every append (append-only audit trail).
class JsonlFileLogger : public IEventLog {
 public:
  explicit JsonlFileLogger(const std::string& path) : out_(path, std::ios::app) {}
  bool ok() const { return out_.is_open() && out_.good(); }
  void append(const Event& e) override;

  static std::string to_json(const Event& e);

 private:
  std::ofstream out_;
};

}  // namespace trendline
