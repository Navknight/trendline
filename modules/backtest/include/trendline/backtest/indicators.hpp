#pragma once
// Streaming, deterministic indicators. Each is fed values with push() and is
// ready() once enough samples were seen. No clocks, no globals.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <deque>
#include <functional>

#include "trendline/backtest/bars.hpp"

namespace trendline::backtest {

class Sma {
 public:
  explicit Sma(std::size_t period) : period_(period ? period : 1) {}
  void push(double x) {
    win_.push_back(x);
    sum_ += x;
    if (win_.size() > period_) {
      sum_ -= win_.front();
      win_.pop_front();
    }
  }
  bool ready() const { return win_.size() == period_; }
  double value() const { return win_.empty() ? 0.0 : sum_ / static_cast<double>(win_.size()); }
  std::size_t period() const { return period_; }

 private:
  std::size_t period_;
  std::deque<double> win_;
  double sum_ = 0;
};

// EMA with alpha = 2/(period+1), seeded with the SMA of the first `period` values.
class Ema {
 public:
  explicit Ema(std::size_t period) : period_(period ? period : 1) {}
  void push(double x) {
    if (n_ < period_) {
      seed_sum_ += x;
      ++n_;
      value_ = seed_sum_ / static_cast<double>(n_);
    } else {
      const double a = 2.0 / (static_cast<double>(period_) + 1.0);
      value_ = a * x + (1.0 - a) * value_;
    }
  }
  bool ready() const { return n_ >= period_; }
  double value() const { return value_; }

 private:
  std::size_t period_, n_ = 0;
  double seed_sum_ = 0, value_ = 0;
};

// Wilder's ATR. True range of the first bar is high-low; the first value is
// the mean of the first `period` true ranges, then (prev*(p-1)+TR)/p.
class Atr {
 public:
  explicit Atr(std::size_t period) : period_(period ? period : 1) {}
  void push(double high, double low, double close) {
    double tr = high - low;
    if (have_prev_) tr = std::max({tr, std::fabs(high - prev_close_), std::fabs(low - prev_close_)});
    have_prev_ = true;
    prev_close_ = close;
    if (n_ < period_) {
      seed_sum_ += tr;
      ++n_;
      value_ = seed_sum_ / static_cast<double>(n_);
    } else {
      value_ = (value_ * static_cast<double>(period_ - 1) + tr) / static_cast<double>(period_);
    }
  }
  void push(const Bar& b) { push(b.high, b.low, b.close); }
  bool ready() const { return n_ >= period_; }
  double value() const { return value_; }

 private:
  std::size_t period_, n_ = 0;
  double seed_sum_ = 0, value_ = 0, prev_close_ = 0;
  bool have_prev_ = false;
};

// Max (or min) over the last `window` values, monotonic-deque O(1) amortised.
template <class Better>  // Better(a,b): true if a should displace b
class RollingExtreme {
 public:
  explicit RollingExtreme(std::size_t window) : window_(window ? window : 1) {}
  void push(double x) {
    Better better;
    while (!dq_.empty() && !better(dq_.back().second, x)) dq_.pop_back();
    dq_.emplace_back(idx_, x);
    if (dq_.front().first + window_ <= idx_) dq_.pop_front();
    ++idx_;
  }
  bool ready() const { return idx_ >= window_; }
  double value() const { return dq_.empty() ? 0.0 : dq_.front().second; }

 private:
  std::size_t window_, idx_ = 0;
  std::deque<std::pair<std::size_t, double>> dq_;
};
using RollingHigh = RollingExtreme<std::greater<double>>;
using RollingLow = RollingExtreme<std::less<double>>;

}  // namespace trendline::backtest
