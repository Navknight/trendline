#pragma once
#include <algorithm>

namespace trendline::stocko {

// Token bucket with injected time (seconds, monotonic, any epoch).
class TokenBucket {
 public:
  TokenBucket(double rate_per_sec, double burst) : rate_(rate_per_sec), burst_(burst), tokens_(burst) {}

  bool try_acquire(double now, double n = 1.0) {
    refill(now);
    if (tokens_ + 1e-9 >= n) {
      tokens_ -= n;
      return true;
    }
    return false;
  }
  // Seconds until n tokens will be available (0 if available now).
  double wait_time(double now, double n = 1.0) {
    refill(now);
    return tokens_ + 1e-9 >= n ? 0.0 : (n - tokens_) / rate_;
  }

 private:
  void refill(double now) {
    if (!started_) {
      last_ = now;
      started_ = true;
    }
    if (now > last_) {
      tokens_ = std::min(burst_, tokens_ + (now - last_) * rate_);
      last_ = now;
    }
  }
  double rate_, burst_, tokens_;
  double last_ = 0;
  bool started_ = false;
};

}  // namespace trendline::stocko
