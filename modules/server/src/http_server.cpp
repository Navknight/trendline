#include "trendline/server/http_server.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <deque>
#include <fstream>
#include <optional>
#include <sstream>
#include <thread>
#include <vector>

namespace trendline::server {
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;

namespace {

std::string content_type_for(const std::string& name) {
  auto ends = [&](const char* s) {
    const std::string e(s);
    return name.size() >= e.size() && name.compare(name.size() - e.size(), e.size(), e) == 0;
  };
  if (ends(".html")) return "text/html; charset=utf-8";
  if (ends(".css")) return "text/css; charset=utf-8";
  if (ends(".js")) return "application/javascript; charset=utf-8";
  if (ends(".svg")) return "image/svg+xml";
  if (ends(".json")) return "application/json";
  return "application/octet-stream";
}

bool safe_name(const std::string& n) {
  if (n.empty() || n[0] == '.') return false;
  for (char c : n)
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-')) return false;
  return true;
}

// Extracts a query parameter value (no percent-decoding needed for hex tokens).
std::string query_param(const std::string& target, const std::string& key) {
  const auto q = target.find('?');
  if (q == std::string::npos) return "";
  const std::string qs = target.substr(q + 1);
  size_t pos = 0;
  while (pos < qs.size()) {
    size_t amp = qs.find('&', pos);
    if (amp == std::string::npos) amp = qs.size();
    const std::string kv = qs.substr(pos, amp - pos);
    const auto eq = kv.find('=');
    if (eq != std::string::npos && kv.substr(0, eq) == key) return kv.substr(eq + 1);
    pos = amp + 1;
  }
  return "";
}

}  // namespace

struct Server::Impl : std::enable_shared_from_this<Server::Impl> {
  Api& api;
  std::string ui_dir;
  net::io_context ioc{1};
  tcp::acceptor acceptor{ioc};
  net::steady_timer timer{ioc};
  std::thread thread;
  int bound_port = 0;
  bool running = false;
  std::string last_pushed;

  struct Ws;
  std::vector<std::weak_ptr<Ws>> sockets;

  Impl(Api& a, std::string ui) : api(a), ui_dir(std::move(ui)) {}

  // ----- WebSocket session -----
  struct Ws : std::enable_shared_from_this<Ws> {
    websocket::stream<beast::tcp_stream> ws;
    std::deque<std::string> queue;
    bool writing = false;
    explicit Ws(tcp::socket s) : ws(std::move(s)) {}

    void send(std::string msg) {
      queue.push_back(std::move(msg));
      if (!writing) write_next();
    }
    void write_next() {
      if (queue.empty()) { writing = false; return; }
      writing = true;
      ws.text(true);
      ws.async_write(net::buffer(queue.front()), [self = shared_from_this()](beast::error_code ec, size_t) {
        if (ec) return;
        self->queue.pop_front();
        self->write_next();
      });
    }
    void read_loop() {
      auto buf = std::make_shared<beast::flat_buffer>();
      ws.async_read(*buf, [self = shared_from_this(), buf](beast::error_code ec, size_t) {
        if (ec) return;  // closed
        self->read_loop();  // client messages are ignored
      });
    }
  };

  void broadcast(bool force) {
    const std::string s = api.state_json();
    if (!force && s == last_pushed) return;
    last_pushed = s;
    for (auto it = sockets.begin(); it != sockets.end();) {
      if (auto p = it->lock()) { p->send(s); ++it; }
      else it = sockets.erase(it);
    }
  }

  void arm_timer() {
    timer.expires_after(std::chrono::seconds(1));
    timer.async_wait([this](beast::error_code ec) {
      if (ec) return;
      broadcast(false);
      arm_timer();
    });
  }

  // ----- HTTP session -----
  struct Session : std::enable_shared_from_this<Session> {
    Impl& impl;
    beast::tcp_stream stream;
    beast::flat_buffer buffer;
    std::optional<http::request_parser<http::string_body>> parser;
    Session(Impl& i, tcp::socket s) : impl(i), stream(std::move(s)) {}

    void run() { read(); }
    void read() {
      parser.emplace();
      parser->body_limit(64 * 1024);
      stream.expires_after(std::chrono::seconds(30));
      http::async_read(stream, buffer, *parser, [self = shared_from_this()](beast::error_code ec, size_t) {
        if (ec) return;
        self->on_request();
      });
    }

    using Response = http::response<http::string_body>;
    static void harden(Response& r) {
      r.set("X-Content-Type-Options", "nosniff");
      r.set("Cache-Control", "no-store");
      r.set("Referrer-Policy", "no-referrer");
      r.set("X-Frame-Options", "DENY");
    }
    Response make(http::status st, const std::string& type, std::string body, unsigned version) {
      Response r{st, version};
      r.set(http::field::content_type, type);
      r.body() = std::move(body);
      r.prepare_payload();
      harden(r);
      return r;
    }

    void on_request() {
      auto& req = parser->get();
      const unsigned ver = req.version();
      const bool keep = req.keep_alive();
      std::string target(req.target());
      std::string path = target.substr(0, target.find('?'));
      auto hdr = [&](http::field f) { return std::string(req.base()[f]); };

      if (websocket::is_upgrade(req)) {
        if (path != "/ws") return reply(make(http::status::not_found, "text/plain", "Not found", ver), false);
        if (!impl.api.host_ok(hdr(http::field::host)) || !impl.api.origin_ok(hdr(http::field::origin)))
          return reply(make(http::status::forbidden, "text/plain", "Forbidden", ver), false);
        if (!impl.api.token_ok(query_param(target, "token")))
          return reply(make(http::status::unauthorized, "text/plain", "Unauthorized", ver), false);
        auto ws = std::make_shared<Ws>(stream.release_socket());
        ws->ws.async_accept(req, [this_impl = &impl, ws](beast::error_code ec) {
          if (ec) return;
          this_impl->sockets.push_back(ws);
          ws->send(this_impl->api.state_json());
          ws->read_loop();
        });
        return;
      }

      Response out;
      if (path.rfind("/api/", 0) == 0) {
        HttpRequest hr;
        hr.method = std::string(req.method_string());
        hr.target = target;
        hr.host = hdr(http::field::host);
        hr.origin = hdr(http::field::origin);
        hr.authorization = hdr(http::field::authorization);
        hr.content_type = hdr(http::field::content_type);
        hr.body = req.body();
        HttpResponse r = impl.api.handle(hr);
        out = make(static_cast<http::status>(r.status), r.content_type, std::move(r.body), ver);
      } else if (req.method() != http::verb::get && req.method() != http::verb::head) {
        out = make(http::status::method_not_allowed, "text/plain", "Method not allowed", ver);
      } else if (!impl.api.host_ok(hdr(http::field::host)) || !impl.api.origin_ok(hdr(http::field::origin))) {
        out = make(http::status::forbidden, "text/plain", "Forbidden", ver);
      } else {
        std::string name = path == "/" ? "index.html" : path.substr(1);
        std::ifstream f;
        if (safe_name(name)) f.open(impl.ui_dir + "/" + name, std::ios::binary);
        if (!f.is_open()) {
          out = make(http::status::not_found, "text/plain", "Not found", ver);
        } else {
          std::stringstream ss;
          ss << f.rdbuf();
          out = make(http::status::ok, content_type_for(name), ss.str(), ver);
          const std::string p = std::to_string(impl.bound_port);
          out.set("Content-Security-Policy",
                  "default-src 'self'; connect-src 'self' ws://127.0.0.1:" + p + " ws://localhost:" + p +
                      "; img-src 'self' data:; style-src 'self'; frame-ancestors 'none'");
        }
      }
      reply(std::move(out), keep);
    }

    void reply(Response r, bool keep) {
      r.keep_alive(keep);
      auto sp = std::make_shared<Response>(std::move(r));
      http::async_write(stream, *sp, [self = shared_from_this(), sp, keep](beast::error_code ec, size_t) {
        if (ec || !keep) {
          beast::error_code ignored;
          self->stream.socket().shutdown(tcp::socket::shutdown_send, ignored);
          return;
        }
        self->read();
      });
    }
  };

  void accept() {
    acceptor.async_accept([this](beast::error_code ec, tcp::socket s) {
      if (ec == net::error::operation_aborted) return;
      if (!ec) std::make_shared<Session>(*this, std::move(s))->run();
      accept();
    });
  }
};

Server::Server(Api& api, std::string ui_dir) : impl_(std::make_unique<Impl>(api, std::move(ui_dir))) {}
Server::~Server() { stop(); }

bool Server::start(int port, std::string* error) {
  auto& I = *impl_;
  try {
    tcp::endpoint ep(net::ip::make_address("127.0.0.1"), static_cast<unsigned short>(port));
    I.acceptor.open(ep.protocol());
    I.acceptor.set_option(net::socket_base::reuse_address(true));
    I.acceptor.bind(ep);
    I.acceptor.listen();
    I.bound_port = I.acceptor.local_endpoint().port();
  } catch (const std::exception& e) {
    if (error) *error = e.what();
    return false;
  }
  I.api.set_port(I.bound_port);
  I.api.set_notifier([&I] { net::post(I.ioc, [&I] { I.broadcast(true); }); });
  I.accept();
  I.arm_timer();
  I.running = true;
  I.thread = std::thread([&I] { I.ioc.run(); });
  return true;
}

void Server::stop() {
  auto& I = *impl_;
  if (!I.running) return;
  I.running = false;
  net::post(I.ioc, [&I] {
    beast::error_code ec;
    I.acceptor.close(ec);
    I.timer.cancel();
    for (auto& w : I.sockets)
      if (auto p = w.lock()) p->ws.next_layer().close();
  });
  I.ioc.stop();
  if (I.thread.joinable()) I.thread.join();
  I.api.set_notifier(nullptr);
}

int Server::port() const { return impl_->bound_port; }

}  // namespace trendline::server
