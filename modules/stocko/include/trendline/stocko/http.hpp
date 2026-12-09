#pragma once
// HTTP transport abstraction. The broker only ever talks to IHttpClient, so
// everything above it is testable with FakeHttpClient.
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace trendline::stocko {

using Headers = std::vector<std::pair<std::string, std::string>>;

struct HttpRequest {
  std::string method;  // "GET" "POST" "PUT" "DELETE"
  std::string url;     // absolute, https://host[:port]/path?query
  Headers headers;
  std::string body;
  int timeout_ms = 10000;
};

struct HttpResponse {
  int status = 0;     // 0 = transport failure (timeout, DNS, TLS, reset)
  std::string body;
  std::string error;  // transport failure description (never contains secrets)
  bool transport_failed() const { return status == 0; }
};

class IHttpClient {
 public:
  virtual ~IHttpClient() = default;
  virtual HttpResponse request(const HttpRequest& req) = 0;
};

struct ParsedUrl {
  bool ok = false;
  bool tls = true;
  std::string host;
  std::string port;
  std::string target;  // path + query, always starts with '/'
};
ParsedUrl parse_url(const std::string& url);

// Returns a copy of headers safe for logging (Authorization / token values masked).
Headers redact_headers(const Headers& h);

// Real client: Boost.Beast + OpenSSL, blocking, with connect/read/write timeouts
// (socket-level) of HttpRequest::timeout_ms. Verifies the server certificate.
class BeastHttpClient : public IHttpClient {
 public:
  HttpResponse request(const HttpRequest& req) override;
};

// Scripted client for tests. Routes match on method and a URL substring; the
// responses of a route are consumed in order and the last one repeats.
class FakeHttpClient : public IHttpClient {
 public:
  void add_route(const std::string& method, const std::string& url_contains,
                 std::vector<HttpResponse> responses) {
    std::lock_guard<std::mutex> lk(mu_);
    routes_.push_back({method, url_contains, std::move(responses), 0});
  }
  HttpResponse request(const HttpRequest& req) override {
    std::lock_guard<std::mutex> lk(mu_);
    log_.push_back(req);
    for (auto& r : routes_) {
      if (r.method == req.method && req.url.find(r.contains) != std::string::npos) {
        HttpResponse out = r.responses[r.next < r.responses.size() ? r.next : r.responses.size() - 1];
        ++r.next;
        return out;
      }
    }
    return HttpResponse{404, "{}", ""};
  }
  std::vector<HttpRequest> requests() const {
    std::lock_guard<std::mutex> lk(mu_);
    return log_;
  }
  int count(const std::string& method, const std::string& url_contains) const {
    std::lock_guard<std::mutex> lk(mu_);
    int n = 0;
    for (const auto& q : log_)
      if (q.method == method && q.url.find(url_contains) != std::string::npos) ++n;
    return n;
  }

 private:
  struct Route {
    std::string method, contains;
    std::vector<HttpResponse> responses;
    std::size_t next;
  };
  mutable std::mutex mu_;
  std::vector<Route> routes_;
  std::vector<HttpRequest> log_;
};

inline HttpResponse timeout_response() { return HttpResponse{0, "", "timeout"}; }

}  // namespace trendline::stocko
