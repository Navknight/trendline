#include <gtest/gtest.h>

#include <cstdio>
#include <sqlite3.h>
#include <thread>

#include "trendline/ist_time.hpp"
#include "trendline/sqlite_event_log.hpp"

using namespace trendline;

namespace {
const Seconds kDay = 1796754600;  // 2026-12-09 00:00 IST
}

TEST(SqliteEventLog, PersistsAcrossReopenAndUsesWal) {
  const std::string path = ::testing::TempDir() + "tl_events_test.db";
  std::remove(path.c_str());
  {
    SqliteEventLog log(path);
    ASSERT_TRUE(log.ok()) << log.error();
    EXPECT_EQ(log.schema_version(), SqliteEventLog::kSchemaVersion);
    log.append({kDay + 10, "decision", {{"symbol", "X"}, {"allowed", "true"}, {"weird", "a\"b\n"}}});
  }
  SqliteEventLog log(path);
  ASSERT_TRUE(log.ok());
  const auto evs = log.events_for_day(kDay + 5);
  ASSERT_EQ(evs.size(), 1u);
  EXPECT_EQ(evs[0].get("weird"), "a\"b\n");
  EXPECT_EQ(evs[0].fields.size(), 3u);

  sqlite3* db = nullptr;
  ASSERT_EQ(sqlite3_open(path.c_str(), &db), SQLITE_OK);
  sqlite3_stmt* st = nullptr;
  sqlite3_prepare_v2(db, "PRAGMA journal_mode;", -1, &st, nullptr);
  ASSERT_EQ(sqlite3_step(st), SQLITE_ROW);
  EXPECT_STREQ(reinterpret_cast<const char*>(sqlite3_column_text(st, 0)), "wal");
  sqlite3_finalize(st);
  sqlite3_close(db);
}

TEST(SqliteEventLog, RejectsNewerSchema) {
  const std::string path = ::testing::TempDir() + "tl_events_future.db";
  std::remove(path.c_str());
  sqlite3* db = nullptr;
  ASSERT_EQ(sqlite3_open(path.c_str(), &db), SQLITE_OK);
  sqlite3_exec(db, "PRAGMA user_version=99;", nullptr, nullptr, nullptr);
  sqlite3_close(db);
  SqliteEventLog log(path);
  EXPECT_FALSE(log.ok());
  EXPECT_NE(log.error().find("newer"), std::string::npos);
  log.append({1, "x", {}});  // must not crash
}

TEST(SqliteEventLog, TimeRangeAndKindQueries) {
  SqliteEventLog log(":memory:");
  ASSERT_TRUE(log.ok());
  log.append({kDay - 10, "decision", {}});          // previous day
  log.append({kDay + 100, "pnl", {{"pnl", "1"}}});
  log.append({kDay + 50, "cancel", {}});
  log.append({kDay + 86400, "decision", {}});       // next day
  EXPECT_EQ(log.count(), 4u);
  const auto day = log.events_for_day(kDay + 1);
  ASSERT_EQ(day.size(), 2u);
  EXPECT_EQ(day[0].kind, "cancel");  // ordered by time
  EXPECT_EQ(log.events_of_kind("pnl", 0, kDay + 1000).size(), 1u);
  EXPECT_EQ(log.events_between(0, 1).size(), 0u);
}

TEST(SqliteEventLog, DaySummary) {
  SqliteEventLog log(":memory:");
  auto decision = [&](Seconds t, bool ok, const char* why) {
    log.append({t, "decision", {{"symbol", "NIFTY"}, {"allowed", ok ? "true" : "false"}, {"reason", why}}});
  };
  decision(kDay + 100, true, "");
  decision(kDay + 200, false, "Max trades per day reached");
  decision(kDay + 300, false, "Outside trading window");
  log.append({kDay + 150, "pnl", {{"pnl", "9000"}}});
  log.append({kDay + 250, "pnl", {{"pnl", "12000"}, {"peak", "12500"}}});
  log.append({kDay + 350, "pnl", {{"pnl", "7000"}}});
  log.append({kDay + 400, "override_requested", {{"reason", "bad tick"}, {"accepted", "true"}}});
  log.append({kDay + 410, "override_requested", {{"reason", ""}, {"accepted", "false"}}});

  const DaySummary s = log.summary_for_day(kDay + 1);
  EXPECT_EQ(s.date, "2026-12-09");
  EXPECT_EQ(s.events, 8);
  EXPECT_EQ(s.orders_allowed, 1);
  EXPECT_EQ(s.orders_blocked, 2);
  ASSERT_EQ(s.blocks.size(), 2u);
  EXPECT_EQ(s.blocks[0].reason, "Max trades per day reached");
  ASSERT_EQ(s.overrides.size(), 2u);
  EXPECT_EQ(s.overrides[0].reason, "bad tick");
  EXPECT_TRUE(s.overrides[0].accepted);
  EXPECT_FALSE(s.overrides[1].accepted);
  ASSERT_TRUE(s.has_pnl);
  EXPECT_DOUBLE_EQ(s.peak_pnl, 12500);
  EXPECT_DOUBLE_EQ(s.close_pnl, 7000);
  EXPECT_DOUBLE_EQ(s.giveback, 5500);

  const DaySummary empty = log.summary_for_day(kDay + 5 * 86400);
  EXPECT_EQ(empty.events, 0);
  EXPECT_FALSE(empty.has_pnl);
}

TEST(SqliteEventLog, ConcurrentAppends) {
  SqliteEventLog log(":memory:");
  std::vector<std::thread> ts;
  for (int t = 0; t < 4; ++t)
    ts.emplace_back([&, t] {
      for (int i = 0; i < 100; ++i) log.append({kDay + i, "decision", {{"t", std::to_string(t)}}});
    });
  for (auto& t : ts) t.join();
  EXPECT_EQ(log.count(), 400u);
}
