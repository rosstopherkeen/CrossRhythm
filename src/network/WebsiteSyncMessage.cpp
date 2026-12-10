#include "WebsiteSyncMessage.h"

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>

namespace WebsiteSyncMessage {
namespace {

// Small wrapper so the message code reads as a sequence of writes that stop
// at the first failure.
struct Out {
  Writer writer;
  void* ctx;
  bool ok = true;

  void raw(const char* data, const size_t len) {
    if (ok && len > 0) ok = writer(ctx, data, len);
  }
  void raw(const char* text) { raw(text, strlen(text)); }

  // JSON string with escaping. Safe runs are written in one call.
  void str(const char* text, const size_t len) {
    raw("\"", 1);
    size_t runStart = 0;
    for (size_t i = 0; i < len; ++i) {
      const auto c = static_cast<unsigned char>(text[i]);
      if (c >= 0x20 && c != '"' && c != '\\') continue;
      raw(text + runStart, i - runStart);
      char esc[8];
      switch (c) {
        case '"':
          raw("\\\"", 2);
          break;
        case '\\':
          raw("\\\\", 2);
          break;
        case '\n':
          raw("\\n", 2);
          break;
        case '\r':
          raw("\\r", 2);
          break;
        case '\t':
          raw("\\t", 2);
          break;
        default:
          snprintf(esc, sizeof(esc), "\\u%04x", c);
          raw(esc, 6);
          break;
      }
      runStart = i + 1;
    }
    raw(text + runStart, len - runStart);
    raw("\"", 1);
  }
  void str(const std::string& text) { str(text.data(), text.size()); }
  void str(const char* text) { str(text, strlen(text)); }

  void field(const char* name) {
    str(name);
    raw(":", 1);
  }
  void comma() { raw(",", 1); }

  void number(const uint32_t value) {
    char buf[12];
    const int n = snprintf(buf, sizeof(buf), "%lu", static_cast<unsigned long>(value));
    raw(buf, static_cast<size_t>(n));
  }

  void date(const ReadingStatsDate& d) {
    char buf[16];
    const int n = snprintf(buf, sizeof(buf), "\"%04u-%02u-%02u\"", static_cast<unsigned>(d.year),
                           static_cast<unsigned>(d.month), static_cast<unsigned>(d.day));
    raw(buf, static_cast<size_t>(n));
  }

  void key(const uint64_t value) {
    char hex[17];
    formatKey(value, hex);
    str(hex, 16);
  }
};

void writeBook(Out& out, const Options& options, const FinishedBookEntry& book) {
  out.raw("{", 1);
  out.field("key");
  out.key(book.pathKey);
  out.comma();
  out.field("title");
  out.str(book.title);
  if (options.author && !book.author.empty()) {
    out.comma();
    out.field("author");
    out.str(book.author);
  }
  if (options.startDate && book.startDate.isValid()) {
    out.comma();
    out.field("started");
    out.date(book.startDate);
  }
  if (book.finishedDate.isValid()) {
    out.comma();
    out.field("finished");
    out.date(book.finishedDate);
  }
  if (options.readingTime) {
    out.comma();
    out.field("readingSeconds");
    out.number(book.totalReadingSeconds);
  }
  out.raw("}", 1);
}

void writeReading(Out& out, const Options& options, const ReadingBook& book) {
  out.raw("{", 1);
  out.field("key");
  out.key(book.key);
  out.comma();
  out.field("title");
  out.str(book.title);
  if (options.author && !book.author.empty()) {
    out.comma();
    out.field("author");
    out.str(book.author);
  }
  if (options.startDate && book.startDate.isValid()) {
    out.comma();
    out.field("started");
    out.date(book.startDate);
  }
  if (book.progressPercent >= 0) {
    out.comma();
    out.field("progress");
    out.number(static_cast<uint32_t>(book.progressPercent > 100 ? 100 : book.progressPercent));
  }
  if (options.readingTime) {
    out.comma();
    out.field("readingSeconds");
    out.number(book.readingSeconds);
  }
  out.raw("}", 1);
}

void writeStats(Out& out, const ReaderStats& stats) {
  out.raw("{", 1);
  bool first = true;
  if (stats.streakDays >= 0) {
    out.field("streakDays");
    out.number(static_cast<uint32_t>(stats.streakDays));
    first = false;
  }
  if (stats.readerType && stats.readerType[0] != '\0') {
    if (!first) out.comma();
    out.field("readerType");
    out.str(stats.readerType);
    first = false;
  }
  if (!stats.readerLabel.empty()) {
    if (!first) out.comma();
    out.field("readerLabel");
    out.str(stats.readerLabel);
  }
  out.raw("}", 1);
}

bool countBytes(void* ctx, const char*, const size_t len) {
  *static_cast<size_t*>(ctx) += len;
  return true;
}

}  // namespace

void formatKey(const uint64_t key, char (&out)[17]) {
  snprintf(out, sizeof(out), "%08lx%08lx", static_cast<unsigned long>(key >> 32),
           static_cast<unsigned long>(key & 0xFFFFFFFFu));
}

bool parseKey(const char* text, uint64_t& key) {
  if (!text || strlen(text) != 16) return false;
  uint64_t value = 0;
  for (int i = 0; i < 16; ++i) {
    const char c = text[i];
    uint8_t digit;
    if (c >= '0' && c <= '9') {
      digit = static_cast<uint8_t>(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      digit = static_cast<uint8_t>(c - 'a' + 10);
    } else if (c >= 'A' && c <= 'F') {
      digit = static_cast<uint8_t>(c - 'A' + 10);
    } else {
      return false;
    }
    value = (value << 4) | digit;
  }
  key = value;
  return true;
}

bool write(const Writer writer, void* ctx, const Options& options, const Device& device,
           const ReadingStatsDate* sentAt, const std::vector<FinishedBookEntry>& books, const ReadingBook& reading,
           const ReaderStats& stats) {
  Out out{writer, ctx};
  out.raw("{", 1);
  out.field("schema");
  out.str(SCHEMA);
  out.comma();
  out.field("device");
  out.raw("{", 1);
  out.field("firmware");
  out.str(device.firmware);
  out.comma();
  out.field("board");
  out.str(device.board);
  out.raw("}", 1);
  if (sentAt && sentAt->isValid()) {
    out.comma();
    out.field("sentAt");
    out.date(*sentAt);
  }
  out.comma();
  out.field("books");
  out.raw("[", 1);
  for (size_t i = 0; i < books.size() && out.ok; ++i) {
    if (i > 0) out.comma();
    writeBook(out, options, books[i]);
  }
  out.raw("]", 1);
  if (reading.present) {
    out.comma();
    out.field("reading");
    writeReading(out, options, reading);
  }
  if (stats.present) {
    out.comma();
    out.field("stats");
    writeStats(out, stats);
  }
  out.raw("}", 1);
  return out.ok;
}

size_t measure(const Options& options, const Device& device, const ReadingStatsDate* sentAt,
               const std::vector<FinishedBookEntry>& books, const ReadingBook& reading, const ReaderStats& stats) {
  size_t total = 0;
  write(countBytes, &total, options, device, sentAt, books, reading, stats);
  return total;
}

bool parseResponse(const char* body, const size_t len, Response& out) {
  out = Response{};
  if (!body || len == 0) return false;
  JsonDocument doc;
  if (deserializeJson(doc, body, len)) return false;
  if (!doc.is<JsonObjectConst>()) return false;

  if (doc["accepted"].is<int>()) out.accepted = doc["accepted"].as<int>();
  const char* error = doc["error"] | "";
  out.error = error;
  JsonArrayConst covers = doc["needCovers"].as<JsonArrayConst>();
  out.needCovers.reserve(covers.size());
  for (JsonVariantConst item : covers) {
    uint64_t key = 0;
    if (parseKey(item.as<const char*>(), key)) out.needCovers.push_back(key);
  }
  return true;
}

}  // namespace WebsiteSyncMessage
