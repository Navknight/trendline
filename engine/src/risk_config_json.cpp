#include "trendline/risk_config_json.hpp"

#include <boost/json.hpp>
#include <cmath>
#include <fstream>
#include <functional>
#include <sstream>

namespace trendline {
namespace json = boost::json;

namespace {

struct Field {
  const char* name;
  std::function<void(RiskConfig&, const json::value&)> set;  // throws RiskConfigError
  std::function<json::value(const RiskConfig&)> get;
};

[[noreturn]] void bad_type(const char* key, const char* want) {
  throw RiskConfigError(std::string("risk config: key '") + key + "' must be " + want);
}

double as_num(const char* key, const json::value& v) {
  if (v.is_double()) return v.get_double();
  if (v.is_int64()) return static_cast<double>(v.get_int64());
  if (v.is_uint64()) return static_cast<double>(v.get_uint64());
  bad_type(key, "a number");
}

std::int64_t as_int(const char* key, const json::value& v) {
  if (v.is_int64()) return v.get_int64();
  if (v.is_uint64()) return static_cast<std::int64_t>(v.get_uint64());
  if (v.is_double()) {
    const double d = v.get_double();
    if (d == std::floor(d) && std::fabs(d) < 9e15) return static_cast<std::int64_t>(d);
  }
  bad_type(key, "an integer");
}

bool as_bool(const char* key, const json::value& v) {
  if (v.is_bool()) return v.get_bool();
  bad_type(key, "true or false");
}

#define TL_NUM(f) Field{#f, [](RiskConfig& c, const json::value& v) { c.f = as_num(#f, v); }, \
                        [](const RiskConfig& c) { return json::value(c.f); }}
#define TL_INT(f) Field{#f, [](RiskConfig& c, const json::value& v) { c.f = static_cast<decltype(c.f)>(as_int(#f, v)); }, \
                        [](const RiskConfig& c) { return json::value(static_cast<std::int64_t>(c.f)); }}
#define TL_BOOL(f) Field{#f, [](RiskConfig& c, const json::value& v) { c.f = as_bool(#f, v); }, \
                         [](const RiskConfig& c) { return json::value(c.f); }}

const std::vector<Field>& fields() {
  static const std::vector<Field> f = {
      TL_NUM(profit_lock_trigger),
      TL_NUM(max_giveback_fraction),
      TL_NUM(max_daily_loss),
      TL_INT(max_trades_per_day),
      TL_INT(cooldown_seconds),
      TL_INT(reentry_after_loss_seconds),
      TL_INT(override_wait_seconds),
      TL_BOOL(no_increase_after_loss),
      TL_INT(max_open_lots),
      TL_BOOL(expiry_day_mode),
      TL_NUM(expiry_max_daily_loss),
      TL_INT(expiry_max_trades_per_day),
      TL_NUM(expiry_max_giveback_fraction),
      TL_INT(expiry_max_open_lots),
      TL_BOOL(trading_window),
      TL_INT(entry_start_minute_ist),
      TL_INT(entry_end_minute_ist),
      TL_BOOL(lock_until_next_day),
      TL_BOOL(allow_override_on_day_lock),
  };
  return f;
}

}  // namespace

std::vector<std::string> validate_risk_config(const RiskConfig& c) {
  std::vector<std::string> e;
  auto bad = [&](const std::string& m) { e.push_back(m); };
  if (!(c.profit_lock_trigger >= 0)) bad("profit_lock_trigger must be >= 0");
  if (!(c.max_giveback_fraction > 0 && c.max_giveback_fraction <= 1))
    bad("max_giveback_fraction must be in (0, 1]");
  if (!(c.max_daily_loss > 0)) bad("max_daily_loss must be > 0 (enter it as a positive number)");
  if (c.max_trades_per_day < 1) bad("max_trades_per_day must be >= 1");
  if (c.cooldown_seconds < 0) bad("cooldown_seconds must be >= 0");
  if (c.reentry_after_loss_seconds < 0) bad("reentry_after_loss_seconds must be >= 0");
  if (c.override_wait_seconds < 0) bad("override_wait_seconds must be >= 0");
  if (c.max_open_lots < 0) bad("max_open_lots must be >= 0 (0 = unlimited)");
  if (c.expiry_max_daily_loss < 0) bad("expiry_max_daily_loss must be >= 0");
  if (c.expiry_max_trades_per_day < 0) bad("expiry_max_trades_per_day must be >= 0");
  if (!(c.expiry_max_giveback_fraction >= 0 && c.expiry_max_giveback_fraction <= 1))
    bad("expiry_max_giveback_fraction must be in [0, 1]");
  if (c.expiry_max_open_lots < 0) bad("expiry_max_open_lots must be >= 0");
  if (c.entry_start_minute_ist < 0 || c.entry_start_minute_ist > 1439)
    bad("entry_start_minute_ist must be in 0..1439");
  if (c.entry_end_minute_ist < 1 || c.entry_end_minute_ist > 1440)
    bad("entry_end_minute_ist must be in 1..1440");
  if (c.trading_window && c.entry_start_minute_ist >= c.entry_end_minute_ist)
    bad("entry_start_minute_ist must be before entry_end_minute_ist");
  return e;
}

RiskConfig risk_config_from_json(const std::string& text) {
  boost::system::error_code ec;
  json::value root = json::parse(text, ec);
  if (ec) throw RiskConfigError("risk config: invalid JSON: " + ec.message());
  if (!root.is_object()) throw RiskConfigError("risk config: top-level value must be an object");

  RiskConfig cfg;
  for (const auto& [key, val] : root.get_object()) {
    const Field* hit = nullptr;
    for (const auto& f : fields())
      if (key == f.name) hit = &f;
    if (!hit) throw RiskConfigError("risk config: unknown key '" + std::string(key) + "'");
    hit->set(cfg, val);
  }
  const auto errs = validate_risk_config(cfg);
  if (!errs.empty()) {
    std::string m = "risk config: invalid values: ";
    for (std::size_t i = 0; i < errs.size(); ++i) m += (i ? "; " : "") + errs[i];
    throw RiskConfigError(m);
  }
  return cfg;
}

std::string risk_config_to_json(const RiskConfig& cfg) {
  json::object o;
  for (const auto& f : fields()) o[f.name] = f.get(cfg);
  // Pretty print, one key per line, insertion order.
  std::string s = "{\n";
  bool first = true;
  for (const auto& [k, v] : o) {
    if (!first) s += ",\n";
    first = false;
    s += "  \"" + std::string(k) + "\": " + json::serialize(v);
  }
  return s + "\n}\n";
}

RiskConfig load_risk_config(const std::string& path) {
  std::ifstream in(path);
  if (!in) throw RiskConfigError("risk config: cannot open '" + path + "' for reading");
  std::stringstream ss;
  ss << in.rdbuf();
  try {
    return risk_config_from_json(ss.str());
  } catch (const RiskConfigError& e) {
    throw RiskConfigError(std::string(e.what()) + " (file: " + path + ")");
  }
}

void save_risk_config(const RiskConfig& cfg, const std::string& path) {
  const auto errs = validate_risk_config(cfg);
  if (!errs.empty()) throw RiskConfigError("risk config: refusing to save invalid config: " + errs.front());
  std::ofstream out(path, std::ios::trunc);
  if (!out) throw RiskConfigError("risk config: cannot open '" + path + "' for writing");
  out << risk_config_to_json(cfg);
  if (!out) throw RiskConfigError("risk config: write to '" + path + "' failed");
}

}  // namespace trendline
