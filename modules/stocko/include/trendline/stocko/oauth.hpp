#pragma once
#include <optional>
#include <string>

#include "trendline/stocko/config.hpp"
#include "trendline/stocko/http.hpp"
#include "trendline/types.hpp"

namespace trendline::stocko {

std::string base64_encode(const std::string& in);
std::string url_encode(const std::string& in);  // RFC 3986 unreserved kept

// <base>/oauth2/auth?client_id=..&redirect_uri=..&response_type=code&scope=orders%20holdings&state=..
std::string build_authorize_url(const StockoConfig& cfg, const std::string& state);

// POST <base>/oauth2/token, Basic auth, form body.
HttpRequest build_token_request(const StockoConfig& cfg, const std::string& code);

struct TokenResponse {
  bool ok = false;
  std::string access_token;
  long long expires_in = 0;
  std::string scope;
  std::string error;
};
TokenResponse parse_token_response(const HttpResponse& resp);

// Next 03:00 IST (UTC+5:30, no DST) strictly after `issued_at`, as unix seconds.
Seconds next_expiry_ist(Seconds issued_at);

// Holds the bearer token. Expires at the next 03:00 IST after issue (or earlier
// if the server's expires_in says so). When invalid, callers must surface
// `needs_login` instead of calling the API.
class TokenStore {
 public:
  void set(const std::string& token, Seconds issued_at, long long expires_in = 0);
  void invalidate() { token_.clear(); }
  bool is_valid(Seconds now) const { return !token_.empty() && now < expires_at_; }
  bool needs_login(Seconds now) const { return !is_valid(now); }
  const std::string& token() const { return token_; }  // never log this
  Seconds expires_at() const { return expires_at_; }

 private:
  std::string token_;
  Seconds expires_at_ = 0;
};

}  // namespace trendline::stocko
