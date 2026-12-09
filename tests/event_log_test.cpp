#include <gtest/gtest.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "trendline/event_log.hpp"

using namespace trendline;

TEST(EventLog, InMemoryKeepsOrderAndGet) {
  InMemoryEventLog l;
  l.append({1, "a", {{"k", "v"}}});
  l.append({2, "b", {}});
  ASSERT_EQ(l.events().size(), 2u);
  EXPECT_EQ(l.events()[0].get("k"), "v");
  EXPECT_EQ(l.events()[0].get("missing"), "");
  EXPECT_EQ(l.events()[1].kind, "b");
}

TEST(EventLog, JsonEscaping) {
  Event e{5, "x", {{"reason", "say \"hi\"\n\\"}}};
  EXPECT_EQ(JsonlFileLogger::to_json(e),
            "{\"time\":5,\"kind\":\"x\",\"reason\":\"say \\\"hi\\\"\\n\\\\\"}");
}

TEST(EventLog, FileLoggerAppendsLines) {
  auto path = (std::filesystem::temp_directory_path() / "trendline_event_log_test.jsonl").string();
  std::remove(path.c_str());
  {
    JsonlFileLogger l(path);
    ASSERT_TRUE(l.ok());
    l.append({1, "one", {}});
  }
  {
    JsonlFileLogger l(path);  // reopen: must append, not truncate
    l.append({2, "two", {}});
  }
  std::ifstream in(path);
  std::string a, b, c;
  std::getline(in, a);
  std::getline(in, b);
  EXPECT_FALSE(std::getline(in, c));
  EXPECT_EQ(a, "{\"time\":1,\"kind\":\"one\"}");
  EXPECT_EQ(b, "{\"time\":2,\"kind\":\"two\"}");
  std::remove(path.c_str());
}
