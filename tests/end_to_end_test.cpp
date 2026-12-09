#include <gtest/gtest.h>

#include "trendline/order_pipeline.hpp"
#include "trendline/paper_broker.hpp"
#include "trendline/pnl_tracker.hpp"
#include "test_helpers.hpp"

using namespace trendline;
using trendline::tltest::limit;

TEST(EndToEnd, ProfitGivebackBlocksEntryAllowsExitOverrideWorks) {
  PaperConfig pc;
  pc.brokerage_per_order = 0;
  pc.stt_sell_rate = 0;
  pc.slippage_points = 0;
  PaperBroker broker(pc);
  RiskGate gate;  // trigger 8k, 30% giveback => floor 8400, cooldown 600s, override wait 120s
  PnlTracker pnl(broker, gate);
  InMemoryEventLog log;
  OrderPipeline pipe(gate, broker, log);

  broker.feed_tick({1, 100, 0});
  ASSERT_TRUE(pipe.submit(limit(Side::Buy, 75, 100), 1).decision.allowed);

  broker.feed_tick({1, 260, 120});  // +12,000
  EXPECT_DOUBLE_EQ(pnl.day_pnl(), 12000);
  EXPECT_FALSE(gate.locked(120));

  broker.feed_tick({1, 200, 180});  // +7,500: below floor 8,400
  EXPECT_TRUE(gate.locked(180));

  // New entry (other strike) is blocked with the profit-protection message.
  broker.feed_tick({2, 5, 190});
  auto entry = pipe.submit(limit(Side::Buy, 75, 5, 2), 200);
  EXPECT_FALSE(entry.decision.allowed);
  EXPECT_NE(entry.decision.reason.find("Profit protection"), std::string::npos);

  // Override: needs a reason, then the wait.
  EXPECT_FALSE(pipe.request_override("", 220));
  ASSERT_TRUE(pipe.request_override("reversal setup", 220));
  EXPECT_FALSE(pipe.submit(limit(Side::Buy, 75, 5, 2), 300).decision.allowed);  // 80s < 120s

  // Exit is allowed even while locked.
  auto exit = pipe.submit(limit(Side::Sell, 75, 200), 310);
  EXPECT_TRUE(exit.decision.allowed);
  EXPECT_EQ(broker.positions()[0].net_qty, 0);
  EXPECT_DOUBLE_EQ(pnl.day_pnl(), 7500);

  // After the wait the override releases the lock and the entry goes through.
  auto after = pipe.submit(limit(Side::Buy, 75, 5, 2), 345);
  EXPECT_TRUE(after.decision.allowed);
  EXPECT_FALSE(after.order_id.empty());
  EXPECT_EQ(gate.overrides_used(), 1);

  // Audit trail: every submit + the override requests were logged.
  int decisions = 0, overrides = 0;
  for (const auto& e : log.events()) {
    if (e.kind == "decision") ++decisions;
    if (e.kind == "override_requested") ++overrides;
  }
  EXPECT_EQ(decisions, 5);
  EXPECT_EQ(overrides, 2);
}
