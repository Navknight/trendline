#include <gtest/gtest.h>

#include <cstdio>
#include <fstream>

#include "trendline/risk_config_json.hpp"

using namespace trendline;

namespace {
void expect_error(const std::string& json, const std::string& needle) {
  try {
    risk_config_from_json(json);
    FAIL() << "expected error containing: " << needle;
  } catch (const RiskConfigError& e) {
    EXPECT_NE(std::string(e.what()).find(needle), std::string::npos) << e.what();
  }
}
}  // namespace

TEST(RiskConfigJson, DefaultRoundTrip) {
  const RiskConfig d;
  const RiskConfig r = risk_config_from_json(risk_config_to_json(d));
  EXPECT_EQ(risk_config_to_json(r), risk_config_to_json(d));
}

TEST(RiskConfigJson, CustomRoundTrip) {
  RiskConfig c;
  c.profit_lock_trigger = 5000.5;
  c.max_trades_per_day = 7;
  c.cooldown_seconds = 1234;
  c.no_increase_after_loss = true;
  c.max_open_lots = 4;
  c.expiry_day_mode = true;
  c.trading_window = true;
  c.entry_start_minute_ist = 570;
  c.lock_until_next_day = true;
  const RiskConfig r = risk_config_from_json(risk_config_to_json(c));
  EXPECT_DOUBLE_EQ(r.profit_lock_trigger, 5000.5);
  EXPECT_EQ(r.max_trades_per_day, 7);
  EXPECT_EQ(r.cooldown_seconds, 1234);
  EXPECT_TRUE(r.no_increase_after_loss);
  EXPECT_EQ(r.max_open_lots, 4);
  EXPECT_TRUE(r.expiry_day_mode);
  EXPECT_TRUE(r.trading_window);
  EXPECT_EQ(r.entry_start_minute_ist, 570);
  EXPECT_TRUE(r.lock_until_next_day);
}

TEST(RiskConfigJson, MissingKeysUseDefaults) {
  const RiskConfig r = risk_config_from_json(R"({"max_daily_loss": 9000})");
  EXPECT_DOUBLE_EQ(r.max_daily_loss, 9000);
  EXPECT_EQ(r.max_trades_per_day, RiskConfig{}.max_trades_per_day);
}

TEST(RiskConfigJson, Errors) {
  expect_error("{not json", "invalid JSON");
  expect_error("[1]", "must be an object");
  expect_error(R"({"max_daily_lose": 1})", "unknown key 'max_daily_lose'");
  expect_error(R"({"max_daily_loss": "lots"})", "'max_daily_loss' must be a number");
  expect_error(R"({"max_trades_per_day": 1.5})", "'max_trades_per_day' must be an integer");
  expect_error(R"({"trading_window": 1})", "'trading_window' must be true or false");
  expect_error(R"({"max_giveback_fraction": 1.5})", "max_giveback_fraction must be in (0, 1]");
  expect_error(R"({"max_daily_loss": -5})", "max_daily_loss must be > 0");
  expect_error(R"({"trading_window": true, "entry_start_minute_ist": 900, "entry_end_minute_ist": 600})",
               "before entry_end_minute_ist");
}

TEST(RiskConfigJson, FileSaveLoad) {
  const std::string path = ::testing::TempDir() + "risk_cfg_test.json";
  RiskConfig c;
  c.max_open_lots = 9;
  save_risk_config(c, path);
  EXPECT_EQ(load_risk_config(path).max_open_lots, 9);
  std::remove(path.c_str());
  EXPECT_THROW(load_risk_config(path), RiskConfigError);
  RiskConfig bad;
  bad.max_daily_loss = -1;
  EXPECT_THROW(save_risk_config(bad, path), RiskConfigError);
}

TEST(RiskConfigJson, SampleFileLoadsAndEqualsDefaults) {
  const RiskConfig r = load_risk_config(TL_SOURCE_DIR "/config/default_risk.json");
  const RiskConfig d;
  EXPECT_DOUBLE_EQ(r.profit_lock_trigger, d.profit_lock_trigger);
  EXPECT_DOUBLE_EQ(r.max_daily_loss, d.max_daily_loss);
  EXPECT_EQ(r.max_trades_per_day, d.max_trades_per_day);
  EXPECT_FALSE(r.expiry_day_mode);
  EXPECT_FALSE(r.trading_window);
}
