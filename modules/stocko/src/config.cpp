#include "trendline/stocko/config.hpp"

#include <cstdlib>

namespace trendline::stocko {

EnvGetter real_env() {
  return [](const std::string& k) {
    const char* v = std::getenv(k.c_str());
    return v ? std::string(v) : std::string();
  };
}

StockoConfig config_from_env(const EnvGetter& get) {
  StockoConfig c;
  auto set = [&](const char* key, std::string& field) {
    std::string v = get(key);
    if (!v.empty()) field = v;
  };
  set("STOCKO_BASE_URL", c.rest_base);
  set("STOCKO_WS_URL", c.ws_url);
  set("STOCKO_ACCOUNT_ID", c.account_id);
  set("STOCKO_OAUTH_CLIENT_ID", c.oauth_client_id);
  set("STOCKO_OAUTH_CLIENT_SECRET", c.oauth_client_secret);
  set("STOCKO_REDIRECT_URI", c.redirect_uri);
  set("STOCKO_ACCESS_TOKEN", c.access_token);
  set("STOCKO_ALGO_ID", c.algo_id);
  set("STOCKO_DEFAULT_EXCHANGE", c.default_exchange);
  while (!c.rest_base.empty() && c.rest_base.back() == '/') c.rest_base.pop_back();
  return c;
}

}  // namespace trendline::stocko
