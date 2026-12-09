#include "trendline/order_pipeline.hpp"

#include <algorithm>
#include <cstdlib>

namespace trendline {

bool OrderPipeline::is_reducing(const OrderIntent& in) const {
  for (const auto& p : broker_.positions()) {
    if (p.instrument.token != in.instrument.token || p.net_qty == 0) continue;
    const bool opposite = (p.net_qty > 0) == (in.side == Side::Sell);
    return opposite && in.qty <= std::abs(p.net_qty);
  }
  return false;
}

SubmitResult OrderPipeline::submit(OrderIntent intent, Seconds now) {
  SubmitResult r;
  intent.reduces_position = is_reducing(intent);

  if (intent.type != OrderType::Limit)
    r.decision = {false, "Market orders are not allowed (limit orders only)"};
  else {
    int lots = 0;
    for (const auto& p : broker_.positions())
      lots += std::abs(p.net_qty) / std::max(1, p.instrument.lot_size);
    gate_.set_open_lots(lots);
    r.decision = gate_.check(intent, now);
  }

  if (r.decision.allowed) {
    PlaceResult pr = broker_.place_order(intent, now);
    r.order_id = pr.order_id;
    if (!pr.ok) r.broker_error = pr.error;
  }

  log_.append({now,
               "decision",
               {{"symbol", intent.instrument.symbol},
                {"side", intent.side == Side::Buy ? "BUY" : "SELL"},
                {"qty", std::to_string(intent.qty)},
                {"limit_price", std::to_string(intent.limit_price)},
                {"reduces_position", intent.reduces_position ? "true" : "false"},
                {"tag", intent.tag},
                {"allowed", r.decision.allowed ? "true" : "false"},
                {"reason", r.decision.reason},
                {"order_id", r.order_id},
                {"broker_error", r.broker_error}}});
  return r;
}

bool OrderPipeline::cancel(const std::string& order_id, Seconds now) {
  const bool ok = broker_.cancel_order(order_id, now);
  log_.append({now, "cancel", {{"order_id", order_id}, {"ok", ok ? "true" : "false"}}});
  return ok;
}

bool OrderPipeline::request_override(const std::string& reason, Seconds now) {
  const bool ok = gate_.request_override(reason, now);
  log_.append({now, "override_requested", {{"reason", reason}, {"accepted", ok ? "true" : "false"}}});
  return ok;
}

}  // namespace trendline
