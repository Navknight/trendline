#include "trendline/paper_broker.hpp"

#include <algorithm>
#include <cstdlib>

namespace trendline {

bool PaperBroker::crosses(const Order& o, double ltp) const {
  return o.intent.side == Side::Buy ? ltp <= o.intent.limit_price : ltp >= o.intent.limit_price;
}

PlaceResult PaperBroker::place_order(const OrderIntent& in, Seconds now) {
  Order o;
  o.id = "PB-" + std::to_string(next_id_++);
  o.intent = in;
  o.placed_at = now;

  auto reject = [&](const std::string& why) {
    o.status = OrderStatus::Rejected;
    o.reject_reason = why;
    orders_.push_back(o);
    return PlaceResult{false, o.id, why};
  };
  if (in.type != OrderType::Limit) return reject("Only limit orders are allowed");
  if (in.qty <= 0) return reject("Quantity must be positive");
  if (in.instrument.lot_size > 0 && in.qty % in.instrument.lot_size != 0)
    return reject("Quantity must be a multiple of lot size");
  if (in.limit_price <= 0) return reject("Limit price must be positive");

  orders_.push_back(o);
  auto it = last_price_.find(in.instrument.token);
  if (it != last_price_.end() && crosses(orders_.back(), it->second))
    fill(orders_.back(), it->second, now);
  return {true, o.id, ""};
}

bool PaperBroker::cancel_order(const std::string& id, Seconds) {
  for (auto& o : orders_) {
    if (o.id == id && o.status == OrderStatus::Open) {
      o.status = OrderStatus::Cancelled;
      return true;
    }
  }
  return false;
}

void PaperBroker::apply_to_position(Fill& f) {
  Fill& out = f;
  Position& p = positions_[f.instrument.token];
  if (p.instrument.token == 0) p.instrument = f.instrument;
  const int delta = f.side == Side::Buy ? f.qty : -f.qty;
  const bool adding = p.net_qty == 0 || (p.net_qty > 0) == (delta > 0);
  if (adding) {
    out.opened_trade = p.net_qty == 0;
    const int abs_old = std::abs(p.net_qty);
    p.avg_price = (p.avg_price * abs_old + f.price * f.qty) / (abs_old + f.qty);
    p.net_qty += delta;
  } else {
    const int closed = std::min(f.qty, std::abs(p.net_qty));
    const int sign = p.net_qty > 0 ? 1 : -1;
    out.closed_qty = closed;
    out.realised_pnl = sign * closed * (f.price - p.avg_price);
    p.realised += out.realised_pnl;
    p.net_qty += delta;
    if (p.net_qty == 0) {
      p.avg_price = 0;
    } else if ((p.net_qty > 0) != (sign > 0)) {  // flipped: remainder opens a new trade
      p.avg_price = f.price;
      out.opened_trade = true;
    }
  }
  p.fees += f.costs;
  p.last_price = f.price;
  cash_ += out.realised_pnl - f.costs;
}

void PaperBroker::fill(Order& o, double ltp, Seconds now) {
  const bool buy = o.intent.side == Side::Buy;
  const double px = buy ? std::min(o.intent.limit_price, ltp + cfg_.slippage_points)
                        : std::max(o.intent.limit_price, ltp - cfg_.slippage_points);
  Fill f;
  f.order_id = o.id;
  f.instrument = o.intent.instrument;
  f.side = o.intent.side;
  f.qty = o.intent.qty;
  f.price = px;
  f.time = now;
  f.costs = cfg_.brokerage_per_order + (buy ? 0.0 : cfg_.stt_sell_rate * px * f.qty);

  o.status = OrderStatus::Filled;
  o.filled_qty = f.qty;
  o.avg_fill_price = px;
  apply_to_position(f);
  for (auto& cb : fill_cbs_) cb(f);
}

void PaperBroker::feed_tick(const Tick& t) {
  last_price_[t.token] = t.ltp;
  auto pit = positions_.find(t.token);
  if (pit != positions_.end()) pit->second.last_price = t.ltp;
  // Index loop: callbacks may place orders and grow orders_.
  for (std::size_t i = 0; i < orders_.size(); ++i) {
    Order& o = orders_[i];
    if (o.status == OrderStatus::Open && o.intent.instrument.token == t.token && crosses(o, t.ltp))
      fill(o, t.ltp, t.time);
  }
  for (auto& cb : tick_cbs_) cb(t);
}

std::vector<Position> PaperBroker::positions() const {
  std::vector<Position> v;
  for (const auto& [tok, p] : positions_) v.push_back(p);
  return v;
}

std::vector<Order> PaperBroker::order_book() const { return orders_; }

double PaperBroker::realised_net() const {
  double r = 0;
  for (const auto& [tok, p] : positions_) r += p.realised - p.fees;
  return r;
}

Funds PaperBroker::funds() const {
  Funds f;
  for (const auto& [tok, p] : positions_) f.used_margin += std::abs(p.net_qty) * p.avg_price;
  f.available = cash_ - f.used_margin;
  return f;
}

}  // namespace trendline
