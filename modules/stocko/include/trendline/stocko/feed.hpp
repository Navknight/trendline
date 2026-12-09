#pragma once
// WebSocket feed: pure decoder, message builders and reconnect state machine.
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "trendline/stocko/api.hpp"
#include "trendline/types.hpp"

namespace trendline::stocko {

// NSE=1 NFO=2 MCX=4 BSE=6 BFO=7; 0 if unknown. All divide prices by 100.
int exchange_code(const std::string& exchange);
double price_divisor(int exchange_code);

struct MarketFrame {
  int mode = 0;  // 1 marketdata, 2 compact (inferred from length), 3 snapquote
  int exchange = 0;
  Tick tick;           // token, ltp (rupees), time (unix s)
  bool has_ltp = false;  // false for snapquote (no LTP in that frame)
  double bid = 0, ask = 0, open = 0, high = 0, low = 0, close = 0;
  std::int64_t volume = 0, oi = 0;
};

struct DecodeError {
  std::string message;
};

using FeedMessage = std::variant<DecodeError, MarketFrame, StockoOrder, std::vector<TradeRecord>>;

// Big-endian binary decoder. Layouts follow docs/stocko/NOTES.md. Frames are
// dispatched on byte 0 (11/12 -> JSON from byte 5, 3 -> snapquote, 1 -> marketdata)
// and otherwise on length (42 -> compact; the compact mode byte is not documented).
FeedMessage decode_frame(std::string_view bytes);

std::string build_subscribe(const std::vector<std::pair<int, std::int64_t>>& exch_tokens,
                            const std::string& mode = "marketdata");
std::string build_unsubscribe(const std::vector<std::pair<int, std::int64_t>>& exch_tokens,
                              const std::string& mode = "marketdata");
std::string build_subscribe_updates(const std::string& client_id);
std::string build_heartbeat();

enum class FeedState { Idle, Connecting, Connected, Backoff };
enum class FeedAction { None, Connect, Close };

struct FeedSessionConfig {
  double heartbeat_interval = 9;  // docs: every 8-10 s
  double stale_timeout = 30;      // no frame this long while connected -> reconnect
  double backoff_initial = 1;
  double backoff_max = 30;
};

// Pure state machine, time injected (seconds). The transport layer calls
// on_connected / on_disconnected / on_frame and polls; poll() says whether to
// open or close the socket and appends outbound text messages (heartbeats).
class FeedSession {
 public:
  explicit FeedSession(FeedSessionConfig cfg = {}) : cfg_(cfg) {}

  void start(double now);  // Idle -> Connecting
  void stop();             // -> Idle (no more reconnects)
  FeedState state() const { return state_; }

  // Subscription registry (survives reconnects). Return the message to send now
  // (empty when not connected: it will be sent on the next connect).
  std::string subscribe_market(const std::vector<std::pair<int, std::int64_t>>& et,
                               const std::string& mode = "marketdata");
  std::string unsubscribe_market(const std::vector<std::pair<int, std::int64_t>>& et,
                                 const std::string& mode = "marketdata");
  std::string subscribe_updates(const std::string& client_id);

  // Returns the resubscribe messages to send immediately.
  std::vector<std::string> on_connected(double now);
  void on_disconnected(double now);  // failure or close -> Backoff
  void on_frame(double now);

  FeedAction poll(double now, std::vector<std::string>& outbound);
  double next_retry_at() const { return next_attempt_; }
  double current_backoff() const { return backoff_; }

 private:
  std::vector<std::string> resubscribe_messages() const;
  FeedSessionConfig cfg_;
  FeedState state_ = FeedState::Idle;
  double last_rx_ = 0, last_hb_ = 0, next_attempt_ = 0, backoff_ = 0;
  bool connect_requested_ = false;
  std::set<std::pair<std::string, std::pair<int, std::int64_t>>> market_subs_;  // (mode,(exch,token))
  std::set<std::string> update_subs_;
};

}  // namespace trendline::stocko
