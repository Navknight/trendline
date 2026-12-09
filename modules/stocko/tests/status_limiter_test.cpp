#include <gtest/gtest.h>

#include "trendline/stocko/limiter.hpp"
#include "trendline/stocko/status.hpp"

using namespace trendline;
using namespace trendline::stocko;

TEST(Status, CaseAndSeparatorInsensitive) {
  EXPECT_EQ(normalize_status("COMPLETE"), OrderStatus::Filled);
  EXPECT_EQ(normalize_status("completed"), OrderStatus::Filled);
  EXPECT_EQ(normalize_status("Canceled"), OrderStatus::Cancelled);
  EXPECT_EQ(normalize_status("cancelled"), OrderStatus::Cancelled);
  EXPECT_EQ(normalize_status("CANCONFIRMED"), OrderStatus::Cancelled);
  EXPECT_EQ(normalize_status("AMO_CANCEL_CONFIRMED"), OrderStatus::Cancelled);
  EXPECT_EQ(normalize_status("cancelled after market order"), OrderStatus::Cancelled);
  EXPECT_EQ(normalize_status("rejected"), OrderStatus::Rejected);
  EXPECT_EQ(normalize_status("open"), OrderStatus::Open);
  EXPECT_EQ(normalize_status("TRIGGER PENDING"), OrderStatus::Open);
  EXPECT_EQ(normalize_status("trigger_pending"), OrderStatus::Open);
}

TEST(Status, PartialTradeSpellings) {
  for (const char* s : {"PARTIAL TRADE", "PARTIAL_TRADE", "PARTIALTRADE", "partial-trade"})
    EXPECT_EQ(try_normalize_status(s), OrderStatus::Open) << s;
}

TEST(Status, RefusedModifyOrCancelLeavesOrderOpen) {
  EXPECT_EQ(normalize_status("MODREJECTED"), OrderStatus::Open);
  EXPECT_EQ(normalize_status("CANREJECTED"), OrderStatus::Open);
}

TEST(Status, UnknownIsOpenButDetectable) {
  EXPECT_FALSE(try_normalize_status("WHATEVER").has_value());
  EXPECT_EQ(normalize_status("WHATEVER"), OrderStatus::Open);
  EXPECT_EQ(canonical_status("a_b c-D"), "ABCD");
}

TEST(TokenBucket, BurstThenRefill) {
  TokenBucket b(10, 10);
  for (int i = 0; i < 10; ++i) EXPECT_TRUE(b.try_acquire(100.0)) << i;
  EXPECT_FALSE(b.try_acquire(100.0));
  EXPECT_NEAR(b.wait_time(100.0), 0.1, 1e-9);
  EXPECT_FALSE(b.try_acquire(100.05));
  EXPECT_TRUE(b.try_acquire(100.1));
  EXPECT_FALSE(b.try_acquire(100.1));
}

TEST(TokenBucket, NeverExceedsBurst) {
  TokenBucket b(10, 10);
  EXPECT_TRUE(b.try_acquire(0));
  int got = 0;
  while (b.try_acquire(1000.0)) ++got;  // long idle: capped at burst
  EXPECT_EQ(got, 10);
}

TEST(TokenBucket, SustainedRateIsTenPerSecond) {
  TokenBucket b(10, 10);
  int ok = 0;
  for (int ms = 0; ms < 3000; ++ms)
    while (b.try_acquire(ms / 1000.0)) ++ok;
  EXPECT_LE(ok, 10 + 30);  // burst + 3 s * 10/s
  EXPECT_GE(ok, 38);
}
