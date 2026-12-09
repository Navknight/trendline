#include <gtest/gtest.h>

#include "trendline/stocko/instruments.hpp"

using namespace trendline;
using namespace trendline::stocko;

// Synthetic fixtures: the real file format is unverified (see instruments.hpp).
static const char* kCsv =
    "exchange,instrument_token,trading_symbol,name,lot_size,tick_size,expiry,strike,option_type\n"
    "NFO,46989,NIFTY26DEC24500CE,NIFTY,75,0.05,2026-12-31,24500,CE\n"
    "NFO,46990,NIFTY26DEC24500PE,NIFTY,75,0.05,31DEC26,24500,PE\n"
    "NSE,14366,IDEA-EQ,IDEA,1,0.01,,0,\n"
    "NFO,,BROKEN,X,1,0.05,,0,\n"
    "garbage line\n";

TEST(InstrumentCsv, ParsesRowsAndSkipsBad) {
  CsvInstrumentParser p;
  auto r = p.parse(kCsv);
  ASSERT_EQ(r.size(), 3u);  // BROKEN (no token) and "garbage line" are skipped
}

TEST(InstrumentCsv, FieldsMapped) {
  CsvInstrumentParser p;
  auto r = p.parse(kCsv);
  const InstrumentRecord* ce = nullptr;
  for (auto& x : r)
    if (x.instrument.token == 46989) ce = &x;
  ASSERT_TRUE(ce);
  EXPECT_EQ(ce->exchange, "NFO");
  EXPECT_EQ(ce->instrument.symbol, "NIFTY26DEC24500CE");
  EXPECT_EQ(ce->instrument.lot_size, 75);
  EXPECT_DOUBLE_EQ(ce->tick_size, 0.05);
  EXPECT_DOUBLE_EQ(ce->instrument.strike, 24500);
  EXPECT_EQ(ce->instrument.option_type, OptionType::Call);
  EXPECT_EQ(ce->instrument.expiry, 1798711200);  // 2026-12-31 15:30 IST
  EXPECT_EQ(ce->name, "NIFTY");
}

TEST(InstrumentCsv, PipeDelimitedReorderedAliasedHeader) {
  CsvInstrumentParser p;
  auto r = p.parse("TradingSymbol|Token|Exch|LotSize|Instrument_Type\nNIFTYX|7|NFO|50|PUT\n");
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].instrument.token, 7);
  EXPECT_EQ(r[0].exchange, "NFO");
  EXPECT_EQ(r[0].instrument.lot_size, 50);
  EXPECT_EQ(r[0].instrument.option_type, OptionType::Put);
  EXPECT_DOUBLE_EQ(r[0].tick_size, 0.05);  // default when absent
}

TEST(InstrumentCsv, UnknownHeaderYieldsNothing) {
  CsvInstrumentParser p;
  EXPECT_TRUE(p.parse("a,b,c\n1,2,3\n").empty());
  EXPECT_TRUE(p.parse("").empty());
}

TEST(InstrumentCsv, CrlfAndQuotes) {
  CsvInstrumentParser p;
  auto r = p.parse("token,symbol,lot\r\n\"5\",\"ABC\",\"10\"\r\n");
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].instrument.symbol, "ABC");
  EXPECT_EQ(r[0].instrument.lot_size, 10);
}

TEST(Expiry, Formats) {
  EXPECT_EQ(parse_expiry("2026-12-31"), 1798711200);
  EXPECT_EQ(parse_expiry("31DEC26"), 1798711200);
  EXPECT_EQ(parse_expiry("31Dec2026"), 1798711200);
  EXPECT_EQ(parse_expiry("1798711200"), 1798711200);
  EXPECT_EQ(parse_expiry(""), 0);
  EXPECT_EQ(parse_expiry("soon"), 0);
}

TEST(InstrumentIndex, Lookups) {
  CsvInstrumentParser p;
  InstrumentIndex idx;
  idx.load(p.parse(kCsv));
  ASSERT_TRUE(idx.by_token(14366));
  EXPECT_EQ(idx.by_token(14366)->exchange, "NSE");
  ASSERT_TRUE(idx.by_symbol("NIFTY26DEC24500PE"));
  EXPECT_EQ(idx.by_symbol("NIFTY26DEC24500PE")->instrument.token, 46990);
  EXPECT_EQ(idx.by_token(1), nullptr);
  EXPECT_EQ(idx.by_symbol("nope"), nullptr);
}
