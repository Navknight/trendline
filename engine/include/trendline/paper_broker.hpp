#pragma once
#include <map>
#include <string>
#include <vector>

#include "trendline/broker.hpp"

namespace trendline {

struct PaperConfig {
  double starting_cash = 500000;
  double brokerage_per_order = 20;  // flat, charged when an order fills
  double stt_sell_rate = 0.001;     // fraction of sell-side premium turnover
  double slippage_points = 0.05;    // adverse price move per unit, capped by the limit
};

// Simulated broker. Limit orders fill when a fed tick crosses the limit
// (buy: ltp <= limit, sell: ltp >= limit); an order that is already
// marketable against the last tick fills on placement.
class PaperBroker : public IBroker {
 public:
  explicit PaperBroker(PaperConfig cfg = {}) : cfg_(cfg), cash_(cfg.starting_cash) {}

  PlaceResult place_order(const OrderIntent& intent, Seconds now) override;
  bool cancel_order(const std::string& order_id, Seconds now) override;
  std::vector<Position> positions() const override;
  std::vector<Order> order_book() const override;
  Funds funds() const override;
  void subscribe_ticks(TickCallback cb) override { tick_cbs_.push_back(std::move(cb)); }
  void subscribe_fills(FillCallback cb) override { fill_cbs_.push_back(std::move(cb)); }

  // Drive the simulation: updates marks, matches resting orders, then notifies subscribers.
  void feed_tick(const Tick& tick);

  double realised_net() const;  // realised minus costs, all instruments

 private:
  bool crosses(const Order& o, double ltp) const;
  void fill(Order& o, double ltp, Seconds now);
  void apply_to_position(Fill& f);  // also fills f.realised_pnl, closed_qty, opened_trade

  PaperConfig cfg_;
  double cash_;
  std::vector<Order> orders_;
  std::map<std::int64_t, Position> positions_;
  std::map<std::int64_t, double> last_price_;
  std::vector<TickCallback> tick_cbs_;
  std::vector<FillCallback> fill_cbs_;
  int next_id_ = 1;
};

}  // namespace trendline
