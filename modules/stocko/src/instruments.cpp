#include "trendline/stocko/instruments.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

#include "trendline/stocko/status.hpp"

namespace trendline::stocko {
namespace {

std::vector<std::string> split(const std::string& line, char d) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : line) {
    if (c == d) {
      out.push_back(cur);
      cur.clear();
    } else if (c != '"' && c != '\r') {
      cur.push_back(c);
    }
  }
  out.push_back(cur);
  for (auto& s : out) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    s = s.substr(a, b - a);
  }
  return out;
}

int find_col(const std::vector<std::string>& hdr, std::initializer_list<const char*> aliases) {
  for (const char* a : aliases)
    for (std::size_t i = 0; i < hdr.size(); ++i)
      if (canonical_status(hdr[i]) == canonical_status(a)) return static_cast<int>(i);
  return -1;
}

std::string cell(const std::vector<std::string>& row, int col) {
  return col >= 0 && static_cast<std::size_t>(col) < row.size() ? row[static_cast<std::size_t>(col)] : "";
}

// days since 1970-01-01 for a civil date (Howard Hinnant)
long long days_from_civil(long long y, unsigned m, unsigned d) {
  y -= m <= 2;
  const long long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<long long>(doe) - 719468;
}

Seconds ist_1530(long long y, unsigned m, unsigned d) {
  if (m < 1 || m > 12 || d < 1 || d > 31) return 0;
  return days_from_civil(y, m, d) * 86400 + (15 * 3600 + 30 * 60) - 19800;
}

}  // namespace

Seconds parse_expiry(const std::string& s0) {
  std::string s = s0;
  if (s.empty()) return 0;
  if (std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); })) {
    long long v = std::atoll(s.c_str());
    return s.size() >= 9 ? v : 0;  // unix seconds only; 8-digit YYYYMMDD not supported
  }
  if (s.size() >= 10 && s[4] == '-' && s[7] == '-')  // YYYY-MM-DD
    return ist_1530(std::atoi(s.substr(0, 4).c_str()), static_cast<unsigned>(std::atoi(s.substr(5, 2).c_str())),
                    static_cast<unsigned>(std::atoi(s.substr(8, 2).c_str())));
  if (s.size() == 7 || s.size() == 9) {  // DDMonYY / DDMonYYYY
    static const char* mons[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    std::string mon;
    for (int i = 2; i < 5; ++i) mon.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(s[static_cast<std::size_t>(i)]))));
    for (unsigned m = 0; m < 12; ++m)
      if (mon == mons[m]) {
        long long y = std::atoi(s.substr(5).c_str());
        if (s.size() == 7) y += 2000;
        return ist_1530(y, m + 1, static_cast<unsigned>(std::atoi(s.substr(0, 2).c_str())));
      }
  }
  return 0;
}

std::vector<InstrumentRecord> CsvInstrumentParser::parse(const std::string& payload) const {
  std::vector<InstrumentRecord> out;
  std::istringstream in(payload);
  std::string line;
  std::vector<std::string> hdr;
  char delim = ',';
  bool have_header = false;
  int c_exch = -1, c_tok = -1, c_sym = -1, c_name = -1, c_lot = -1, c_tick = -1, c_exp = -1, c_strike = -1, c_type = -1;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    if (!have_header) {
      auto count = [&](char c) { return std::count(line.begin(), line.end(), c); };
      delim = count('|') > count(',') ? '|' : (count('\t') > count(',') ? '\t' : ',');
      hdr = split(line, delim);
      c_exch = find_col(hdr, {"exchange", "exch", "segment"});
      c_tok = find_col(hdr, {"instrument_token", "token", "exchange_token"});
      c_sym = find_col(hdr, {"trading_symbol", "tradingsymbol", "symbol"});
      c_name = find_col(hdr, {"name", "underlying", "short_name"});
      c_lot = find_col(hdr, {"lot_size", "lotsize", "lot"});
      c_tick = find_col(hdr, {"tick_size", "ticksize", "tick"});
      c_exp = find_col(hdr, {"expiry", "expiry_date"});
      c_strike = find_col(hdr, {"strike", "strike_price"});
      c_type = find_col(hdr, {"option_type", "instrument_type", "opt_type"});
      have_header = true;
      if (c_tok < 0 || c_sym < 0) return {};  // not a format we understand
      continue;
    }
    auto row = split(line, delim);
    InstrumentRecord r;
    std::string tok = cell(row, c_tok);
    char* end = nullptr;
    long long t = std::strtoll(tok.c_str(), &end, 10);
    if (tok.empty() || end == tok.c_str() || cell(row, c_sym).empty()) continue;
    r.instrument.token = t;
    r.instrument.symbol = cell(row, c_sym);
    r.exchange = cell(row, c_exch);
    r.name = cell(row, c_name);
    int lot = std::atoi(cell(row, c_lot).c_str());
    r.instrument.lot_size = lot > 0 ? lot : 1;
    double tick = std::atof(cell(row, c_tick).c_str());
    r.tick_size = tick > 0 ? tick : 0.05;
    r.instrument.expiry = parse_expiry(cell(row, c_exp));
    r.instrument.strike = std::atof(cell(row, c_strike).c_str());
    std::string ty = canonical_status(cell(row, c_type));
    r.instrument.option_type = (ty == "CE" || ty == "CALL") ? OptionType::Call
                               : (ty == "PE" || ty == "PUT") ? OptionType::Put
                                                              : OptionType::None;
    out.push_back(std::move(r));
  }
  return out;
}

void InstrumentIndex::load(const std::vector<InstrumentRecord>& recs) {
  for (const auto& r : recs) {
    by_token_[r.instrument.token] = r;
    by_symbol_[r.instrument.symbol] = r.instrument.token;
  }
}
const InstrumentRecord* InstrumentIndex::by_token(std::int64_t t) const {
  auto it = by_token_.find(t);
  return it == by_token_.end() ? nullptr : &it->second;
}
const InstrumentRecord* InstrumentIndex::by_symbol(const std::string& s) const {
  auto it = by_symbol_.find(s);
  return it == by_symbol_.end() ? nullptr : by_token(it->second);
}

}  // namespace trendline::stocko
