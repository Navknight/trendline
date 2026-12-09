#pragma once
// Black-Scholes (European, continuous dividend yield q) helpers for option context.
// Pure functions; time to expiry is in years, rates/vols are decimals (0.07 = 7%).
#include <algorithm>
#include <cmath>

#include "trendline/types.hpp"

namespace trendline::bs {

inline double norm_cdf(double x) { return 0.5 * std::erfc(-x / std::sqrt(2.0)); }
inline double norm_pdf(double x) { return std::exp(-0.5 * x * x) / std::sqrt(2.0 * 3.14159265358979323846); }

inline double intrinsic(OptionType type, double spot, double strike) {
  return type == OptionType::Put ? std::max(0.0, strike - spot) : std::max(0.0, spot - strike);
}

inline double price(OptionType type, double spot, double strike, double t, double rate, double vol,
                    double q = 0.0) {
  if (t <= 0 || vol <= 0) return intrinsic(type, spot, strike);
  const double sd = vol * std::sqrt(t);
  const double d1 = (std::log(spot / strike) + (rate - q + 0.5 * vol * vol) * t) / sd;
  const double d2 = d1 - sd;
  const double df = std::exp(-rate * t), dq = std::exp(-q * t);
  if (type == OptionType::Put)
    return strike * df * norm_cdf(-d2) - spot * dq * norm_cdf(-d1);
  return spot * dq * norm_cdf(d1) - strike * df * norm_cdf(d2);
}

inline double delta(OptionType type, double spot, double strike, double t, double rate, double vol,
                    double q = 0.0) {
  if (t <= 0 || vol <= 0) {
    if (type == OptionType::Put) return spot < strike ? -1.0 : 0.0;
    return spot > strike ? 1.0 : 0.0;
  }
  const double d1 =
      (std::log(spot / strike) + (rate - q + 0.5 * vol * vol) * t) / (vol * std::sqrt(t));
  const double dq = std::exp(-q * t);
  return type == OptionType::Put ? dq * (norm_cdf(d1) - 1.0) : dq * norm_cdf(d1);
}

inline double vega(double spot, double strike, double t, double rate, double vol, double q = 0.0) {
  if (t <= 0 || vol <= 0) return 0.0;
  const double d1 =
      (std::log(spot / strike) + (rate - q + 0.5 * vol * vol) * t) / (vol * std::sqrt(t));
  return spot * std::exp(-q * t) * norm_pdf(d1) * std::sqrt(t);
}

// Implied volatility by bisection on [lo, hi]. Returns NaN if the market price is outside
// the no-arbitrage range for that vol bracket (or inputs are invalid).
inline double implied_vol(OptionType type, double market_price, double spot, double strike,
                          double t, double rate, double q = 0.0, double lo = 1e-4, double hi = 5.0,
                          double tol = 1e-8, int max_iter = 200) {
  if (t <= 0 || spot <= 0 || strike <= 0 || market_price <= 0) return std::nan("");
  const double plo = price(type, spot, strike, t, rate, lo, q);
  const double phi = price(type, spot, strike, t, rate, hi, q);
  if (market_price < plo - 1e-12 || market_price > phi + 1e-12) return std::nan("");
  for (int i = 0; i < max_iter; ++i) {
    const double mid = 0.5 * (lo + hi);
    const double p = price(type, spot, strike, t, rate, mid, q);
    if (std::fabs(p - market_price) < tol || (hi - lo) < 1e-12) return mid;
    (p < market_price ? lo : hi) = mid;
  }
  return 0.5 * (lo + hi);
}

// Years between two unix-second timestamps (365-day year); never negative.
inline double years_between(Seconds now, Seconds expiry) {
  return std::max<double>(0.0, static_cast<double>(expiry - now)) / (365.0 * 86400.0);
}

}  // namespace trendline::bs
