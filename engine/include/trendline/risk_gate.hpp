#pragma once
#include <cstdint>
#include <string>

#include "trendline/types.hpp"

namespace trendline {

struct RiskConfig {
  double profit_lock_trigger = 8000;     // arm the trailing floor once peak P&L reaches this
  double max_giveback_fraction = 0.30;   // floor = peak * (1 - fraction)
  double max_daily_loss = 15000;         // positive number; breach starts a cooldown
  int max_trades_per_day = 15;
  Seconds cooldown_seconds = 600;        // lockout on new entries after a breach
  Seconds reentry_after_loss_seconds = 300;
  Seconds override_wait_seconds = 120;   // friction: wait after requesting an override

  // ---- Optional rules. All are OFF by default (0 / false) so existing behaviour is unchanged.
  // Anti-averaging: after a losing trade, block entries larger than the last trade's size
  // and entries made while a position is still open.
  bool no_increase_after_loss = false;
  // Max open lots (existing + the new order). 0 = unlimited.
  int max_open_lots = 0;
  // Expiry-day mode: tighter limits on days when the traded contract expires (the gate
  // detects this from OrderIntent::instrument.expiry, or call set_expiry_day()).
  // The tighter of the normal and expiry value applies; 0 leaves a limit unchanged.
  bool expiry_day_mode = false;
  double expiry_max_daily_loss = 7500;
  int expiry_max_trades_per_day = 6;
  double expiry_max_giveback_fraction = 0.20;
  int expiry_max_open_lots = 0;
  // Trading-hours window (IST minutes since midnight). New entries are blocked outside
  // [entry_start_minute_ist, entry_end_minute_ist). Exits are never blocked.
  bool trading_window = false;
  int entry_start_minute_ist = 9 * 60 + 20;
  int entry_end_minute_ist = 15 * 60;
  // A breach lock lasts until 00:00 IST the next day instead of cooldown_seconds.
  bool lock_until_next_day = false;
  // If false (default) overrides are refused while a next-day lock is active.
  bool allow_override_on_day_lock = false;
};

// Read-only view of the gate for the UI.
struct RiskSnapshot {
  double peak = 0;
  double floor = 0;
  double pnl = 0;
  bool locked = false;
  std::string reason;            // lock reason, empty when not locked
  Seconds cooldown_remaining = 0;
  int trades = 0;
  int overrides = 0;
  // extras
  bool expiry_day = false;
  int open_lots = 0;
  bool override_pending = false;
  Seconds override_ready_in = 0;
};

struct Decision {
  bool allowed = true;
  std::string reason;  // human-readable, shown in the UI
};

class RiskGate {
 public:
  explicit RiskGate(RiskConfig cfg = {}) : cfg_(cfg) {}

  // Feed the current day mark-to-market P&L (realised + unrealised).
  void on_pnl(double day_pnl, Seconds now);
  // Call when a trade is closed, with its realised P&L.
  void on_trade_closed(double trade_pnl, Seconds now);
  void on_trade_opened(int qty = 0) {
    ++trades_today_;
    if (qty > 0) last_entry_qty_ = qty;
  }
  // Total open lots across positions (feeds the max_open_lots / anti-averaging rules).
  void set_open_lots(int lots) { open_lots_ = lots; }
  void set_expiry_day(bool v) { expiry_day_ = v; }
  // Clears all per-day state (call at the start of a new trading day).
  void reset_day();

  Decision check(const OrderIntent& order, Seconds now);

  // Friction: records the reason and starts the wait. Returns false if reason is empty.
  bool request_override(const std::string& reason, Seconds now);

  double peak_pnl() const { return peak_pnl_; }
  double floor() const;
  bool locked(Seconds now) const { return now < locked_until_; }
  int overrides_used() const { return overrides_used_; }
  bool expiry_day() const { return cfg_.expiry_day_mode && expiry_day_; }
  const RiskConfig& config() const { return cfg_; }
  // Uses the last timestamp the gate saw.
  RiskSnapshot snapshot() const { return snapshot(last_now_); }
  RiskSnapshot snapshot(Seconds now) const;

 private:
  void start_cooldown(const std::string& why, Seconds now);
  double eff_max_daily_loss() const;
  double eff_giveback() const;
  int eff_max_trades() const;
  int eff_max_lots() const;

  RiskConfig cfg_;
  double day_pnl_ = 0;
  double peak_pnl_ = 0;
  int trades_today_ = 0;
  Seconds locked_until_ = 0;
  Seconds last_loss_at_ = -1;
  Seconds override_ready_at_ = -1;
  int overrides_used_ = 0;
  std::string lock_reason_;
  int open_lots_ = 0;
  int last_entry_qty_ = 0;
  int consecutive_losses_ = 0;
  bool expiry_day_ = false;
  bool day_locked_ = false;
  Seconds last_now_ = 0;
};

}  // namespace trendline
