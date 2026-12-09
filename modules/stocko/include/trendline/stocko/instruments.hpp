#pragma once
// Instrument master. The real file format of
// GET /api/v1/contract/Compact?info=download is UNVERIFIED (see NOTES.md), so
// parsing sits behind IInstrumentParser and the CSV implementation is a documented guess.
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "trendline/types.hpp"

namespace trendline::stocko {

struct InstrumentRecord {
  std::string exchange;  // NSE NFO ...
  Instrument instrument;
  double tick_size = 0.05;
  std::string name;      // underlying, e.g. NIFTY
};

class IInstrumentParser {
 public:
  virtual ~IInstrumentParser() = default;
  virtual std::vector<InstrumentRecord> parse(const std::string& payload) const = 0;
};

// TODO(UNVERIFIED): confirm the real layout on UAT and replace/adjust this class.
// Best guess: a delimited text file (',' '|' or '\t', auto-detected) with a header
// row. Header names are matched case/separator-insensitively against aliases:
//   exchange: exchange, exch, segment
//   token:    instrument_token, token, exchange_token
//   symbol:   trading_symbol, tradingsymbol, symbol
//   name:     name, underlying, short_name
//   lot:      lot_size, lotsize, lot
//   tick:     tick_size, ticksize, tick
//   expiry:   expiry, expiry_date  (unix secs | YYYY-MM-DD | DDMonYY[YY]); stored as 15:30 IST
//   strike:   strike, strike_price
//   type:     option_type, instrument_type, opt_type  (CE/PE/CALL/PUT, else None)
// Rows with a missing/invalid token or symbol are skipped. Quotes are stripped
// (no embedded delimiters supported).
class CsvInstrumentParser : public IInstrumentParser {
 public:
  std::vector<InstrumentRecord> parse(const std::string& payload) const override;
};

Seconds parse_expiry(const std::string& s);  // 0 if unparseable

class InstrumentIndex {
 public:
  void load(const std::vector<InstrumentRecord>& recs);
  const InstrumentRecord* by_token(std::int64_t token) const;
  const InstrumentRecord* by_symbol(const std::string& symbol) const;
  std::size_t size() const { return by_token_.size(); }

 private:
  std::map<std::int64_t, InstrumentRecord> by_token_;
  std::map<std::string, std::int64_t> by_symbol_;
};

}  // namespace trendline::stocko
