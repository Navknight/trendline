#include "trendline/stocko/oauth.hpp"

#include <boost/json.hpp>
#include <algorithm>
#include <cctype>

namespace trendline::stocko {
namespace json = boost::json;

std::string base64_encode(const std::string& in) {
  static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  std::size_t i = 0;
  while (i + 2 < in.size()) {
    unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8) |
                 static_cast<unsigned char>(in[i + 2]);
    out += {tbl[v >> 18], tbl[(v >> 12) & 63], tbl[(v >> 6) & 63], tbl[v & 63]};
    i += 3;
  }
  if (i + 1 == in.size()) {
    unsigned v = static_cast<unsigned char>(in[i]) << 16;
    out += {tbl[v >> 18], tbl[(v >> 12) & 63], '=', '='};
  } else if (i + 2 == in.size()) {
    unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8);
    out += {tbl[v >> 18], tbl[(v >> 12) & 63], tbl[(v >> 6) & 63], '='};
  }
  return out;
}

std::string url_encode(const std::string& in) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : in) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 15]);
    }
  }
  return out;
}

std::string build_authorize_url(const StockoConfig& cfg, const std::string& state) {
  std::string u = cfg.rest_base + "/oauth2/auth?client_id=" + url_encode(cfg.oauth_client_id) +
                  "&redirect_uri=" + url_encode(cfg.redirect_uri) +
                  "&response_type=code&scope=orders%20holdings";
  if (!state.empty()) u += "&state=" + url_encode(state);
  return u;
}

HttpRequest build_token_request(const StockoConfig& cfg, const std::string& code) {
  HttpRequest r;
  r.method = "POST";
  r.url = cfg.rest_base + "/oauth2/token";
  r.headers = {{"Authorization", "Basic " + base64_encode(cfg.oauth_client_id + ":" + cfg.oauth_client_secret)},
               {"Content-Type", "application/x-www-form-urlencoded"},
               {"Accept", "application/json"}};
  r.body = "grant_type=authorization_code&code=" + url_encode(code) +
           "&redirect_uri=" + url_encode(cfg.redirect_uri);
  r.timeout_ms = cfg.http_timeout_ms;
  return r;
}

TokenResponse parse_token_response(const HttpResponse& resp) {
  TokenResponse t;
  if (resp.transport_failed()) {
    t.error = "transport: " + resp.error;
    return t;
  }
  boost::system::error_code ec;
  json::value v = json::parse(resp.body, ec);
  if (ec || !v.is_object()) {
    t.error = "token endpoint returned non-JSON (HTTP " + std::to_string(resp.status) + ")";
    return t;
  }
  const auto& o = v.as_object();
  auto tok = o.if_contains("access_token");
  if (resp.status / 100 == 2 && tok && tok->is_string() && !tok->as_string().empty()) {
    t.ok = true;
    t.access_token = std::string(tok->as_string());
    if (auto e = o.if_contains("expires_in")) {
      if (e->is_int64()) t.expires_in = e->as_int64();
      else if (e->is_uint64()) t.expires_in = static_cast<long long>(e->as_uint64());
      else if (e->is_double()) t.expires_in = static_cast<long long>(e->as_double());
    }
    if (auto s = o.if_contains("scope"); s && s->is_string()) t.scope = std::string(s->as_string());
    return t;
  }
  std::string msg;
  for (const char* k : {"error_description", "message", "error"})
    if (auto m = o.if_contains(k); m && m->is_string()) {
      msg = std::string(m->as_string());
      break;
    }
  t.error = "token exchange failed (HTTP " + std::to_string(resp.status) + ")" + (msg.empty() ? "" : ": " + msg);
  return t;
}

Seconds next_expiry_ist(Seconds issued_at) {
  constexpr Seconds kIst = 19800, kDay = 86400, kThree = 3 * 3600;
  Seconds t = issued_at + kIst;
  Seconds day = t >= 0 ? t / kDay : -((-t + kDay - 1) / kDay);
  Seconds exp = day * kDay + kThree;
  if (t >= exp) exp += kDay;
  return exp - kIst;
}

void TokenStore::set(const std::string& token, Seconds issued_at, long long expires_in) {
  token_ = token;
  expires_at_ = next_expiry_ist(issued_at);
  if (expires_in > 0) expires_at_ = std::min<Seconds>(expires_at_, issued_at + expires_in);
}

}  // namespace trendline::stocko
