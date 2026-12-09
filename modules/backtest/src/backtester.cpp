#include "trendline/backtest/backtester.hpp"

#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <unordered_map>

#include "trendline/event_log.hpp"
#include "trendline/order_pipeline.hpp"
#include "trendline/pnl_tracker.hpp"

namespace trendline::backtest {

RiskConfig disabled_risk_config() {
  RiskConfig c;
  c.profit_lock_trigger = 1e18;
  c.max_giveback_fraction = 1.0;
  c.max_daily_loss = 1e18;
  c.max_trades_per_day = std::numeric_limits<int>::max();
  c.cooldown_seconds = 0;
  c.reentry_after_loss_seconds = 0;
  c.override_wait_seconds = 0;
  return c;
}

namespace {

// Counts pipeline decisions without storing every event.
class StatsLog : public IEventLog {
 public:
  RiskStats stats;
  void append(const Event& e) override {
    if (e.kind == "decision") {
      ++stats.decisions;
      if (e.get("allowed") != "true") {
        ++stats.blocked;
        ++stats.block_reasons[e.get("reason")];
      }
    } else if (e.kind == "override_requested" && e.get("accepted") == "true") {
      ++stats.overrides_requested;
    }
  }
};

Seconds floor_div(Seconds a, Seconds b) {
  Seconds q = a / b;
  if (a % b != 0 && a < 0) --q;
  return q;
}

// One trading day: fresh broker + gate + tracker + strategy; also the
// StrategyContext handed to the strategy.
class Session : public StrategyContext {
 public:
  Session(const BacktestConfig& cfg, const StrategyRegistry& reg,
          std::unordered_map<std::string, std::int64_t>& tokens, std::vector<TradeRecord>& trades,
          StatsLog& log)
      : cfg_(cfg),
        tokens_(tokens),
        trades_(trades),
        broker_(cfg.paper),
        gate_(cfg.use_risk_gate ? cfg.risk : disabled_risk_config()),
        pnl_(broker_, gate_),
        pipe_(gate_, broker_, log) {
    strategy_ = reg.create(cfg.strategy, cfg.params);
    if (!strategy_) throw std::invalid_argument("unknown strategy: " + cfg.strategy);
    broker_.subscribe_fills([this](const Fill& f) { on_fill(f); });
  }

  void start() { strategy_->on_start(*this); }

  void on_tick(const MarketTick& t, std::int64_t token) {
    now_ = t.time;
    broker_.feed_tick({token, t.price, t.time});
    last_[t.symbol] = t.price;
    strategy_->on_tick(*this, t);
    if (auto bar = aggs_.on_tick(t)) strategy_->on_bar(*this, *bar);
  }

  void square_off(Seconds now) {
    now_ = now;
    for (const auto& p : broker_.positions())
      if (p.net_qty != 0) close(p.instrument.symbol, "eod-square-off");
  }

  double day_pnl() const override { return pnl_.day_pnl(); }
  int overrides_used() const { return gate_.overrides_used(); }
  int fills() const { return fills_; }

  // --- StrategyContext
  Seconds now() const override { return now_; }
  int lot_size() const override { return cfg_.lot_size; }
  int position(const std::string& s) const override {
    const Position* p = find_pos(s);
    return p ? p->net_qty : 0;
  }
  double avg_price(const std::string& s) const override {
    const Position* p = find_pos(s);
    return p ? p->avg_price : 0;
  }
  double last_price(const std::string& s) const override {
    auto it = last_.find(s);
    return it == last_.end() ? 0 : it->second;
  }
  SubmitOutcome buy(const std::string& s, int lots, double ref, const std::string& tag) override {
    return submit(s, Side::Buy, lots * cfg_.lot_size, ref, tag);
  }
  SubmitOutcome sell(const std::string& s, int lots, double ref, const std::string& tag) override {
    return submit(s, Side::Sell, lots * cfg_.lot_size, ref, tag);
  }
  SubmitOutcome close(const std::string& s, const std::string& tag) override {
    const int q = position(s);
    if (q == 0) return {true, false, "flat"};
    const double ref = last_price(s) > 0 ? last_price(s) : avg_price(s);
    return submit(s, q > 0 ? Side::Sell : Side::Buy, std::abs(q), ref, tag);
  }
  bool request_override(const std::string& reason) override {
    return pipe_.request_override(reason, now_);
  }

 private:
  const Position* find_pos(const std::string& s) const {
    auto it = tokens_.find(s);
    if (it == tokens_.end()) return nullptr;
    // PaperBroker::positions() returns a copy; cache per call site is not needed
    // for correctness, only strategies' occasional queries use this.
    cache_ = broker_.positions();
    for (const auto& p : cache_)
      if (p.instrument.token == it->second) return &p;
    return nullptr;
  }

  SubmitOutcome submit(const std::string& s, Side side, int qty, double ref, const std::string& tag) {
    auto it = tokens_.find(s);
    if (it == tokens_.end() || qty <= 0 || ref <= 0) return {false, false, "bad order"};
    OrderIntent in;
    in.instrument.symbol = s;
    in.instrument.token = it->second;
    in.instrument.lot_size = cfg_.lot_size;
    in.side = side;
    in.qty = qty;
    in.limit_price = aggressive_limit(side, ref, cfg_.aggression);
    in.type = OrderType::Limit;
    in.tag = tag;
    SubmitResult r = pipe_.submit(in, now_);
    SubmitOutcome o;
    o.allowed = r.decision.allowed;
    o.placed = r.decision.allowed && !r.order_id.empty() && r.broker_error.empty();
    o.reason = r.decision.allowed ? r.broker_error : r.decision.reason;
    return o;
  }

  void on_fill(const Fill& f) {
    ++fills_;
    TradeAcc& a = acc_[f.instrument.symbol];
    if (!a.open) {
      a.open = true;
      a.open_time = f.time;
      a.pnl = 0;
    }
    a.pnl += f.realised_pnl - f.costs;
    if (position(f.instrument.symbol) == 0) {
      trades_.push_back({f.instrument.symbol, a.open_time, f.time, a.pnl});
      a.open = false;
    }
    strategy_->on_fill(*this, f);
  }

  struct TradeAcc {
    bool open = false;
    Seconds open_time = 0;
    double pnl = 0;
  };

  const BacktestConfig& cfg_;
  std::unordered_map<std::string, std::int64_t>& tokens_;
  std::vector<TradeRecord>& trades_;
  PaperBroker broker_;
  RiskGate gate_;
  PnlTracker pnl_;
  OrderPipeline pipe_;
  std::unique_ptr<Strategy> strategy_;
  BarAggregator aggs_{60};
  std::unordered_map<std::string, double> last_;
  std::unordered_map<std::string, TradeAcc> acc_;
  mutable std::vector<Position> cache_;
  Seconds now_ = 0;
  int fills_ = 0;

 public:
  void set_bar_seconds(Seconds s) { aggs_ = BarAggregator(s); }
};

}  // namespace

BacktestResult run_backtest(const std::vector<MarketTick>& ticks, const BacktestConfig& cfg,
                            const StrategyRegistry& registry) {
  BacktestResult res;
  res.risk_gate_enabled = cfg.use_risk_gate;
  res.ticks = ticks.size();
  if (!registry.has(cfg.strategy)) throw std::invalid_argument("unknown strategy: " + cfg.strategy);

  std::unordered_map<std::string, std::int64_t> tokens;
  std::vector<std::int64_t> tok(ticks.size());
  for (std::size_t i = 0; i < ticks.size(); ++i) {
    auto it = tokens.try_emplace(ticks[i].symbol, static_cast<std::int64_t>(tokens.size()) + 1).first;
    tok[i] = it->second;
  }

  StatsLog log;
  const Seconds day_len = 86400;
  double base_equity = cfg.starting_equity;
  std::vector<double> day_end_equity{cfg.starting_equity};
  std::size_t i = 0;
  while (i < ticks.size()) {
    const Seconds day = floor_div(ticks[i].time + cfg.tz_offset, day_len);
    std::size_t j = i;
    while (j < ticks.size() && floor_div(ticks[j].time + cfg.tz_offset, day_len) == day) ++j;

    Session s(cfg, registry, tokens, res.trades, log);
    s.set_bar_seconds(cfg.bar_seconds);
    s.start();
    Seconds next_sample = ticks[i].time;
    for (std::size_t k = i; k < j; ++k) {
      s.on_tick(ticks[k], tok[k]);
      if (ticks[k].time >= next_sample) {
        res.curve.push_back({ticks[k].time, base_equity + s.day_pnl()});
        next_sample = ticks[k].time + std::max<Seconds>(1, cfg.curve_interval);
      }
    }
    if (cfg.square_off_eod) s.square_off(ticks[j - 1].time);
    const double day_pnl = s.day_pnl();
    base_equity += day_pnl;
    res.daily_pnl.push_back(day_pnl);
    res.curve.push_back({ticks[j - 1].time, base_equity});
    day_end_equity.push_back(base_equity);
    res.risk.overrides_used += s.overrides_used();
    res.fills += s.fills();
    ++res.days;
    i = j;
  }
  const int used = res.risk.overrides_used;
  res.risk = log.stats;
  res.risk.overrides_used = used;

  std::vector<double> rets;
  double ppy;
  if (res.days >= 2) {
    for (std::size_t d = 1; d < day_end_equity.size(); ++d)
      rets.push_back(day_end_equity[d - 1] != 0 ? day_end_equity[d] / day_end_equity[d - 1] - 1 : 0);
    ppy = 252;
  } else {
    rets = returns_from_curve(res.curve);
    ppy = 252.0 * static_cast<double>(std::max<std::size_t>(1, rets.size()));
  }
  res.metrics = compute_metrics(res.trades, res.curve, rets, ppy, cfg.starting_equity);
  return res;
}

GuardComparison compare_guard(const std::vector<MarketTick>& ticks, BacktestConfig cfg,
                              const StrategyRegistry& registry) {
  GuardComparison c;
  cfg.use_risk_gate = true;
  c.with_guard = run_backtest(ticks, cfg, registry);
  cfg.use_risk_gate = false;
  c.without_guard = run_backtest(ticks, cfg, registry);
  c.pnl_saved = c.with_guard.metrics.total_pnl - c.without_guard.metrics.total_pnl;
  c.drawdown_saved = c.without_guard.metrics.max_drawdown - c.with_guard.metrics.max_drawdown;
  return c;
}

}  // namespace trendline::backtest
