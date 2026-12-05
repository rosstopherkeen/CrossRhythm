#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "activities/reader/rhythm/FinishedBooksIndex.h"

// Builds the "crossrhythm.books/1" message that Sync to Website POSTs, and
// reads the site's reply. The contract is documented in docs/website-sync.md.
// No network code here, so the native tests cover it.
namespace WebsiteSyncMessage {

constexpr char SCHEMA[] = "crossrhythm.books/1";

// What each book entry includes (the site's switches). Key, title and dates
// of finishing are always sent.
struct Options {
  bool author = true;
  bool startDate = true;
  bool readingTime = true;
};

struct Device {
  const char* firmware = "";
  const char* board = "";
};

// The most recently opened EPUB/XTC book that is not marked finished.
struct ReadingBook {
  bool present = false;
  uint64_t key = 0;
  std::string title;
  std::string author;
  ReadingStatsDate startDate;
  uint32_t readingSeconds = 0;
  int progressPercent = -1;  // 0-100, or -1 when unknown
};

// Reader stats across books, as the home screen shows them. Sent as "stats".
struct ReaderStats {
  bool present = false;
  int streakDays = -1;            // current reading streak, or -1 when unknown (no clock date)
  const char* readerType = "";    // "morning", "afternoon", "evening", "night" or "new"
  std::string readerLabel;        // the device's wording, e.g. "Twilight Reader"
};

// Receives the message in pieces. Returns false to stop writing.
using Writer = bool (*)(void* ctx, const char* data, size_t len);

// Writes the whole message. sentAt may be null (no clock date known).
bool write(Writer writer, void* ctx, const Options& options, const Device& device, const ReadingStatsDate* sentAt,
           const std::vector<FinishedBookEntry>& books, const ReadingBook& reading, const ReaderStats& stats);

// Byte length of the same message, for the Content-Length header.
size_t measure(const Options& options, const Device& device, const ReadingStatsDate* sentAt,
               const std::vector<FinishedBookEntry>& books, const ReadingBook& reading, const ReaderStats& stats);

// Keys travel as 16 lowercase hex digits.
void formatKey(uint64_t key, char (&out)[17]);
bool parseKey(const char* text, uint64_t& key);

struct Response {
  int accepted = -1;               // -1 when the reply has no "accepted"
  std::vector<uint64_t> needCovers;  // keys the site has no cover for
  std::string error;               // "error" text, if any
};

// Parses a JSON reply body. Returns false when the body is not a JSON object.
bool parseResponse(const char* body, size_t len, Response& out);

}  // namespace WebsiteSyncMessage
