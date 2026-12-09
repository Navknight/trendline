#pragma once
#include <map>

#include "trendline/broker.hpp"
#include "trendline/risk_gate.hpp"

namespace trendline {

// Day mark-to-market tracker. Subscribes to the broker's ticks and fills and
// feeds RiskGate::on_pnl / on_trade_closed / on_trade_opened. Must outlive
// neither the broker nor the gate.
class PnlTracker {
 public:
  PnlTracker(IBroker& broker, RiskGate& gate);

  // Realised (net of costs) + unrealised at the latest tick prices.
  double day_pnl() const;
  double peak_pnl() const { return peak_; }

 private:
  IBroker& broker_;
  RiskGate& gate_;
  std::map<std::int64_t, double> ltp_;
  double peak_ = 0;
};

}  // namespace trendline
