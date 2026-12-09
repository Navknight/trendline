#pragma once
#include "trendline/types.hpp"

namespace trendline::tltest {

inline Instrument opt(std::int64_t token = 1, int lot = 75) {
  return {"NIFTY24500CE", token, lot, 0, 24500, OptionType::Call};
}

inline OrderIntent limit(Side s, int qty, double px, std::int64_t token = 1) {
  OrderIntent o;
  o.instrument = opt(token);
  o.side = s;
  o.qty = qty;
  o.limit_price = px;
  return o;
}

}  // namespace trendline::tltest
