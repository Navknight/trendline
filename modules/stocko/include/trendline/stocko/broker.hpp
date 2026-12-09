#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "trendline/broker.hpp"
#include "trendline/stocko/api.hpp"
#include "trendline/stocko/config.hpp"
#include "trendline/stocko/http.hpp"
#include "trendline/stocko/instruments.hpp"
#include "trendline/stocko/limiter.hpp"
#include "trendline/stocko/oauth.hpp"

namespace trendline::stocko {

// Injected time sources so tests never sleep.
struct Clocks {
  std::function<double()> mono;       // monotonic seconds (limiter, backoff)
  std::function<Seconds()> wall;      // unix seconds (token expiry)
  std::function<void(double)> sleep;  // blocks for n seconds
  static Clocks real();
};

class StockoBroker : public IBroker {
 public:
  StockoBroker(StockoConfig cfg, IHttpClient& http, Clocks clocks = Clocks::real(),
               std::shared_ptr<const InstrumentIndex> instruments = nullptr);

  // --- IBroker ---
  // Rejects MARKET, bad lot/tick, and returns error "needs_login" without touching
  // the network when the token is missing/expired. On timeout/5xx the order book
  // is queried for the same user_order_id before anything is resent.
  PlaceResult place_order(const OrderIntent& intent, Seconds now) override;
  bool cancel_order(const std::string& order_id, Seconds now) override;
  std::vector<Position> positions() const override;
  std::vector<Order> order_book() const override;  // pending + completed
  Funds funds() const override;
  void subscribe_ticks(TickCallback cb) override;
  void subscribe_fills(FillCallback cb) override;

  // --- Stocko specifics ---
  PlaceResult modify_order(const std::string& order_id, int new_qty, double new_price, Seconds now);
  std::vector<Fill> trade_book() const;
  std::string authorize_url(const std::string& state) const;
  // Exchanges the redirect `code` for a token and stores it.
  bool login_with_code(const std::string& code, std::string* error = nullptr);
  void set_access_token(const std::string& token, Seconds issued_at, long long expires_in = 0);
  bool needs_login(Seconds now) const;
  std::string last_error() const;
  // Feed hook: decode a binary frame and dispatch ticks / fills to subscribers.
  // Trade updates are de-duplicated by trade_id.
  void handle_frame(std::string_view bytes);

 private:
  struct Reply {
    ApiResult api;
    bool gave_up = false;
  };
  HttpRequest make_request(const std::string& method, const std::string& path_query,
                           const std::string& body = "") const;
  // Idempotent call with 429/5xx/transport backoff; invalidates the token on 401.
  ApiResult call_idempotent(const std::string& method, const std::string& path_query,
                            const std::string& body = "") const;
  void acquire_order_slot() const;
  double backoff_for(int attempt) const;
  // nullopt = lookup failed (unknown); inner nullopt = definitely not present.
  std::optional<std::optional<StockoOrder>> find_by_user_order_id(const std::string& uid) const;
  std::vector<StockoOrder> fetch_orders(bool* ok) const;
  std::string exchange_for(const Instrument& ins) const;
  double tick_for(const Instrument& ins) const;
  void set_error(const std::string& e) const;

  StockoConfig cfg_;
  IHttpClient& http_;
  Clocks clk_;
  std::shared_ptr<const InstrumentIndex> instruments_;
  mutable std::mutex mu_;  // guards tokens_, limiter_, err_, callbacks, ids
  mutable TokenStore tokens_;
  mutable TokenBucket limiter_;
  mutable std::string err_;
  long long next_user_order_id_;
  std::vector<TickCallback> tick_cbs_;
  std::vector<FillCallback> fill_cbs_;
  std::vector<std::string> seen_trades_;
};

}  // namespace trendline::stocko
