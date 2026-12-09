#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>
#include <openssl/ssl.h>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <sys/time.h>
#endif

#include <cctype>

#include "trendline/stocko/http.hpp"

namespace trendline::stocko {
namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
namespace ssl = net::ssl;

ParsedUrl parse_url(const std::string& url) {
  ParsedUrl p;
  std::string rest;
  if (url.rfind("https://", 0) == 0) {
    p.tls = true;
    rest = url.substr(8);
  } else if (url.rfind("http://", 0) == 0) {
    p.tls = false;
    rest = url.substr(7);
  } else {
    return p;
  }
  auto slash = rest.find_first_of("/?");
  std::string hostport = rest.substr(0, slash);
  p.target = slash == std::string::npos ? "/" : rest.substr(slash);
  if (p.target[0] == '?') p.target = "/" + p.target;
  auto colon = hostport.rfind(':');
  if (colon != std::string::npos) {
    p.host = hostport.substr(0, colon);
    p.port = hostport.substr(colon + 1);
  } else {
    p.host = hostport;
    p.port = p.tls ? "443" : "80";
  }
  p.ok = !p.host.empty() && !p.port.empty();
  return p;
}

Headers redact_headers(const Headers& h) {
  Headers out;
  for (const auto& [k, v] : h) {
    std::string lk;
    for (char c : k) lk.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    out.emplace_back(k, (lk == "authorization" || lk == "token" || lk == "cookie") ? "***" : v);
  }
  return out;
}

namespace {
#ifdef _WIN32
void set_socket_timeouts(SOCKET fd, int ms) {
  DWORD tv = static_cast<DWORD>(ms);  // Winsock takes milliseconds, not a timeval
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
}
#else
void set_socket_timeouts(int fd, int ms) {
  timeval tv{ms / 1000, (ms % 1000) * 1000};
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}
#endif
}  // namespace

HttpResponse BeastHttpClient::request(const HttpRequest& req) {
  HttpResponse out;
  ParsedUrl u = parse_url(req.url);
  if (!u.ok) {
    out.error = "invalid url";
    return out;
  }
  try {
    net::io_context ioc;
    ssl::context ctx(ssl::context::tls_client);
    ctx.set_default_verify_paths();
    ctx.set_verify_mode(ssl::verify_peer);

    net::ip::tcp::resolver resolver(ioc);
    auto eps = resolver.resolve(u.host, u.port);

    http::verb verb = http::string_to_verb(req.method);
    if (verb == http::verb::unknown) {
      out.error = "unsupported method";
      return out;
    }
    http::request<http::string_body> hreq{verb, u.target, 11};
    hreq.set(http::field::host, u.host);
    hreq.set(http::field::user_agent, "trendline-stocko/1");
    for (const auto& [k, v] : req.headers) hreq.set(k, v);
    if (!req.body.empty()) {
      hreq.body() = req.body;
      hreq.prepare_payload();
    }
    hreq.set(http::field::connection, "close");

    beast::flat_buffer buf;
    http::response<http::string_body> res;

    auto finish = [&](auto& stream) {
      http::write(stream, hreq);
      http::read(stream, buf, res);
    };

    if (u.tls) {
      ssl::stream<net::ip::tcp::socket> s(ioc, ctx);
      if (!SSL_set_tlsext_host_name(s.native_handle(), u.host.c_str())) {
        out.error = "sni failed";
        return out;
      }
      s.set_verify_callback(ssl::host_name_verification(u.host));
      auto& sock = s.next_layer();
      sock.open(eps.begin()->endpoint().protocol());
      set_socket_timeouts(sock.native_handle(), req.timeout_ms);
      net::connect(sock, eps);
      s.handshake(ssl::stream_base::client);
      finish(s);
      beast::error_code ec;
      s.shutdown(ec);  // best effort; server may close first
    } else {
      net::ip::tcp::socket sock(ioc);
      sock.open(eps.begin()->endpoint().protocol());
      set_socket_timeouts(sock.native_handle(), req.timeout_ms);
      net::connect(sock, eps);
      finish(sock);
    }
    out.status = static_cast<int>(res.result_int());
    out.body = std::move(res.body());
  } catch (const std::exception& e) {
    out.status = 0;
    out.body.clear();
    out.error = e.what();  // library error text; contains no request data
  }
  return out;
}

}  // namespace trendline::stocko
