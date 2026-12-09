// Built-in strategies. All are deterministic: time only comes from ticks/bars.
// Options are bought/sold with aggressive limit orders via StrategyContext.
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <map>

#include "trendline/backtest/indicators.hpp"
#include "trendline/backtest/strategy.hpp"

namespace trendline::backtest {
namespace {

int lots_param(const Params& p) { return std::max(1, static_cast<int>(param(p, "lots", 1))); }

// Stop / target levels watched on every tick.
struct Bracket {
  bool active = false;
  bool is_long = true;
  double stop = 0, target = 0;

  void set(bool long_side, double stop_px, double target_px) {
    active = true;
    is_long = long_side;
    stop = stop_px;
    target = target_px;
  }
  // Closes the position if a level was hit. Returns true if it exited.
  bool check(StrategyContext& ctx, const MarketTick& t, const char* tag) {
    if (!active) return false;
    if (ctx.position(t.symbol) == 0) {
      active = false;
      return false;
    }
    const bool hit = is_long ? (t.price <= stop || t.price >= target)
                             : (t.price >= stop || t.price <= target);
    if (!hit) return false;
    ctx.close(t.symbol, tag);
    active = false;
    return true;
  }
};

// ---------------------------------------------------------------- ORB
// Opening-range breakout. The range is the high/low of the first `range_seconds`
// seen for a symbol (per strategy instance, i.e. per day). After it, a bar
// closing beyond range*(1+/-buffer) enters; stop = opposite side of the range,
// target = entry + target_r * range width.
class OrbStrategy : public Strategy {
 public:
  explicit OrbStrategy(const Params& p)
      : range_(static_cast<Seconds>(param(p, "range_seconds", 900))),
        buffer_(param(p, "buffer_pct", 0.0)),
        target_r_(param(p, "target_r", 1.5)),
        lots_(lots_param(p)),
        allow_short_(param(p, "allow_short", 0) != 0),
        max_entries_(static_cast<int>(param(p, "max_entries", 1))) {}
  std::string name() const override { return "orb"; }

  void on_tick(StrategyContext& ctx, const MarketTick& t) override {
    S& s = st_[t.symbol];
    if (!s.init) {
      s.init = true;
      s.start = t.time;
      s.hi = s.lo = t.price;
    }
    if (t.time < s.start + range_) {
      s.hi = std::max(s.hi, t.price);
      s.lo = std::min(s.lo, t.price);
    } else {
      s.done = true;
    }
    s.br.check(ctx, t, "orb-exit");
  }

  void on_bar(StrategyContext& ctx, const Bar& b) override {
    auto it = st_.find(b.symbol);
    if (it == st_.end()) return;
    S& s = it->second;
    if (!s.done || b.start < s.start + range_ || s.entries >= max_entries_) return;
    if (ctx.position(b.symbol) != 0) return;
    const double width = s.hi - s.lo;
    if (b.close > s.hi * (1.0 + buffer_)) {
      if (ctx.buy(b.symbol, lots_, b.close, "orb").placed) {
        ++s.entries;
        s.br.set(true, s.lo, b.close + target_r_ * width);
      }
    } else if (allow_short_ && b.close < s.lo * (1.0 - buffer_)) {
      if (ctx.sell(b.symbol, lots_, b.close, "orb").placed) {
        ++s.entries;
        s.br.set(false, s.hi, b.close - target_r_ * width);
      }
    }
  }

 private:
  struct S {
    bool init = false, done = false;
    Seconds start = 0;
    double hi = 0, lo = 0;
    int entries = 0;
    Bracket br;
  };
  Seconds range_;
  double buffer_, target_r_;
  int lots_;
  bool allow_short_;
  int max_entries_;
  std::map<std::string, S> st_;
};

// ---------------------------------------------------------------- MA cross
class MaCrossStrategy : public Strategy {
 public:
  explicit MaCrossStrategy(const Params& p)
      : fast_(static_cast<std::size_t>(param(p, "fast", 5))),
        slow_(static_cast<std::size_t>(param(p, "slow", 20))),
        use_ema_(param(p, "use_ema", 0) != 0),
        lots_(lots_param(p)),
        allow_short_(param(p, "allow_short", 0) != 0) {}
  std::string name() const override { return "ma_cross"; }

  void on_bar(StrategyContext& ctx, const Bar& b) override {
    auto it = st_.try_emplace(b.symbol, fast_, slow_).first;
    S& s = it->second;
    s.sf.push(b.close);
    s.ss.push(b.close);
    s.ef.push(b.close);
    s.es.push(b.close);
    const bool ready = use_ema_ ? (s.ef.ready() && s.es.ready()) : (s.sf.ready() && s.ss.ready());
    if (!ready) return;
    const double diff = use_ema_ ? s.ef.value() - s.es.value() : s.sf.value() - s.ss.value();
    const bool up = s.has_prev && s.prev <= 0 && diff > 0;
    const bool down = s.has_prev && s.prev >= 0 && diff < 0;
    s.prev = diff;
    s.has_prev = true;
    const int pos = ctx.position(b.symbol);
    if (up) {
      if (pos < 0) ctx.close(b.symbol, "ma-cross");
      if (ctx.position(b.symbol) == 0) ctx.buy(b.symbol, lots_, b.close, "ma-cross");
    } else if (down) {
      if (pos > 0) ctx.close(b.symbol, "ma-cross");
      if (allow_short_ && ctx.position(b.symbol) == 0) ctx.sell(b.symbol, lots_, b.close, "ma-cross");
    }
  }

 private:
  struct S {
    S(std::size_t f, std::size_t sl) : sf(f), ss(sl), ef(f), es(sl) {}
    Sma sf, ss;
    Ema ef, es;
    double prev = 0;
    bool has_prev = false;
  };
  std::size_t fast_, slow_;
  bool use_ema_;
  int lots_;
  bool allow_short_;
  std::map<std::string, S> st_;
};

// ---------------------------------------------------------------- Trendline breakout
struct Pivot {
  long idx;
  double price;
};

// Least-squares line y = a + b*x through the pivots (exact for two points).
struct Line {
  double a = 0, b = 0;
  double at(double x) const { return a + b * x; }
};
Line fit_line(const std::vector<Pivot>& pts) {
  const double n = static_cast<double>(pts.size());
  double sx = 0, sy = 0, sxx = 0, sxy = 0;
  for (const auto& p : pts) {
    const double x = static_cast<double>(p.idx);
    sx += x;
    sy += p.price;
    sxx += x * x;
    sxy += x * p.price;
  }
  const double den = n * sxx - sx * sx;
  Line l;
  l.b = den != 0 ? (n * sxy - sx * sy) / den : 0;
  l.a = (sy - l.b * sx) / n;
  return l;
}

// Detects swing highs/lows (pivot_k bars each side), fits a descending
// resistance line through the last `points` (2 or 3) pivot highs and buys when
// a bar closes above it by atr_buffer*ATR on volume >= vol_mult * average.
// With allow_short the mirror image (rising support through pivot lows) sells.
// Exits: ATR-multiple stop and target.
class TrendlineBreakout : public Strategy {
 public:
  explicit TrendlineBreakout(const Params& p)
      : k_(std::max(1, static_cast<int>(param(p, "pivot_k", 2)))),
        points_(std::clamp(static_cast<int>(param(p, "points", 2)), 2, 3)),
        lookback_(std::max<long>(static_cast<long>(param(p, "max_lookback", 80)), 2 * std::max(1, static_cast<int>(param(p, "pivot_k", 2))) + 2)),
        atr_period_(static_cast<std::size_t>(param(p, "atr_period", 14))),
        atr_buf_(param(p, "atr_buffer", 0.1)),
        vol_period_(static_cast<std::size_t>(param(p, "vol_period", 20))),
        vol_mult_(param(p, "vol_mult", 1.1)),
        stop_atr_(param(p, "stop_atr", 1.5)),
        target_atr_(param(p, "target_atr", 3.0)),
        lots_(lots_param(p)),
        allow_short_(param(p, "allow_short", 0) != 0) {}
  std::string name() const override { return "trendline_breakout"; }

  void on_tick(StrategyContext& ctx, const MarketTick& t) override {
    auto it = st_.find(t.symbol);
    if (it != st_.end()) it->second.br.check(ctx, t, "tl-exit");
  }

  void on_bar(StrategyContext& ctx, const Bar& b) override {
    auto it = st_.try_emplace(b.symbol, atr_period_, vol_period_).first;
    S& s = it->second;
    const bool vol_ok = s.vol.ready() && b.volume >= vol_mult_ * s.vol.value();
    s.vol.push(b.volume);
    s.atr.push(b);
    s.bars.push_back(b);
    const long n = s.base + static_cast<long>(s.bars.size()) - 1;  // absolute index of b
    const std::size_t sz = s.bars.size();

    // Confirm a pivot at n-k now that k bars followed it.
    if (sz >= static_cast<std::size_t>(2 * k_ + 1)) {
      const long c = n - k_;
      const Bar& cb = s.at(c);
      bool ph = true, pl = true;
      for (int j = 1; j <= k_; ++j) {
        if (!(cb.high > s.at(c - j).high) || !(cb.high >= s.at(c + j).high)) ph = false;
        if (!(cb.low < s.at(c - j).low) || !(cb.low <= s.at(c + j).low)) pl = false;
      }
      if (ph) s.highs.push_back({c, cb.high});
      if (pl) s.lows.push_back({c, cb.low});
    }
    while (!s.highs.empty() && s.highs.front().idx < n - lookback_) s.highs.erase(s.highs.begin());
    while (!s.lows.empty() && s.lows.front().idx < n - lookback_) s.lows.erase(s.lows.begin());
    while (static_cast<long>(s.bars.size()) > lookback_ + 2 * k_ + 4) {
      s.bars.pop_front();
      ++s.base;
    }

    if (!s.atr.ready() || sz < 2 || ctx.position(b.symbol) != 0) return;
    const double atr = s.atr.value();
    const double prev_close = s.bars[s.bars.size() - 2].close;

    if (static_cast<int>(s.highs.size()) >= points_ && vol_ok) {
      std::vector<Pivot> pts(s.highs.end() - points_, s.highs.end());
      bool desc = true;
      for (std::size_t i = 1; i < pts.size(); ++i)
        if (!(pts[i].price < pts[i - 1].price)) desc = false;
      const Line ln = fit_line(pts);
      if (desc && ln.b < 0 && pts.back().idx < n) {
        const double now_line = ln.at(static_cast<double>(n));
        const double prev_line = ln.at(static_cast<double>(n - 1));
        if (b.close > now_line + atr_buf_ * atr && prev_close <= prev_line) {
          if (ctx.buy(b.symbol, lots_, b.close, "tl-long").placed)
            s.br.set(true, b.close - stop_atr_ * atr, b.close + target_atr_ * atr);
          return;
        }
      }
    }
    if (allow_short_ && static_cast<int>(s.lows.size()) >= points_ && vol_ok) {
      std::vector<Pivot> pts(s.lows.end() - points_, s.lows.end());
      bool asc = true;
      for (std::size_t i = 1; i < pts.size(); ++i)
        if (!(pts[i].price > pts[i - 1].price)) asc = false;
      const Line ln = fit_line(pts);
      if (asc && ln.b > 0 && pts.back().idx < n) {
        const double now_line = ln.at(static_cast<double>(n));
        const double prev_line = ln.at(static_cast<double>(n - 1));
        if (b.close < now_line - atr_buf_ * atr && prev_close >= prev_line) {
          if (ctx.sell(b.symbol, lots_, b.close, "tl-short").placed)
            s.br.set(false, b.close + stop_atr_ * atr, b.close - target_atr_ * atr);
        }
      }
    }
  }

 private:
  struct S {
    S(std::size_t ap, std::size_t vp) : atr(ap), vol(vp) {}
    Atr atr;
    Sma vol;
    std::deque<Bar> bars;
    long base = 0;  // absolute index of bars.front()
    std::vector<Pivot> highs, lows;
    Bracket br;
    const Bar& at(long abs) const { return bars[static_cast<std::size_t>(abs - base)]; }
  };
  int k_, points_;
  long lookback_;
  std::size_t atr_period_;
  double atr_buf_;
  std::size_t vol_period_;
  double vol_mult_, stop_atr_, target_atr_;
  int lots_;
  bool allow_short_;
  std::map<std::string, S> st_;
};

// ---------------------------------------------------------------- Discretionary (simulated)
// Models an undisciplined trader: buys again soon after every exit, averages
// down (doubling) while losing, takes tiny profits and only capitulates on a
// big loss. When the RiskGate blocks it, it asks for an override with a reason.
class DiscretionaryTrader : public Strategy {
 public:
  explicit DiscretionaryTrader(const Params& p)
      : lots_(std::max(1, static_cast<int>(param(p, "lots", 2)))),
        cooldown_(static_cast<Seconds>(param(p, "cooldown", 20))),
        add_drop_(param(p, "add_drop_pct", 0.015)),
        max_adds_(static_cast<int>(param(p, "max_adds", 3))),
        tp_(param(p, "tp_pct", 0.01)),
        capitulate_(param(p, "capitulate_pct", 0.08)),
        retry_wait_(static_cast<Seconds>(param(p, "retry_wait", 30))),
        override_gap_(static_cast<Seconds>(param(p, "override_gap", 300))),
        override_on_block_(param(p, "override_on_block", 1) != 0) {}
  std::string name() const override { return "discretionary"; }

  void on_tick(StrategyContext& ctx, const MarketTick& t) override {
    S& s = st_[t.symbol];
    const int pos = ctx.position(t.symbol);
    if (pos == 0) {
      s.adds = 0;
      if (t.time - s.last_exit < cooldown_ || t.time - s.last_try < retry_wait_) return;
      s.last_try = t.time;
      SubmitOutcome o = ctx.buy(t.symbol, lots_, t.price, "disc-entry");
      if (!o.allowed && override_on_block_ && t.time - s.last_override >= override_gap_) {
        ctx.request_override("it has to bounce from here");
        s.last_override = t.time;
      }
      return;
    }
    const double avg = ctx.avg_price(t.symbol);
    if (avg <= 0) return;
    const double chg = t.price / avg - 1.0;
    if (chg >= tp_ || chg <= -capitulate_) {
      ctx.close(t.symbol, "disc-exit");
      s.last_exit = t.time;
    } else if (chg <= -add_drop_ * (s.adds + 1) && s.adds < max_adds_) {
      ++s.adds;  // average down, doubling
      ctx.buy(t.symbol, lots_ * (1 << s.adds), t.price, "disc-add");
    }
  }

 private:
  struct S {
    Seconds last_exit = std::numeric_limits<Seconds>::min() / 2;
    Seconds last_try = std::numeric_limits<Seconds>::min() / 2;
    Seconds last_override = std::numeric_limits<Seconds>::min() / 2;
    int adds = 0;
  };
  int lots_;
  Seconds cooldown_;
  double add_drop_;
  int max_adds_;
  double tp_, capitulate_;
  Seconds retry_wait_, override_gap_;
  bool override_on_block_;
  std::map<std::string, S> st_;
};

template <class T>
StrategyRegistry::Factory make() {
  return [](const Params& p) { return std::unique_ptr<Strategy>(new T(p)); };
}

}  // namespace

StrategyRegistry StrategyRegistry::with_builtins() {
  StrategyRegistry r;
  r.add({"orb",
         "Opening-range breakout: first range_seconds sets the range; bar close beyond it enters",
         {{"range_seconds", 900}, {"buffer_pct", 0.0}, {"target_r", 1.5}, {"lots", 1},
          {"allow_short", 0}, {"max_entries", 1}}},
        make<OrbStrategy>());
  r.add({"ma_cross",
         "Moving-average crossover on bar closes (SMA, or EMA with use_ema=1)",
         {{"fast", 5}, {"slow", 20}, {"use_ema", 0}, {"lots", 1}, {"allow_short", 0}}},
        make<MaCrossStrategy>());
  r.add({"trendline_breakout",
         "Pivot-based trendline (2-3 swing points) breakout with ATR buffer and volume filter",
         {{"pivot_k", 2}, {"points", 2}, {"max_lookback", 80}, {"atr_period", 14},
          {"atr_buffer", 0.1}, {"vol_period", 20}, {"vol_mult", 1.1}, {"stop_atr", 1.5},
          {"target_atr", 3.0}, {"lots", 1}, {"allow_short", 0}}},
        make<TrendlineBreakout>());
  r.add({"discretionary",
         "Simulated undisciplined trader: enters often, averages down, asks to override blocks",
         {{"lots", 2}, {"cooldown", 20}, {"add_drop_pct", 0.015}, {"max_adds", 3},
          {"tp_pct", 0.01}, {"capitulate_pct", 0.08}, {"retry_wait", 30}, {"override_gap", 300},
          {"override_on_block", 1}}},
        make<DiscretionaryTrader>());
  return r;
}

}  // namespace trendline::backtest
