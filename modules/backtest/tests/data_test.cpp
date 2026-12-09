#include <gtest/gtest.h>

#include <cmath>
#include <sstream>

#include "trendline/backtest/data.hpp"

using namespace trendline::backtest;

TEST(Csv, ParsesHeaderCommentsBlankLinesAndMissingVolume) {
  std::istringstream in(
      "ts,symbol,price,volume\n"
      "# a comment\n"
      "\n"
      "100,AAA,101.5,10\n"
      " 101 , BBB , 7.25 \n"
      "102.9,AAA,102,\n");
  auto r = load_csv(in);
  ASSERT_TRUE(r.ok()) << r.error;
  ASSERT_EQ(r.ticks.size(), 3u);
  EXPECT_EQ(r.ticks[0].time, 100);
  EXPECT_EQ(r.ticks[0].symbol, "AAA");
  EXPECT_DOUBLE_EQ(r.ticks[0].price, 101.5);
  EXPECT_DOUBLE_EQ(r.ticks[0].volume, 10);
  EXPECT_EQ(r.ticks[1].symbol, "BBB");
  EXPECT_DOUBLE_EQ(r.ticks[1].volume, 0);
  EXPECT_EQ(r.ticks[2].time, 102);  // fractional seconds truncated
}

TEST(Csv, WorksWithoutHeader) {
  std::istringstream in("5,X,1.5,2\n6,X,1.6,3\n");
  auto r = load_csv(in);
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r.ticks.size(), 2u);
}

TEST(Csv, ReportsLineOfBadRows) {
  std::istringstream bad_price("1,A,1,1\n2,A,-5,1\n");
  auto r = load_csv(bad_price);
  EXPECT_FALSE(r.ok());
  EXPECT_NE(r.error.find("line 2"), std::string::npos);
  EXPECT_TRUE(r.ticks.empty());

  std::istringstream few("1,A\n");
  EXPECT_FALSE(load_csv(few).ok());
  std::istringstream bad_ts("1,A,1,1\nxx,A,1,1\n");
  EXPECT_FALSE(load_csv(bad_ts).ok());
  std::istringstream bad_vol("1,A,1,zzz\n");
  EXPECT_FALSE(load_csv(bad_vol).ok());
}

TEST(Csv, SortsByTimeStably) {
  std::istringstream in("20,A,1,1\n10,B,2,1\n10,C,3,1\n");
  auto r = load_csv(in);
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r.ticks[0].symbol, "B");
  EXPECT_EQ(r.ticks[1].symbol, "C");
  EXPECT_EQ(r.ticks[2].symbol, "A");
}

TEST(Csv, MissingFileIsAnError) {
  EXPECT_FALSE(load_csv_file("/nonexistent/definitely/not/here.csv").ok());
}

TEST(Synthetic, DeterministicForSeedAndDifferentAcrossSeeds) {
  SyntheticConfig c;
  c.days = 2;
  auto a = generate_synthetic(c), b = generate_synthetic(c);
  ASSERT_EQ(a.size(), b.size());
  bool same = true;
  for (std::size_t i = 0; i < a.size(); ++i)
    same = same && a[i].time == b[i].time && a[i].price == b[i].price && a[i].volume == b[i].volume;
  EXPECT_TRUE(same);
  c.seed = 43;
  auto d = generate_synthetic(c);
  bool diff = false;
  for (std::size_t i = 0; i < a.size() && !diff; ++i) diff = a[i].price != d[i].price;
  EXPECT_TRUE(diff);
}

TEST(Synthetic, ShapeAndSanity) {
  SyntheticConfig c;
  c.days = 3;
  c.symbols = {"A", "B"};
  c.tick_seconds = 5;
  auto t = generate_synthetic(c);
  EXPECT_EQ(t.size(), static_cast<std::size_t>(3 * (22500 / 5) * 2));
  for (std::size_t i = 1; i < t.size(); ++i) ASSERT_GE(t[i].time, t[i - 1].time);
  for (const auto& x : t) {
    ASSERT_GT(x.price, 0);
    ASSERT_GT(x.volume, 0);
  }
  EXPECT_EQ(t.front().time, c.start_ts);
}

TEST(Synthetic, CsvRoundTrip) {
  SyntheticConfig c;
  c.days = 1;
  c.session_seconds = 600;
  auto t = generate_synthetic(c);
  std::ostringstream os;
  write_csv(os, t);
  std::istringstream is(os.str());
  auto r = load_csv(is);
  ASSERT_TRUE(r.ok()) << r.error;
  ASSERT_EQ(r.ticks.size(), t.size());
  for (std::size_t i = 0; i < t.size(); ++i) {
    EXPECT_EQ(r.ticks[i].time, t[i].time);
    EXPECT_NEAR(r.ticks[i].price, t[i].price, 1e-3);
  }
}
