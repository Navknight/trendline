#include "trendline/risk_gate.hpp"

#include <algorithm>
#include <cstdlib>

#include "trendline/ist_time.hpp"

namespace trendline {

double RiskGate::eff_max_daily_loss() const {
  if (expiry_day() && cfg_.expiry_max_daily_loss > 0)
    return std::min(cfg_.max_daily_loss, cfg_.expiry_max_daily_loss);
  return cfg_.max_daily_loss;
}

double RiskGate::eff_giveback() const {
  if (expiry_day() && cfg_.expiry_max_giveback_fraction > 0)
    return std::min(cfg_.max_giveback_fraction, cfg_.expiry_max_giveback_fraction);
  return cfg_.max_giveback_fraction;
}

int RiskGate::eff_max_trades() const {
  if (expiry_day() && cfg_.expiry_max_trades_per_day > 0)
    return std::min(cfg_.max_trades_per_day, cfg_.expiry_max_trades_per_day);
  return cfg_.max_trades_per_day;
}

int RiskGate::eff_max_lots() const {
  const int a = cfg_.max_open_lots;
  const int b = expiry_day() ? cfg_.expiry_max_open_lots : 0;
  if (a > 0 && b > 0) return std::min(a, b);
  return a > 0 ? a : b;  // 0 = unlimited
}

double RiskGate::floor() const {
  if (peak_pnl_ < cfg_.profit_lock_trigger) return -eff_max_daily_loss();
  return peak_pnl_ * (1.0 - eff_giveback());
}

void RiskGate::start_cooldown(const std::string& why, Seconds now) {
  day_locked_ = cfg_.lock_until_next_day;
  locked_until_ = day_locked_ ? ist::next_day_start(now) : now + cfg_.cooldown_seconds;
  lock_reason_ = why;
  override_ready_at_ = -1;
}

void RiskGate::reset_day() {
  day_pnl_ = 0;
  peak_pnl_ = 0;
  trades_today_ = 0;
  locked_until_ = 0;
  last_loss_at_ = -1;
  override_ready_at_ = -1;
  overrides_used_ = 0;
  lock_reason_.clear();
  open_lots_ = 0;
  last_entry_qty_ = 0;
  consecutive_losses_ = 0;
  expiry_day_ = false;
  day_locked_ = false;
}

void RiskGate::on_pnl(double day_pnl, Seconds now) {
  last_now_ = now;
  day_pnl_ = day_pnl;
  peak_pnl_ = std::max(peak_pnl_, day_pnl);
  if (locked(now)) return;  // already cooling down

  if (peak_pnl_ >= cfg_.profit_lock_trigger && day_pnl <= floor()) {
    start_cooldown("Profit protection: peak " + std::to_string(static_cast<long>(peak_pnl_)) +
                       ", now " + std::to_string(static_cast<long>(day_pnl)),
                   now);
  } else if (day_pnl <= -eff_max_daily_loss()) {
    start_cooldown(expiry_day() ? "Max daily loss reached (expiry-day limit)"
                                : "Max daily loss reached",
                   now);
  }
}

void RiskGate::on_trade_closed(double trade_pnl, Seconds now) {
  last_now_ = now;
  if (trade_pnl < 0) {
    last_loss_at_ = now;
    ++consecutive_losses_;
  } else {
    consecutive_losses_ = 0;
  }
}

bool RiskGate::request_override(const std::string& reason, Seconds now) {
  last_now_ = now;
  if (reason.empty()) return false;
  if (day_locked_ && locked(now) && !cfg_.allow_override_on_day_lock) return false;
  override_ready_at_ = now + cfg_.override_wait_seconds;
  return true;
}

Decision RiskGate::check(const OrderIntent& order, Seconds now) {
  last_now_ = now;
  if (order.reduces_position) return {true, ""};

  if (cfg_.expiry_day_mode && order.instrument.expiry > 0 &&
      ist::same_day(order.instrument.expiry, now))
    expiry_day_ = true;

  if (locked(now)) {
    if (override_ready_at_ >= 0 && now >= override_ready_at_) {
      ++overrides_used_;
      locked_until_ = 0;
      day_locked_ = false;
      override_ready_at_ = -1;
      peak_pnl_ = day_pnl_;  // fresh start: otherwise the next tick re-locks at once
      // fall through to the remaining rules
    } else {
      return {false, lock_reason_};
    }
  }
  if (cfg_.trading_window &&
      !ist::in_window(now, cfg_.entry_start_minute_ist, cfg_.entry_end_minute_ist))
    return {false, "Outside trading window (" + ist::format_minute(cfg_.entry_start_minute_ist) +
                       "-" + ist::format_minute(cfg_.entry_end_minute_ist) + " IST)"};
  if (trades_today_ >= eff_max_trades())
    return {false, expiry_day() && eff_max_trades() < cfg_.max_trades_per_day
                       ? "Max trades per day reached (expiry-day limit)"
                       : "Max trades per day reached"};
  if (last_loss_at_ >= 0 && now - last_loss_at_ < cfg_.reentry_after_loss_seconds)
    return {false, "Wait after a losing trade before re-entering"};

  if (cfg_.no_increase_after_loss && consecutive_losses_ > 0) {
    if (open_lots_ > 0) return {false, "No adding to open positions after a loss"};
    if (last_entry_qty_ > 0 && order.qty > last_entry_qty_)
      return {false, "No increase in position size after a loss"};
  }
  if (const int max_lots = eff_max_lots(); max_lots > 0) {
    const int lot = std::max(1, order.instrument.lot_size);
    const int lots = (std::abs(order.qty) + lot - 1) / lot;
    if (open_lots_ + lots > max_lots)
      return {false, "Max open lots exceeded (" + std::to_string(max_lots) + ")"};
  }
  return {true, ""};
}

RiskSnapshot RiskGate::snapshot(Seconds now) const {
  RiskSnapshot s;
  s.peak = peak_pnl_;
  s.floor = floor();
  s.pnl = day_pnl_;
  s.locked = locked(now);
  s.reason = s.locked ? lock_reason_ : "";
  s.cooldown_remaining = s.locked ? locked_until_ - now : 0;
  s.trades = trades_today_;
  s.overrides = overrides_used_;
  s.expiry_day = expiry_day();
  s.open_lots = open_lots_;
  s.override_pending = override_ready_at_ >= 0;
  s.override_ready_in = s.override_pending ? std::max<Seconds>(0, override_ready_at_ - now) : 0;
  return s;
}

}  // namespace trendline
