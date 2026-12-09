#pragma once
// Boost.Beast HTTP + WebSocket transport. Binds to 127.0.0.1 only.
#include <memory>
#include <string>

#include "trendline/server/api.hpp"

namespace trendline::server {

class Server {
 public:
  Server(Api& api, std::string ui_dir);
  ~Server();
  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  // port 0 picks an ephemeral port. Returns false (and fills `error`) if binding fails.
  bool start(int port, std::string* error = nullptr);
  void stop();
  int port() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace trendline::server
