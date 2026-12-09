#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "trendline/backtest/bars.hpp"
#include "trendline/types.hpp"

namespace trendline::backtest {

// Tunable parameters, name -> value, so a UI can expose them as sliders.
using Params = std::map<std::string, double>;
double param(const Params& p, const std::string& key, double fallback);

// What happened to an order the strategy asked for.
struct SubmitOutcome {
  bool allowed = false;  // passed the RiskGate (and pre-checks)
  bool placed = false;   // accepted by the broker
  std::string reason;    // block reason when !allowed
};

// Everything a strategy may do or see. Orders always flow through the
// OrderPipeline (and therefore the RiskGate); strategies never touch the broker.
// Note: on_fill may fire synchronously from inside buy()/sell()/close().
class StrategyContext {
 public:
  virtual ~StrategyContext() = default;
  virtual Seconds now() const = 0;
  virtual int lot_size() const = 0;
  virtual int position(const std::string& symbol) const = 0;       // signed units
  virtual double avg_price(const std::string& symbol) const = 0;   // of the open position
  virtual double last_price(const std::string& symbol) const = 0;  // 0 if unseen
  virtual double day_pnl() const = 0;                              // net, mark-to-market
  // Limit-only: price is derived from ref_price via aggressive_limit().
  virtual SubmitOutcome buy(const std::string& symbol, int lots, double ref_price,
                            const std::string& tag) = 0;
  virtual SubmitOutcome sell(const std::string& symbol, int lots, double ref_price,
                             const std::string& tag) = 0;
  // Flattens the symbol's position with an aggressive limit (never blocked by the gate).
  virtual SubmitOutcome close(const std::string& symbol, const std::string& tag) = 0;
  virtual bool request_override(const std::string& reason) = 0;
};

class Strategy {
 public:
  virtual ~Strategy() = default;
  virtual std::string name() const = 0;
  virtual void on_start(StrategyContext&) {}
  virtual void on_tick(StrategyContext&, const MarketTick&) {}
  virtual void on_bar(StrategyContext&, const Bar&) {}
  virtual void on_fill(StrategyContext&, const Fill&) {}
};

// Limit price that is effectively marketable: buys above / sells below the
// reference by `aggression` (fraction), rounded outward to `tick_size`.
double aggressive_limit(Side side, double ref_price, double aggression = 0.01,
                        double tick_size = 0.05);

struct StrategyInfo {
  std::string name;
  std::string description;
  Params defaults;  // every tunable with its default value
};

class StrategyRegistry {
 public:
  using Factory = std::function<std::unique_ptr<Strategy>(const Params&)>;

  void add(StrategyInfo info, Factory f);
  bool has(const std::string& name) const { return entries_.count(name) != 0; }
  // Defaults are merged under `overrides`. Returns nullptr for an unknown name.
  std::unique_ptr<Strategy> create(const std::string& name, const Params& overrides = {}) const;
  std::vector<StrategyInfo> list() const;  // sorted by name
  // Registry preloaded with: orb, ma_cross, trendline_breakout, discretionary.
  static StrategyRegistry with_builtins();

 private:
  struct Entry {
    StrategyInfo info;
    Factory factory;
  };
  std::map<std::string, Entry> entries_;
};

}  // namespace trendline::backtest
