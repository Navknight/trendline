#pragma once
#include <functional>
#include <string>
#include <vector>

#include "trendline/types.hpp"

namespace trendline {

struct PlaceResult {
  bool ok = false;
  std::string order_id;
  std::string error;
};

struct Funds {
  double available = 0;
  double used_margin = 0;
};

using TickCallback = std::function<void(const Tick&)>;
using FillCallback = std::function<void(const Fill&)>;

// Broker-agnostic interface. Real adapters and PaperBroker implement it.
class IBroker {
 public:
  virtual ~IBroker() = default;

  virtual PlaceResult place_order(const OrderIntent& intent, Seconds now) = 0;
  virtual bool cancel_order(const std::string& order_id, Seconds now) = 0;
  virtual std::vector<Position> positions() const = 0;
  virtual std::vector<Order> order_book() const = 0;
  virtual Funds funds() const = 0;
  // Callbacks fire after the broker's own state is updated.
  virtual void subscribe_ticks(TickCallback cb) = 0;
  virtual void subscribe_fills(FillCallback cb) = 0;
};

}  // namespace trendline
