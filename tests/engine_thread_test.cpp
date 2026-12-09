#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

#include "test_helpers.hpp"
#include "trendline/engine_thread.hpp"
#include "trendline/order_pipeline.hpp"
#include "trendline/paper_broker.hpp"
#include "trendline/risk_gate.hpp"
#include "trendline/sqlite_event_log.hpp"

using namespace trendline;

TEST(EngineThread, RunsTasksInFifoOrderOnOneThread) {
  EngineThread eng;
  std::vector<int> order;  // touched only on the engine thread
  std::thread::id tid;
  for (int i = 0; i < 100; ++i)
    eng.post([&, i] {
      if (i == 0) tid = std::this_thread::get_id();
      EXPECT_EQ(tid, std::this_thread::get_id());
      order.push_back(i);
    });
  eng.call([] {});  // barrier
  ASSERT_EQ(order.size(), 100u);
  for (int i = 0; i < 100; ++i) EXPECT_EQ(order[i], i);
}

TEST(EngineThread, CallReturnsValuesAndPropagatesExceptions) {
  EngineThread eng;
  EXPECT_EQ(eng.call([] { return 42; }), 42);
  EXPECT_THROW(eng.call([]() -> int { throw std::runtime_error("x"); }), std::runtime_error);
  EXPECT_FALSE(eng.on_engine_thread());
  EXPECT_TRUE(eng.call([&] { return eng.on_engine_thread(); }));
}

TEST(EngineThread, StopDrainsAndRejectsLater) {
  EngineThread eng;
  std::atomic<int> n{0};
  for (int i = 0; i < 50; ++i) eng.post([&] { ++n; });
  eng.stop();
  EXPECT_EQ(n.load(), 50);
  EXPECT_FALSE(eng.post([] {}));
  EXPECT_THROW(eng.submit([] { return 1; }).get(), std::future_error);
}

// Many producer threads drive a non-thread-safe RiskGate through the EngineThread.
// Run under -fsanitize=thread to prove there are no data races.
TEST(EngineThread, ConcurrentProducersAreSerialised) {
  RiskGate gate;
  InMemoryEventLog mem;
  SqliteEventLog sql(":memory:");
  EngineThread eng;
  constexpr int kThreads = 8, kPer = 200;
  std::vector<std::thread> ts;
  for (int t = 0; t < kThreads; ++t)
    ts.emplace_back([&, t] {
      for (int i = 0; i < kPer; ++i) {
        const Seconds now = 100 + i;
        if (t % 2 == 0) {
          eng.post([&, now] { gate.on_pnl(10.0 * now, now); });
        } else {
          auto d = eng.call([&, now] { return gate.check({}, now); });
          (void)d;
          (void)eng.call([&, now] { return gate.snapshot(now); });
        }
        sql.append({now, "tick", {{"t", std::to_string(t)}}});  // internally locked
      }
    });
  for (auto& t : ts) t.join();
  eng.stop();
  EXPECT_EQ(sql.count(), static_cast<std::size_t>(kThreads * kPer));
  EXPECT_GT(gate.peak_pnl(), 0);
}
