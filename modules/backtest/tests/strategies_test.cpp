#include <gtest/gtest.h>

#include <cmath>
#include <map>

#include "trendline/backtest/strategy.hpp"

using namespace trendline;
using namespace trendline::backtest;

namespace {

struct Order {
  std::string symbol, tag;
  Side side;
  int qty;  // units (lots for buy/sell: lot_size is 1)
  double ref;
};

template <class M>
typename M::mapped_type get(const M& m, const std::string& k) {
  auto it = m.find(k);
  return it == m.end() ? typename M::mapped_type{} : it->second;
}

// Records orders; fills them instantly at the reference price (lot size 1).
class MockCtx : public StrategyContext {
 public:
  Seconds now_ = 0;
  std::map<std::string, int> pos;
  std::map<std::string, double> avg, last;
  std::vector<Order> orders;
  int overrides = 0;
  bool block_entries = false;

  Seconds now() const override { return now_; }
  int lot_size() const override { return 1; }
  int position(const std::string& s) const override { return get(pos, s); }
  double avg_price(const std::string& s) const override { return get(avg, s); }
  double last_price(const std::string& s) const override { return get(last, s); }
  double day_pnl() const override { return 0; }
  SubmitOutcome buy(const std::string& s, int lots, double ref, const std::string& tag) override {
    return trade(s, Side::Buy, lots, ref, tag);
  }
  SubmitOutcome sell(const std::string& s, int lots, double ref, const std::string& tag) override {
    return trade(s, Side::Sell, lots, ref, tag);
  }
  SubmitOutcome close(const std::string& s, const std::string& tag) override {
    const int q = position(s);
    if (q == 0) return {true, false, "flat"};
    return trade(s, q > 0 ? Side::Sell : Side::Buy, std::abs(q), last.count(s) ? last[s] : avg[s], tag);
  }
  bool request_override(const std::string&) override {
    ++overrides;
    return true;
  }

  int count(Side side) const {
    int n = 0;
    for (const auto& o : orders) n += o.side == side;
    return n;
  }

 private:
  SubmitOutcome trade(const std::string& s, Side side, int qty, double ref, const std::string& tag) {
    const bool reducing = (pos[s] > 0 && side == Side::Sell) || (pos[s] < 0 && side == Side::Buy);
    if (block_entries && !reducing) return {false, false, "blocked"};
    orders.push_back({s, tag, side, qty, ref});
    const int d = side == Side::Buy ? qty : -qty;
    if (pos[s] == 0 || (pos[s] > 0) == (d > 0)) {
      const int a = std::abs(pos[s]);
      avg[s] = (avg[s] * a + ref * qty) / (a + qty);
    }
    pos[s] += d;
    if (pos[s] == 0) avg[s] = 0;
    return {true, true, ""};
  }
};

// Mirrors the backtester's feed order: on_tick, then on_bar for completed bars.
void drive(Strategy& st, MockCtx& ctx, const std::vector<MarketTick>& ticks, Seconds bar_len) {
  BarAggregator agg(bar_len);
  for (const auto& t : ticks) {
    ctx.now_ = t.time;
    ctx.last[t.symbol] = t.price;
    st.on_tick(ctx, t);
    if (auto b = agg.on_tick(t)) st.on_bar(ctx, *b);
  }
}

std::unique_ptr<Strategy> make(const char* name, Params p = {}) {
  auto s = StrategyRegistry::with_builtins().create(name, p);
  EXPECT_NE(s, nullptr);
  return s;
}

Bar bar(long start, double h, double l, double c, double v) {
  Bar b;
  b.symbol = "X";
  b.start = start * 60;
  b.length = 60;
  b.open = c;
  b.high = h;
  b.low = l;
  b.close = c;
  b.volume = v;
  return b;
}

}  // namespace

// ------------------------------------------------------------ registry
TEST(Registry, ListsBuiltinsWithDefaults) {
  auto reg = StrategyRegistry::with_builtins();
  auto l = reg.list();
  ASSERT_EQ(l.size(), 4u);
  EXPECT_TRUE(reg.has("orb"));
  EXPECT_TRUE(reg.has("ma_cross"));
  EXPECT_TRUE(reg.has("trendline_breakout"));
  EXPECT_TRUE(reg.has("discretionary"));
  EXPECT_FALSE(reg.has("nope"));
  EXPECT_EQ(reg.create("nope"), nullptr);
  for (const auto& i : l) {
    EXPECT_FALSE(i.description.empty());
    EXPECT_FALSE(i.defaults.empty());
    auto s = reg.create(i.name);
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->name(), i.name);
  }
}

TEST(Registry, CustomStrategiesAndParamMerge) {
  struct P : Strategy {
    Params seen;
    explicit P(Params p) : seen(std::move(p)) {}
    std::string name() const override { return "probe"; }
  };
  Params captured;
  StrategyRegistry r;
  r.add({"probe", "d", {{"a", 1}, {"b", 2}}}, [&](const Params& p) {
    captured = p;
    return std::unique_ptr<Strategy>(new P(p));
  });
  auto s = r.create("probe", {{"b", 5}, {"c", 9}});
  ASSERT_NE(s, nullptr);
  EXPECT_DOUBLE_EQ(captured.at("a"), 1);  // default kept
  EXPECT_DOUBLE_EQ(captured.at("b"), 5);  // overridden
  EXPECT_DOUBLE_EQ(captured.at("c"), 9);  // extra passes through
  EXPECT_DOUBLE_EQ(param(captured, "zz", 7), 7);
}

// ------------------------------------------------------------ ORB
static std::vector<MarketTick> orb_ticks() {
  std::vector<MarketTick> t;
  const double range[] = {100, 102, 101};
  for (int i = 0; i < 30; ++i) t.push_back({i * 10, "X", range[i % 3], 1});  // 0..290: range 100..102
  for (int i = 30; i < 60; ++i) t.push_back({i * 10, "X", 103, 1});          // breakout above 102
  return t;
}

TEST(Orb, BuysFirstBarCloseAboveRangeAndNotBefore) {
  auto s = make("orb", {{"range_seconds", 300}});
  MockCtx ctx;
  auto ticks = orb_ticks();
  drive(*s, ctx, ticks, 60);
  ASSERT_EQ(ctx.orders.size(), 1u);
  EXPECT_EQ(ctx.orders[0].side, Side::Buy);
  EXPECT_DOUBLE_EQ(ctx.orders[0].ref, 103);
  EXPECT_EQ(ctx.orders[0].tag, "orb");
  EXPECT_EQ(ctx.position("X"), 1);  // max_entries=1: no second entry
}

TEST(Orb, NoTradeWhileInsideRange) {
  auto s = make("orb", {{"range_seconds", 300}});
  MockCtx ctx;
  std::vector<MarketTick> t;
  const double v[] = {100, 102, 101, 100.5, 101.5};
  for (int i = 0; i < 60; ++i) t.push_back({i * 10, "X", v[i % 5], 1});
  drive(*s, ctx, t, 60);
  EXPECT_TRUE(ctx.orders.empty());
}

TEST(Orb, StopAtRangeLowClosesPosition) {
  auto s = make("orb", {{"range_seconds", 300}});
  MockCtx ctx;
  auto t = orb_ticks();
  t.push_back({600, "X", 99.9, 1});  // below range low 100
  drive(*s, ctx, t, 60);
  ASSERT_EQ(ctx.orders.size(), 2u);
  EXPECT_EQ(ctx.orders[1].side, Side::Sell);
  EXPECT_EQ(ctx.orders[1].tag, "orb-exit");
  EXPECT_EQ(ctx.position("X"), 0);
}

TEST(Orb, TargetIsRangeMultiple) {
  auto s = make("orb", {{"range_seconds", 300}, {"target_r", 1.5}});
  MockCtx ctx;
  auto t = orb_ticks();
  t.push_back({600, "X", 105.9, 1});  // target = 103 + 1.5*2 = 106 -> not yet
  drive(*s, ctx, t, 60);
  EXPECT_EQ(ctx.position("X"), 1);
  t.push_back({610, "X", 106.0, 1});
  MockCtx ctx2;
  auto s2 = make("orb", {{"range_seconds", 300}, {"target_r", 1.5}});
  drive(*s2, ctx2, t, 60);
  EXPECT_EQ(ctx2.position("X"), 0);
  EXPECT_EQ(ctx2.orders.back().tag, "orb-exit");
}

TEST(Orb, ShortSideOnlyWhenAllowed) {
  std::vector<MarketTick> t;
  const double range[] = {100, 102, 101};
  for (int i = 0; i < 30; ++i) t.push_back({i * 10, "X", range[i % 3], 1});
  for (int i = 30; i < 60; ++i) t.push_back({i * 10, "X", 98, 1});
  MockCtx a, b;
  auto off = make("orb", {{"range_seconds", 300}});
  auto on = make("orb", {{"range_seconds", 300}, {"allow_short", 1}});
  drive(*off, a, t, 60);
  drive(*on, b, t, 60);
  EXPECT_TRUE(a.orders.empty());
  ASSERT_EQ(b.orders.size(), 1u);
  EXPECT_EQ(b.orders[0].side, Side::Sell);
}

// ------------------------------------------------------------ MA cross
TEST(MaCross, BuysOnGoldenCrossAndExitsOnDeathCross) {
  auto s = make("ma_cross", {{"fast", 2}, {"slow", 3}});
  MockCtx ctx;
  const double closes[] = {10, 9, 8, 9, 11, 13, 12, 8, 6};
  // diff (sma2-sma3): bar3 -0.5, bar4 -0.167, bar5 +0.667 (cross up), ..., bar8 -1 (cross down)
  for (int i = 0; i < 9; ++i) {
    ctx.now_ = i * 60;
    ctx.last["X"] = closes[i];
    s->on_bar(ctx, bar(i, closes[i], closes[i], closes[i], 1));
    if (i == 3) {
      EXPECT_TRUE(ctx.orders.empty());
    }
    if (i == 4) {
      ASSERT_EQ(ctx.orders.size(), 1u);
      EXPECT_EQ(ctx.orders[0].side, Side::Buy);
      EXPECT_DOUBLE_EQ(ctx.orders[0].ref, 11);
    }
    if (i == 6) {
      EXPECT_EQ(ctx.orders.size(), 1u);
    }
  }
  ASSERT_EQ(ctx.orders.size(), 2u);
  EXPECT_EQ(ctx.orders[1].side, Side::Sell);
  EXPECT_EQ(ctx.position("X"), 0);
}

TEST(MaCross, NoSignalOnFlatOrWarmup) {
  auto s = make("ma_cross", {{"fast", 2}, {"slow", 3}});
  MockCtx ctx;
  for (int i = 0; i < 20; ++i) s->on_bar(ctx, bar(i, 10, 10, 10, 1));
  EXPECT_TRUE(ctx.orders.empty());
}

TEST(MaCross, EmaVariantAndShortFlip) {
  auto s = make("ma_cross", {{"fast", 2}, {"slow", 3}, {"use_ema", 1}, {"allow_short", 1}});
  MockCtx ctx;
  const double closes[] = {10, 11, 12, 13, 12, 10, 8, 6, 5, 4};
  for (int i = 0; i < 10; ++i) {
    ctx.last["X"] = closes[i];
    s->on_bar(ctx, bar(i, closes[i], closes[i], closes[i], 1));
  }
  // Uptrend cross is not seen after warm-up (diff>0 from the start), but the
  // downtrend produces a death cross: with allow_short we end up short.
  EXPECT_LT(ctx.position("X"), 0);
}

// ------------------------------------------------------------ trendline breakout
// Pivot highs at the given bar indexes; every other bar is low, so only those are swings.
static std::vector<Bar> tl_bars(const std::vector<std::pair<int, double>>& pivots, int n,
                                int breakout_idx, double breakout_close, double breakout_vol) {
  std::vector<Bar> v;
  for (int i = 0; i < n; ++i) {
    double h = (i % 2) ? 98.5 : 98.0;
    for (auto& p : pivots) if (p.first == i) h = p.second;
    double c = 97.5, vol = 100;
    if (i == breakout_idx) {
      c = breakout_close;
      h = breakout_close + 0.5;
      vol = breakout_vol;
    }
    v.push_back(bar(i, h, h - 2, c, vol));
  }
  return v;
}

static int run_tl(const std::vector<Bar>& bars, Params p, MockCtx& ctx) {
  p["pivot_k"] = 2;
  p["atr_period"] = 3;
  p["vol_period"] = 3;
  p["vol_mult"] = 1.0;
  p["atr_buffer"] = 0.0;
  auto s = make("trendline_breakout", p);
  for (const auto& b : bars) {
    ctx.now_ = b.start;
    ctx.last["X"] = b.close;
    s->on_bar(ctx, b);
  }
  return static_cast<int>(ctx.orders.size());
}

TEST(TrendlineBreakout, TwoPointDescendingLineBreakoutBuys) {
  // pivots (2,105), (7,103): slope -0.4, line(11) = 101.4
  MockCtx ctx;
  auto bars = tl_bars({{2, 105}, {7, 103}}, 13, 11, 104.4, 500);
  EXPECT_EQ(run_tl(bars, {{"points", 2}}, ctx), 1);
  EXPECT_EQ(ctx.orders[0].side, Side::Buy);
  EXPECT_EQ(ctx.orders[0].tag, "tl-long");
  EXPECT_DOUBLE_EQ(ctx.orders[0].ref, 104.4);
}

TEST(TrendlineBreakout, NoSignalWhenCloseStaysBelowLine) {
  MockCtx ctx;
  auto bars = tl_bars({{2, 105}, {7, 103}}, 13, 11, 101.0, 500);  // 101.0 < line 101.4
  EXPECT_EQ(run_tl(bars, {{"points", 2}}, ctx), 0);
}

TEST(TrendlineBreakout, VolumeFilterRejectsThinBreakout) {
  MockCtx ctx;
  auto bars = tl_bars({{2, 105}, {7, 103}}, 13, 11, 104.4, 50);
  EXPECT_EQ(run_tl(bars, {{"points", 2}}, ctx), 0);
}

TEST(TrendlineBreakout, AtrBufferRejectsMarginalBreakout) {
  MockCtx ctx;
  auto bars = tl_bars({{2, 105}, {7, 103}}, 13, 11, 101.6, 500);  // only 0.2 above the line
  EXPECT_EQ(run_tl(bars, {{"points", 2}}, ctx), 1);
  MockCtx ctx2;
  Params p = {{"points", 2}};
  // run_tl forces atr_buffer=0; build manually with a 2*ATR buffer
  auto s = make("trendline_breakout", {{"pivot_k", 2}, {"atr_period", 3}, {"vol_period", 3},
                                       {"vol_mult", 1.0}, {"atr_buffer", 2.0}});
  for (const auto& b : bars) {
    ctx2.last["X"] = b.close;
    s->on_bar(ctx2, b);
  }
  EXPECT_TRUE(ctx2.orders.empty());
}

TEST(TrendlineBreakout, RisingHighsAreNotATrendline) {
  MockCtx ctx;
  auto bars = tl_bars({{2, 103}, {7, 105}}, 13, 11, 110, 500);
  EXPECT_EQ(run_tl(bars, {{"points", 2}}, ctx), 0);
}

TEST(TrendlineBreakout, ThreePointsNeedThreePivots) {
  // Two pivots only: points=3 must not trade even on a clean breakout.
  MockCtx two;
  EXPECT_EQ(run_tl(tl_bars({{2, 105}, {7, 103}}, 13, 11, 104.4, 500), {{"points", 3}}, two), 0);
  // Three collinear pivots (2,105) (7,103) (12,101): line(16) = 99.4
  MockCtx three;
  EXPECT_EQ(run_tl(tl_bars({{2, 105}, {7, 103}, {12, 101}}, 18, 16, 102.0, 500), {{"points", 3}},
                   three),
            1);
  EXPECT_EQ(three.orders[0].side, Side::Buy);
}

TEST(TrendlineBreakout, AtrStopClosesLongOnTick) {
  MockCtx ctx;
  auto bars = tl_bars({{2, 105}, {7, 103}}, 13, 11, 104.4, 500);
  ASSERT_EQ(run_tl(bars, {{"points", 2}}, ctx), 1);
  auto s = make("trendline_breakout", {{"pivot_k", 2}, {"atr_period", 3}, {"vol_period", 3},
                                       {"vol_mult", 1.0}, {"atr_buffer", 0.0}});
  MockCtx c2;
  for (const auto& b : bars) {
    c2.last["X"] = b.close;
    s->on_bar(c2, b);
  }
  ASSERT_EQ(c2.position("X"), 1);
  s->on_tick(c2, {1000, "X", 90.0, 1});  // far below any ATR stop
  EXPECT_EQ(c2.position("X"), 0);
  EXPECT_EQ(c2.orders.back().tag, "tl-exit");
}

TEST(TrendlineBreakout, ShortOnRisingSupportBreakdown) {
  // mirror: pivot lows rising (2:95),(7:97); breakdown below line
  std::vector<Bar> v;
  for (int i = 0; i < 13; ++i) {
    double l = (i % 2) ? 101.5 : 102.0, h = l + 2, c = 103.0;
    if (i == 2) l = 95, h = 97;
    if (i == 7) l = 97, h = 99;
    if (i == 11) {
      l = 95.0;  // line(11)=98.6
      h = 99.5;
      c = 95.5;
    }
    v.push_back(bar(i, h, l, c, i == 11 ? 500 : 100));
  }
  Params p = {{"pivot_k", 2}, {"atr_period", 3}, {"vol_period", 3}, {"vol_mult", 1.0},
              {"atr_buffer", 0.0}, {"allow_short", 1}};
  MockCtx ctx;
  auto s = make("trendline_breakout", p);
  for (const auto& b : v) {
    ctx.last["X"] = b.close;
    s->on_bar(ctx, b);
  }
  ASSERT_EQ(ctx.orders.size(), 1u);
  EXPECT_EQ(ctx.orders[0].side, Side::Sell);
  EXPECT_EQ(ctx.orders[0].tag, "tl-short");
}

// ------------------------------------------------------------ discretionary
TEST(Discretionary, EntersAveragesDownThenTakesSmallProfit) {
  auto s = make("discretionary", {{"lots", 1}});
  MockCtx ctx;
  ctx.last["X"] = 100;
  s->on_tick(ctx, {0, "X", 100, 1});  // flat -> enters
  ASSERT_EQ(ctx.orders.size(), 1u);
  EXPECT_EQ(ctx.position("X"), 1);
  ctx.last["X"] = 98.4;
  s->on_tick(ctx, {1, "X", 98.4, 1});  // -1.6% < -1.5% -> add, doubling (2 lots)
  ASSERT_EQ(ctx.orders.size(), 2u);
  EXPECT_EQ(ctx.orders[1].qty, 2);
  EXPECT_EQ(ctx.orders[1].tag, "disc-add");
  EXPECT_EQ(ctx.position("X"), 3);
  ctx.last["X"] = 100;  // avg = 98.93, +1.08% >= 1% take profit
  s->on_tick(ctx, {2, "X", 100, 1});
  ASSERT_EQ(ctx.orders.size(), 3u);
  EXPECT_EQ(ctx.orders[2].tag, "disc-exit");
  EXPECT_EQ(ctx.position("X"), 0);
}

TEST(Discretionary, ReentersAfterCooldownOnly) {
  auto s = make("discretionary", {{"lots", 1}, {"cooldown", 20}});
  MockCtx ctx;
  ctx.last["X"] = 100;
  s->on_tick(ctx, {0, "X", 100, 1});
  ctx.last["X"] = 101.5;
  s->on_tick(ctx, {1, "X", 101.5, 1});  // take profit
  ASSERT_EQ(ctx.position("X"), 0);
  const auto n = ctx.orders.size();
  s->on_tick(ctx, {10, "X", 101, 1});  // within cooldown
  EXPECT_EQ(ctx.orders.size(), n);
  s->on_tick(ctx, {40, "X", 101, 1});  // after cooldown
  EXPECT_EQ(ctx.orders.size(), n + 1);
}

TEST(Discretionary, CapitulatesOnlyOnBigLossAndStopsAddingAtMax) {
  auto s = make("discretionary", {{"lots", 1}, {"max_adds", 1}, {"capitulate_pct", 0.08}});
  MockCtx ctx;
  ctx.last["X"] = 100;
  s->on_tick(ctx, {0, "X", 100, 1});
  ctx.last["X"] = 98;
  s->on_tick(ctx, {1, "X", 98, 1});  // add (1 of max 1)
  ASSERT_EQ(ctx.orders.size(), 2u);
  ctx.last["X"] = 94;
  s->on_tick(ctx, {2, "X", 94, 1});  // deeper loss but adds exhausted, not yet 8%
  EXPECT_EQ(ctx.orders.size(), 2u);
  ctx.last["X"] = 85;
  s->on_tick(ctx, {3, "X", 85, 1});  // > 8% below avg -> give up
  ASSERT_EQ(ctx.orders.size(), 3u);
  EXPECT_EQ(ctx.orders[2].tag, "disc-exit");
}

TEST(Discretionary, AsksForOverrideWhenBlockedButThrottled) {
  auto s = make("discretionary", {{"lots", 1}, {"retry_wait", 10}, {"override_gap", 300}});
  MockCtx ctx;
  ctx.block_entries = true;
  for (int t = 0; t < 100; t += 5) {
    ctx.last["X"] = 100;
    s->on_tick(ctx, {t, "X", 100, 1});
  }
  EXPECT_EQ(ctx.overrides, 1);  // not re-requested every retry (that would reset the wait)
  EXPECT_TRUE(ctx.orders.empty());
}
