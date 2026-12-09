#pragma once
// REST envelope parsing, request building and response mapping to core types.
// Pure functions: no I/O.
#include <optional>
#include <string>
#include <vector>

#include <boost/json.hpp>

#include "trendline/broker.hpp"
#include "trendline/stocko/http.hpp"
#include "trendline/types.hpp"

namespace trendline::stocko {

struct ApiResult {
  bool ok = false;
  int http_status = 0;
  long long error_code = 0;  // -1 transport failure, -2 unparseable body
  std::string message;
  boost::json::value data;   // `data` or `result`
};

enum class ErrorKind { None, Transport, Auth, StaticIp, RateLimited, Server, Client };

// Handles {status,message,data} and {error:{code,message},result}.
ApiResult parse_response(const HttpResponse& resp);
ErrorKind classify(const ApiResult& r);
std::string describe(const ApiResult& r);  // short, secret-free

// An order as the broker reports it, with the ids the core Order does not carry.
struct StockoOrder {
  Order order;
  std::string user_order_id;
  std::string exchange_order_id;
  std::string exchange;
};

struct PlacedIds {
  std::string oms_order_id;
  std::string user_order_id;
};

struct TradeRecord {
  Fill fill;
  std::string trade_id;
};

// Order JSON (REST order book row or mode-11 stream update; numbers may be strings).
StockoOrder parse_order_json(const boost::json::object& o);

std::optional<PlacedIds> parse_place(const ApiResult& r);
std::vector<StockoOrder> parse_orders(const ApiResult& r);
std::vector<TradeRecord> parse_trades(const ApiResult& r);
std::vector<TradeRecord> parse_trade_items(const boost::json::array& items);  // REST + mode 12
std::vector<Position> parse_positions(const ApiResult& r);
std::optional<Funds> parse_funds(const ApiResult& r);

// "" if valid, else a reason. LIMIT only; qty > 0 and a multiple of lot size;
// price > 0 and a multiple of tick size.
std::string validate_intent(const OrderIntent& intent, double tick_size);

std::string build_place_body(const OrderIntent& intent, const std::string& exchange,
                             const std::string& account_id, long long user_order_id,
                             const std::string& device, const std::string& algo_id);
std::string build_modify_body(const StockoOrder& existing, int new_qty, double new_price,
                              const std::string& account_id, const std::string& device);

std::string product_string(Product p);
std::string trim(const std::string& s);

}  // namespace trendline::stocko
