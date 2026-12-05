#include <ArduinoJson.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "WebsiteSyncMessage.h"
#include "WebsiteSyncUrl.h"

namespace {

bool appendTo(void* ctx, const char* data, const size_t len) {
  static_cast<std::string*>(ctx)->append(data, len);
  return true;
}

FinishedBookEntry book(const uint64_t key, const std::string& title, const std::string& author) {
  FinishedBookEntry e;
  e.pathKey = key;
  e.title = title;
  e.author = author;
  e.totalReadingSeconds = 41230;
  e.startDate = {2026, 10, 2};
  e.finishedDate = {2026, 11, 14};
  return e;
}

std::string build(const WebsiteSyncMessage::Options& options, const std::vector<FinishedBookEntry>& books,
                  const WebsiteSyncMessage::ReadingBook& reading, const ReadingStatsDate* sentAt,
                  const WebsiteSyncMessage::ReaderStats& stats = {}) {
  const WebsiteSyncMessage::Device device{"1.0.1", "x4-pro"};
  std::string out;
  EXPECT_TRUE(WebsiteSyncMessage::write(appendTo, &out, options, device, sentAt, books, reading, stats));
  EXPECT_EQ(out.size(), WebsiteSyncMessage::measure(options, device, sentAt, books, reading, stats));
  return out;
}

}  // namespace

TEST(WebsiteSyncMessage, FullMessageMatchesContract) {
  const ReadingStatsDate sentAt{2026, 11, 30};
  WebsiteSyncMessage::ReadingBook reading;
  reading.present = true;
  reading.key = 0x0123456789abcdefull;
  reading.title = "Now";
  reading.author = "Someone";
  reading.startDate = {2026, 11, 20};
  reading.readingSeconds = 600;
  reading.progressPercent = 42;

  const std::string json =
      build({}, {book(0x9f3c2a1b7e4d5f60ull, "Dune", "Frank Herbert")}, reading, &sentAt);

  JsonDocument doc;
  ASSERT_FALSE(deserializeJson(doc, json));
  EXPECT_STREQ(doc["schema"], "crossrhythm.books/1");
  EXPECT_STREQ(doc["device"]["firmware"], "1.0.1");
  EXPECT_STREQ(doc["device"]["board"], "x4-pro");
  EXPECT_STREQ(doc["sentAt"], "2026-11-30");
  ASSERT_EQ(doc["books"].size(), 1u);
  EXPECT_STREQ(doc["books"][0]["key"], "9f3c2a1b7e4d5f60");
  EXPECT_STREQ(doc["books"][0]["title"], "Dune");
  EXPECT_STREQ(doc["books"][0]["author"], "Frank Herbert");
  EXPECT_STREQ(doc["books"][0]["started"], "2026-10-02");
  EXPECT_STREQ(doc["books"][0]["finished"], "2026-11-14");
  EXPECT_EQ(doc["books"][0]["readingSeconds"].as<int>(), 41230);
  EXPECT_STREQ(doc["reading"]["key"], "0123456789abcdef");
  EXPECT_EQ(doc["reading"]["progress"].as<int>(), 42);
  EXPECT_EQ(doc["reading"]["readingSeconds"].as<int>(), 600);
}

TEST(WebsiteSyncMessage, PrivacySwitchesLeaveFieldsOut) {
  WebsiteSyncMessage::ReadingBook reading;
  reading.present = true;
  reading.title = "Now";
  reading.author = "Someone";
  reading.startDate = {2026, 11, 20};
  reading.progressPercent = 5;
  const WebsiteSyncMessage::Options off{false, false, false};

  const std::string json = build(off, {book(1, "Dune", "Frank Herbert")}, reading, nullptr);
  JsonDocument doc;
  ASSERT_FALSE(deserializeJson(doc, json));
  EXPECT_FALSE(doc["sentAt"].is<const char*>());
  for (JsonVariantConst entry : {doc["books"][0].as<JsonVariantConst>(), doc["reading"].as<JsonVariantConst>()}) {
    EXPECT_FALSE(entry["author"].is<const char*>());
    EXPECT_FALSE(entry["started"].is<const char*>());
    EXPECT_FALSE(entry["readingSeconds"].is<int>());
    EXPECT_TRUE(entry["title"].is<const char*>());
  }
  EXPECT_STREQ(doc["books"][0]["finished"], "2026-11-14");
  EXPECT_EQ(doc["reading"]["progress"].as<int>(), 5);
}

TEST(WebsiteSyncMessage, NoReadingBookAndEscapedText) {
  const std::string title = "Quote \" back\\slash\nnew\x01line";
  const std::string json = build({}, {book(2, title, "")}, {}, nullptr);
  JsonDocument doc;
  ASSERT_FALSE(deserializeJson(doc, json));
  EXPECT_EQ(std::string(doc["books"][0]["title"].as<const char*>()), title);
  EXPECT_FALSE(doc["books"][0]["author"].is<const char*>());  // empty author is left out
  EXPECT_FALSE(doc["reading"].is<JsonObjectConst>());
}

TEST(WebsiteSyncMessage, ReaderStats) {
  WebsiteSyncMessage::ReaderStats stats;
  stats.present = true;
  stats.streakDays = 63;
  stats.readerType = "night";
  stats.readerLabel = "Twilight Reader";
  std::string json = build({}, {}, {}, nullptr, stats);
  JsonDocument doc;
  ASSERT_FALSE(deserializeJson(doc, json));
  EXPECT_EQ(doc["stats"]["streakDays"].as<int>(), 63);
  EXPECT_STREQ(doc["stats"]["readerType"], "night");
  EXPECT_STREQ(doc["stats"]["readerLabel"], "Twilight Reader");

  // No clock date: the streak is unknown and left out; a zero streak is still sent.
  stats.streakDays = -1;
  json = build({}, {}, {}, nullptr, stats);
  ASSERT_FALSE(deserializeJson(doc, json));
  EXPECT_FALSE(doc["stats"]["streakDays"].is<int>());
  EXPECT_STREQ(doc["stats"]["readerType"], "night");
  stats.streakDays = 0;
  json = build({}, {}, {}, nullptr, stats);
  ASSERT_FALSE(deserializeJson(doc, json));
  EXPECT_EQ(doc["stats"]["streakDays"].as<int>(), 0);

  // Not present: no "stats" at all.
  json = build({}, {}, {}, nullptr);
  ASSERT_FALSE(deserializeJson(doc, json));
  EXPECT_FALSE(doc["stats"].is<JsonObjectConst>());
}

TEST(WebsiteSyncMessage, ManyBooksAndLongTitles) {
  std::vector<FinishedBookEntry> books;
  for (int i = 0; i < 500; ++i) books.push_back(book(static_cast<uint64_t>(i), std::string(300, 'x'), "A"));
  const std::string json = build({}, books, {}, nullptr);
  JsonDocument doc;
  ASSERT_FALSE(deserializeJson(doc, json));
  EXPECT_EQ(doc["books"].size(), 500u);
  EXPECT_EQ(std::string(doc["books"][499]["title"].as<const char*>()).size(), 300u);
}

TEST(WebsiteSyncMessage, KeysRoundTrip) {
  char hex[17];
  WebsiteSyncMessage::formatKey(0xfedcba9876543210ull, hex);
  EXPECT_STREQ(hex, "fedcba9876543210");
  uint64_t key = 0;
  ASSERT_TRUE(WebsiteSyncMessage::parseKey("FEDCBA9876543210", key));
  EXPECT_EQ(key, 0xfedcba9876543210ull);
  EXPECT_FALSE(WebsiteSyncMessage::parseKey("123", key));
  EXPECT_FALSE(WebsiteSyncMessage::parseKey("zzzzzzzzzzzzzzzz", key));
}

TEST(WebsiteSyncMessage, ParsesReply) {
  const std::string body = R"({"accepted":3,"needCovers":["0000000000000001","bad","00000000000000ff"]})";
  WebsiteSyncMessage::Response reply;
  ASSERT_TRUE(WebsiteSyncMessage::parseResponse(body.data(), body.size(), reply));
  EXPECT_EQ(reply.accepted, 3);
  ASSERT_EQ(reply.needCovers.size(), 2u);
  EXPECT_EQ(reply.needCovers[1], 0xffu);

  const std::string error = R"({"error":"unknown schema"})";
  ASSERT_TRUE(WebsiteSyncMessage::parseResponse(error.data(), error.size(), reply));
  EXPECT_EQ(reply.error, "unknown schema");
  EXPECT_EQ(reply.accepted, -1);

  EXPECT_FALSE(WebsiteSyncMessage::parseResponse("OK", 2, reply));
}

TEST(WebsiteSyncUrl, ClassifiesUrls) {
  using WebsiteSyncUrl::Kind;
  EXPECT_EQ(WebsiteSyncUrl::classify("https://example.com/api/books"), Kind::Https);
  EXPECT_EQ(WebsiteSyncUrl::classify("http://192.168.1.20:8080/books"), Kind::HttpLocal);
  EXPECT_EQ(WebsiteSyncUrl::classify("http://10.0.0.5/books"), Kind::HttpLocal);
  EXPECT_EQ(WebsiteSyncUrl::classify("http://172.16.0.1/books"), Kind::HttpLocal);
  EXPECT_EQ(WebsiteSyncUrl::classify("http://172.31.255.1/books"), Kind::HttpLocal);
  EXPECT_EQ(WebsiteSyncUrl::classify("http://nas.local/books"), Kind::HttpLocal);
  EXPECT_EQ(WebsiteSyncUrl::classify("http://172.32.0.1/books"), Kind::HttpPublic);
  EXPECT_EQ(WebsiteSyncUrl::classify("http://example.com/books"), Kind::HttpPublic);
  EXPECT_EQ(WebsiteSyncUrl::classify("http://192.168.1.300/books"), Kind::HttpPublic);
  EXPECT_EQ(WebsiteSyncUrl::classify("ftp://example.com"), Kind::Invalid);
  EXPECT_EQ(WebsiteSyncUrl::classify("https://user:pw@example.com/"), Kind::Invalid);
  EXPECT_EQ(WebsiteSyncUrl::classify("example.com"), Kind::Invalid);
}

TEST(WebsiteSyncUrl, RedirectOnlyToHttpsSameHost) {
  HttpRedirectPolicy::Url from;
  HttpRedirectPolicy::Url to;
  ASSERT_TRUE(HttpRedirectPolicy::parseUrl("http://nas.local/books", from));
  ASSERT_TRUE(HttpRedirectPolicy::parseUrl("https://nas.local/books", to));
  EXPECT_TRUE(WebsiteSyncUrl::isAllowedRedirect(from, to));
  ASSERT_TRUE(HttpRedirectPolicy::parseUrl("https://other.example/books", to));
  EXPECT_FALSE(WebsiteSyncUrl::isAllowedRedirect(from, to));
  ASSERT_TRUE(HttpRedirectPolicy::parseUrl("http://nas.local/other", to));
  EXPECT_FALSE(WebsiteSyncUrl::isAllowedRedirect(from, to));
}
