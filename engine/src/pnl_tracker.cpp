#include "trendline/pnl_tracker.hpp"

#include <algorithm>

namespace trendline {

PnlTracker::PnlTracker(IBroker& broker, RiskGate& gate) : broker_(broker), gate_(gate) {
  broker_.subscribe_fills([this](const Fill& f) {
    if (f.opened_trade) gate_.on_trade_opened();
    if (f.closed_qty > 0) gate_.on_trade_closed(f.realised_pnl - f.costs, f.time);
  });
  broker_.subscribe_ticks([this](const Tick& t) {
    ltp_[t.token] = t.ltp;
    const double pnl = day_pnl();
    peak_ = std::max(peak_, pnl);
    gate_.on_pnl(pnl, t.time);
  });
}

double PnlTracker::day_pnl() const {
  double total = 0;
  for (const auto& p : broker_.positions()) {
    auto it = ltp_.find(p.instrument.token);
    const double mark = it != ltp_.end() ? it->second : p.last_price;
    total += p.realised - p.fees + p.net_qty * (mark - p.avg_price);
  }
  return total;
}

}  // namespace trendline
