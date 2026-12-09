#pragma once
#include <functional>
#include <string>

namespace trendline::stocko {

// All secrets come from the environment (or whatever the caller injects);
// nothing is hardcoded and nothing here is ever logged.
struct StockoConfig {
  std::string rest_base = "https://api.stocko.in";  // UAT: https://alphaapi.sasonline.in
  std::string ws_url = "wss://api.stocko.in/ws/v1/feeds";
  std::string account_id;          // trading account (client code) used in order calls
  std::string oauth_client_id;
  std::string oauth_client_secret;
  std::string redirect_uri;
  std::string access_token;        // optional pre-issued token (STOCKO_ACCESS_TOKEN)
  std::string algo_id;             // optional exchange-registered algo id
  std::string default_exchange = "NFO";
  std::string device = "WEB";
  double default_tick_size = 0.05;
  int http_timeout_ms = 10000;
  int max_place_attempts = 3;      // total POSTs per place_order (incl. the first)
  int max_get_attempts = 4;
  double order_rate_per_sec = 10;  // SEBI/broker limit
  long long user_order_id_start = 100000;
};

using EnvGetter = std::function<std::string(const std::string&)>;
EnvGetter real_env();
// STOCKO_BASE_URL, STOCKO_WS_URL, STOCKO_ACCOUNT_ID, STOCKO_OAUTH_CLIENT_ID,
// STOCKO_OAUTH_CLIENT_SECRET, STOCKO_REDIRECT_URI, STOCKO_ACCESS_TOKEN,
// STOCKO_ALGO_ID, STOCKO_DEFAULT_EXCHANGE.
StockoConfig config_from_env(const EnvGetter& get = real_env());

}  // namespace trendline::stocko
