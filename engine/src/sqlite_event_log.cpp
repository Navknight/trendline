#include "trendline/sqlite_event_log.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <boost/json.hpp>
#include <cstdlib>

#include "trendline/ist_time.hpp"

namespace trendline {
namespace json = boost::json;

namespace {

struct Stmt {
  sqlite3_stmt* s = nullptr;
  ~Stmt() { sqlite3_finalize(s); }
};

std::string encode_fields(const Event& e) {
  json::array a;
  for (const auto& [k, v] : e.fields) a.push_back(json::array{k, v});
  return json::serialize(a);
}

std::vector<std::pair<std::string, std::string>> decode_fields(const std::string& s) {
  std::vector<std::pair<std::string, std::string>> out;
  boost::system::error_code ec;
  json::value v = json::parse(s, ec);
  if (ec || !v.is_array()) return out;
  for (const auto& item : v.get_array()) {
    if (!item.is_array() || item.get_array().size() != 2) continue;
    const auto& p = item.get_array();
    if (p[0].is_string() && p[1].is_string())
      out.emplace_back(std::string(p[0].get_string()), std::string(p[1].get_string()));
  }
  return out;
}

bool parse_double(const std::string& s, double& out) {
  if (s.empty()) return false;
  char* end = nullptr;
  out = std::strtod(s.c_str(), &end);
  return end && *end == '\0';
}

}  // namespace

SqliteEventLog::SqliteEventLog(const std::string& path) {
  if (sqlite3_open_v2(path.c_str(), &db_,
                      SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                      nullptr) != SQLITE_OK) {
    fail("open");
    sqlite3_close(db_);
    db_ = nullptr;
    return;
  }
  sqlite3_busy_timeout(db_, 5000);
  char* err = nullptr;
  auto exec = [&](const char* sql) {
    if (sqlite3_exec(db_, sql, nullptr, nullptr, &err) != SQLITE_OK) {
      error_ = std::string("sqlite: ") + (err ? err : "error");
      sqlite3_free(err);
      err = nullptr;
      return false;
    }
    return true;
  };
  // WAL is a no-op for :memory: databases; ignore its result.
  sqlite3_exec(db_, "PRAGMA journal_mode=WAL;", nullptr, nullptr, nullptr);
  sqlite3_exec(db_, "PRAGMA synchronous=NORMAL;", nullptr, nullptr, nullptr);

  int version = 0;
  {
    Stmt st;
    sqlite3_prepare_v2(db_, "PRAGMA user_version;", -1, &st.s, nullptr);
    if (st.s && sqlite3_step(st.s) == SQLITE_ROW) version = sqlite3_column_int(st.s, 0);
  }
  if (version > kSchemaVersion) {
    error_ = "sqlite: database schema version " + std::to_string(version) +
             " is newer than supported " + std::to_string(kSchemaVersion);
    sqlite3_close(db_);
    db_ = nullptr;
    return;
  }
  if (version < 1) {
    if (!exec("BEGIN;") ||
        !exec("CREATE TABLE IF NOT EXISTS events ("
              " id INTEGER PRIMARY KEY AUTOINCREMENT,"
              " time INTEGER NOT NULL,"
              " kind TEXT NOT NULL,"
              " fields TEXT NOT NULL);") ||
        !exec("CREATE INDEX IF NOT EXISTS idx_events_time ON events(time);") ||
        !exec("CREATE INDEX IF NOT EXISTS idx_events_kind_time ON events(kind, time);") ||
        !exec(("PRAGMA user_version=" + std::to_string(kSchemaVersion) + ";").c_str()) ||
        !exec("COMMIT;")) {
      sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
      sqlite3_close(db_);
      db_ = nullptr;
    }
  }
}

SqliteEventLog::~SqliteEventLog() {
  if (db_) sqlite3_close(db_);
}

void SqliteEventLog::fail(const std::string& what) const {
  error_ = "sqlite " + what + ": " + (db_ ? sqlite3_errmsg(db_) : "no database");
}

bool SqliteEventLog::ok() const {
  std::lock_guard<std::mutex> lk(mu_);
  return db_ != nullptr;
}

std::string SqliteEventLog::error() const {
  std::lock_guard<std::mutex> lk(mu_);
  return error_;
}

int SqliteEventLog::schema_version() const {
  std::lock_guard<std::mutex> lk(mu_);
  if (!db_) return 0;
  Stmt st;
  sqlite3_prepare_v2(db_, "PRAGMA user_version;", -1, &st.s, nullptr);
  return st.s && sqlite3_step(st.s) == SQLITE_ROW ? sqlite3_column_int(st.s, 0) : 0;
}

void SqliteEventLog::append(const Event& e) {
  std::lock_guard<std::mutex> lk(mu_);
  if (!db_) return;
  Stmt st;
  if (sqlite3_prepare_v2(db_, "INSERT INTO events(time, kind, fields) VALUES(?,?,?);", -1, &st.s,
                         nullptr) != SQLITE_OK) {
    fail("prepare");
    return;
  }
  const std::string f = encode_fields(e);
  sqlite3_bind_int64(st.s, 1, e.time);
  sqlite3_bind_text(st.s, 2, e.kind.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st.s, 3, f.c_str(), -1, SQLITE_TRANSIENT);
  if (sqlite3_step(st.s) != SQLITE_DONE) fail("insert");
}

std::size_t SqliteEventLog::count() const {
  std::lock_guard<std::mutex> lk(mu_);
  if (!db_) return 0;
  Stmt st;
  sqlite3_prepare_v2(db_, "SELECT COUNT(*) FROM events;", -1, &st.s, nullptr);
  return st.s && sqlite3_step(st.s) == SQLITE_ROW
             ? static_cast<std::size_t>(sqlite3_column_int64(st.s, 0))
             : 0;
}

std::vector<Event> SqliteEventLog::query(const std::string& kind, bool by_kind, Seconds from,
                                         Seconds to) const {
  std::vector<Event> out;
  std::lock_guard<std::mutex> lk(mu_);
  if (!db_) return out;
  Stmt st;
  const char* sql = by_kind ? "SELECT time, kind, fields FROM events WHERE kind=?1 AND time>=?2 "
                              "AND time<?3 ORDER BY time, id;"
                            : "SELECT time, kind, fields FROM events WHERE ?1 IS NOT NULL AND "
                              "time>=?2 AND time<?3 ORDER BY time, id;";
  if (sqlite3_prepare_v2(db_, sql, -1, &st.s, nullptr) != SQLITE_OK) {
    fail("prepare");
    return out;
  }
  sqlite3_bind_text(st.s, 1, kind.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(st.s, 2, from);
  sqlite3_bind_int64(st.s, 3, to);
  while (sqlite3_step(st.s) == SQLITE_ROW) {
    Event e;
    e.time = sqlite3_column_int64(st.s, 0);
    e.kind = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 1));
    e.fields = decode_fields(reinterpret_cast<const char*>(sqlite3_column_text(st.s, 2)));
    out.push_back(std::move(e));
  }
  return out;
}

std::vector<Event> SqliteEventLog::events_between(Seconds from, Seconds to) const {
  return query("", false, from, to);
}

std::vector<Event> SqliteEventLog::events_of_kind(const std::string& kind, Seconds from,
                                                  Seconds to) const {
  return query(kind, true, from, to);
}

std::vector<Event> SqliteEventLog::events_for_day(Seconds t) const {
  return events_between(ist::day_start(t), ist::next_day_start(t));
}

DaySummary SqliteEventLog::summary_for_day(Seconds t) const {
  DaySummary s;
  s.day_start = ist::day_start(t);
  s.date = ist::date_string(t);
  const auto evs = events_for_day(t);
  s.events = static_cast<int>(evs.size());
  for (const auto& e : evs) {
    if (e.kind == "decision") {
      if (e.get("allowed") == "true") {
        ++s.orders_allowed;
      } else {
        ++s.orders_blocked;
        s.blocks.push_back({e.time, e.get("symbol"), e.get("reason")});
      }
    } else if (e.kind == "override_requested") {
      s.overrides.push_back({e.time, e.get("reason"), e.get("accepted") != "false"});
    } else if (e.kind == "pnl") {
      double pnl = 0, peak = 0;
      if (!parse_double(e.get("pnl"), pnl)) continue;
      if (!parse_double(e.get("peak"), peak)) peak = pnl;
      peak = std::max(peak, pnl);
      s.peak_pnl = s.has_pnl ? std::max(s.peak_pnl, peak) : peak;
      s.close_pnl = pnl;
      s.has_pnl = true;
    }
  }
  if (s.has_pnl) s.giveback = s.peak_pnl - s.close_pnl;
  return s;
}

}  // namespace trendline
