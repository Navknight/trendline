#include "trendline/backtest/data.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>

namespace trendline::backtest {
namespace {

std::string trim(const std::string& s) {
  std::size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
  return s.substr(a, b - a);
}

bool parse_double(const std::string& s, double& out) {
  if (s.empty()) return false;
  char* end = nullptr;
  errno = 0;
  out = std::strtod(s.c_str(), &end);
  return errno == 0 && end == s.c_str() + s.size() && std::isfinite(out);
}

}  // namespace

LoadResult load_csv(std::istream& in) {
  LoadResult r;
  std::string line;
  int lineno = 0;
  bool seen_data_or_header = false;
  while (std::getline(in, line)) {
    ++lineno;
    line = trim(line);
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> f;
    std::stringstream ss(line);
    std::string cell;
    while (std::getline(ss, cell, ',')) f.push_back(trim(cell));
    if (!line.empty() && line.back() == ',') f.push_back("");
    double ts = 0;
    if (!seen_data_or_header && !f.empty() && !parse_double(f[0], ts)) {
      seen_data_or_header = true;  // header row
      continue;
    }
    seen_data_or_header = true;
    auto fail = [&](const char* why) {
      r.ticks.clear();
      r.error = "line " + std::to_string(lineno) + ": " + why;
      return r;
    };
    if (f.size() < 3) return fail("expected ts,symbol,price[,volume]");
    MarketTick t;
    double price = 0, vol = 0;
    if (!parse_double(f[0], ts)) return fail("bad timestamp");
    if (f[1].empty()) return fail("empty symbol");
    if (!parse_double(f[2], price) || price <= 0) return fail("bad price");
    if (f.size() >= 4 && !f[3].empty() && !parse_double(f[3], vol)) return fail("bad volume");
    t.time = static_cast<Seconds>(ts);
    t.symbol = f[1];
    t.price = price;
    t.volume = vol;
    r.ticks.push_back(std::move(t));
  }
  std::stable_sort(r.ticks.begin(), r.ticks.end(),
                   [](const MarketTick& a, const MarketTick& b) { return a.time < b.time; });
  return r;
}

LoadResult load_csv_file(const std::string& path) {
  std::ifstream f(path);
  if (!f) {
    LoadResult r;
    r.error = "cannot open " + path;
    return r;
  }
  return load_csv(f);
}

void write_csv(std::ostream& out, const std::vector<MarketTick>& ticks) {
  out << "ts,symbol,price,volume\n";
  char buf[96];
  for (const auto& t : ticks) {
    std::snprintf(buf, sizeof buf, "%.4f,%.2f", t.price, t.volume);
    out << t.time << ',' << t.symbol << ',' << buf << '\n';
  }
}

namespace {
struct Rng {
  std::mt19937_64 eng;
  explicit Rng(std::uint64_t s) : eng(s) {}
  double uniform() { return static_cast<double>(eng() >> 11) * (1.0 / 9007199254740992.0); }
  double normal() {  // Box-Muller
    const double u1 = 1.0 - uniform(), u2 = uniform();
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2);
  }
  int range(int lo, int hi) { return lo + static_cast<int>(eng() % static_cast<std::uint64_t>(hi - lo + 1)); }
};
}  // namespace

std::vector<MarketTick> generate_synthetic(const SyntheticConfig& cfg) {
  std::vector<MarketTick> out;
  const Seconds step = cfg.tick_seconds > 0 ? cfg.tick_seconds : 1;
  const int per_day = static_cast<int>(cfg.session_seconds / step);
  Rng rng(cfg.seed);
  struct Sym {
    std::string name;
    double price;
    int regime_left = 0;
    double mu = 0;
    double revert = 0;
    double anchor = 0;
  };
  std::vector<Sym> syms;
  for (std::size_t i = 0; i < cfg.symbols.size(); ++i)
    syms.push_back({cfg.symbols[i], cfg.start_price * (1.0 + 0.15 * static_cast<double>(i)), 0, 0, 0, 0});
  out.reserve(static_cast<std::size_t>(cfg.days) * per_day * syms.size());

  for (int d = 0; d < cfg.days; ++d) {
    for (auto& s : syms) s.regime_left = 0;  // new day, new regime
    for (int i = 0; i < per_day; ++i) {
      const Seconds ts = cfg.start_ts + static_cast<Seconds>(d) * 86400 + static_cast<Seconds>(i) * step;
      for (auto& s : syms) {
        if (s.regime_left <= 0) {
          s.regime_left = rng.range(300, 1200);
          const double u = rng.uniform();
          s.anchor = s.price;
          if (u < 0.35) {  // grind down
            s.mu = -0.07 * cfg.sigma;
            s.revert = 0;
          } else if (u < 0.60) {  // trend up
            s.mu = 0.08 * cfg.sigma;
            s.revert = 0;
          } else {  // chop: mean reverting around the anchor
            s.mu = 0;
            s.revert = 0.02;
          }
        }
        --s.regime_left;
        const double z = rng.normal();
        const double pull = s.revert * std::log(s.anchor / s.price);
        const double ret = s.mu + pull + cfg.sigma * z;
        s.price = std::max(1.0, s.price * std::exp(ret));
        const double base = 100.0 * (1.0 + 0.5 * rng.uniform());
        const double vol = std::floor(base * (1.0 + 1.5 * z * z));
        out.push_back({ts, s.name, std::round(s.price * 20.0) / 20.0, vol});
      }
    }
  }
  return out;
}

}  // namespace trendline::backtest
