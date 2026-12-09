#pragma once
// Durable event journal on SQLite (WAL mode, schema versioned via PRAGMA user_version).
//
// Thread-safety: all methods are safe to call from any thread (internal mutex).
//
// Conventions understood by summary_for_day():
//   kind "decision"           fields allowed=true|false, reason, symbol   (OrderPipeline)
//   kind "override_requested" fields reason, accepted=true|false          (OrderPipeline)
//   kind "pnl"                fields pnl=<day mtm>, optional peak=<day peak>
//                             (append one whenever the day P&L is sampled)
#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

#include "trendline/event_log.hpp"

struct sqlite3;

namespace trendline {

struct BlockRecord {
  Seconds time = 0;
  std::string symbol;
  std::string reason;
};

struct OverrideRecord {
  Seconds time = 0;
  std::string reason;
  bool accepted = false;
};

struct DaySummary {
  std::string date;        // IST date, YYYY-MM-DD
  Seconds day_start = 0;   // 00:00 IST as unix seconds
  int events = 0;
  int orders_allowed = 0;
  int orders_blocked = 0;
  std::vector<BlockRecord> blocks;
  std::vector<OverrideRecord> overrides;
  bool has_pnl = false;
  double peak_pnl = 0;     // highest P&L seen that day
  double close_pnl = 0;    // last P&L sample
  double giveback = 0;     // peak_pnl - close_pnl
};

class SqliteEventLog : public IEventLog {
 public:
  static constexpr int kSchemaVersion = 1;

  // path may be ":memory:". Check ok() after construction.
  explicit SqliteEventLog(const std::string& path);
  ~SqliteEventLog() override;
  SqliteEventLog(const SqliteEventLog&) = delete;
  SqliteEventLog& operator=(const SqliteEventLog&) = delete;

  bool ok() const;
  std::string error() const;  // last error, empty if none
  int schema_version() const;

  void append(const Event& e) override;  // no-op (records error()) if !ok()

  std::size_t count() const;
  // Events with from <= time < to, ordered by (time, insertion).
  std::vector<Event> events_between(Seconds from, Seconds to) const;
  std::vector<Event> events_of_kind(const std::string& kind, Seconds from, Seconds to) const;
  // All events of the IST calendar day containing `t`.
  std::vector<Event> events_for_day(Seconds t) const;
  DaySummary summary_for_day(Seconds t) const;

 private:
  void fail(const std::string& what) const;
  std::vector<Event> query(const std::string& kind, bool by_kind, Seconds from, Seconds to) const;

  mutable std::mutex mu_;
  sqlite3* db_ = nullptr;
  mutable std::string error_;
};

}  // namespace trendline
