#pragma once
#include <cstdint>
#include <string>

namespace trendline {

// All times are unix seconds, injected by the caller.
using Seconds = std::int64_t;

enum class OptionType { None, Call, Put };
enum class Side { Buy, Sell };
// SEBI retail-algo rules: limit orders only. MARKET exists so callers can
// express it, but the pipeline and brokers reject it.
enum class OrderType { Limit, Market };
enum class Product { Intraday, Normal };
enum class OrderStatus { Open, Filled, Cancelled, Rejected };

struct Instrument {
  std::string symbol;       // e.g. "NIFTY26DEC24500CE"
  std::int64_t token = 0;   // broker/exchange instrument token
  int lot_size = 1;
  Seconds expiry = 0;       // 0 for non-derivatives
  double strike = 0;
  OptionType option_type = OptionType::None;
};

// Quantity is in units (contracts), a multiple of lot_size.
struct OrderIntent {
  Instrument instrument;
  Side side = Side::Buy;
  int qty = 0;
  double limit_price = 0;
  OrderType type = OrderType::Limit;
  Product product = Product::Intraday;
  bool reduces_position = false;  // exits/square-offs are never blocked
  std::string tag;                // algo-id / strategy tag
};

struct Order {
  std::string id;
  OrderIntent intent;
  OrderStatus status = OrderStatus::Open;
  int filled_qty = 0;
  double avg_fill_price = 0;
  std::string reject_reason;
  Seconds placed_at = 0;
};

struct Fill {
  std::string order_id;
  Instrument instrument;
  Side side = Side::Buy;
  int qty = 0;
  double price = 0;
  Seconds time = 0;
  double costs = 0;         // brokerage + STT for this fill
  double realised_pnl = 0;  // gross realised on the closed part of this fill
  int closed_qty = 0;       // portion that reduced an existing position
  bool opened_trade = false;  // position was flat before this fill
};

struct Position {
  Instrument instrument;
  int net_qty = 0;  // signed: >0 long, <0 short
  double avg_price = 0;
  double realised = 0;  // gross realised
  double fees = 0;      // cumulative costs
  double last_price = 0;

  double unrealised() const { return net_qty * (last_price - avg_price); }
  double net_pnl() const { return realised - fees + unrealised(); }
};

struct Tick {
  std::int64_t token = 0;
  double ltp = 0;
  Seconds time = 0;
};

}  // namespace trendline
