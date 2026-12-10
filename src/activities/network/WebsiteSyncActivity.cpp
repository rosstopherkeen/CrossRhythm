#include "WebsiteSyncActivity.h"

#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <numeric>

#include "AppVersion.h"
#include "MappedInputManager.h"
#include "RecentBooksStore.h"
#include "WebsiteSyncStore.h"
#include "activities/home/RecentBookProgress.h"
#include "activities/reader/BookReadingStats.h"
#include "activities/reader/GlobalReadingStats.h"
#include "activities/reader/ReadingStatsUtils.h"
#include "activities/reader/rhythm/BookStatsScan.h"
#include "activities/reader/rhythm/FinishedBooksIndex.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/WebsiteSyncClient.h"
#include "network/WebsiteSyncMessage.h"

namespace {
constexpr char LOG_TAG[] = "WSYNC";
constexpr char CACHE_ROOT[] = "/.crosspoint";
// E-ink refreshes are slow; redraw progress at most this often.
constexpr unsigned long PROGRESS_RENDER_MS = 1500;
constexpr size_t COVER_CHUNK = 4096;

// ---- Data gathered once per sync and shared by every site ----

// The most recently opened EPUB/XTC book that is not marked finished.
WebsiteSyncMessage::ReadingBook findReadingBook() {
  WebsiteSyncMessage::ReadingBook reading;
  for (const auto& recent : RECENT_BOOKS.getBooks()) {
    const std::string cachePath = BookStatsScan::cachePathForBookPath(recent.path);
    if (cachePath.empty()) continue;  // TXT/Markdown are not synced
    const BookReadingStats stats = BookReadingStats::load(cachePath);
    if (stats.isCompleted) continue;
    reading.present = true;
    reading.key = FinishedBooksIndex::keyForCachePath(cachePath);
    reading.title = recent.title;
    reading.author = recent.author;
    reading.startDate = stats.startDate;
    reading.readingSeconds = stats.totalReadingSeconds;
    const float percent = RecentBookProgress::loadPercent(recent);
    reading.progressPercent = RecentBookProgress::hasPercent(percent) ? RecentBookProgress::wholePercent(percent) : -1;
    break;
  }
  return reading;
}

// Streak and reader type, from the same stats the home screen shows: every
// device's when synced stats exist, else this device's.
WebsiteSyncMessage::ReaderStats findReaderStats(const ReadingStatsDate* today) {
  const GlobalReadingStats local = GlobalReadingStats::load();
  const GlobalReadingStats stats =
      GlobalReadingStats::hasSyncedStats() ? GlobalReadingStats::loadAggregated(local) : local;

  WebsiteSyncMessage::ReaderStats out;
  out.present = true;
  if (today) out.streakDays = stats.currentReadingStreak(today);

  // Reader type is the time of day with the most reading, as on the home screen.
  const auto& seconds = stats.timeOfDaySeconds;
  if (std::accumulate(seconds.begin(), seconds.end(), 0u) == 0) {
    out.readerType = "new";
    out.readerLabel = tr(STR_STATS_NEW_READER);
    return out;
  }
  const auto bucket = static_cast<ReadingTimeBucket>(
      std::distance(seconds.begin(), std::max_element(seconds.begin(), seconds.end())));
  switch (bucket) {
    case ReadingTimeBucket::Morning:
      out.readerType = "morning";
      out.readerLabel = tr(STR_STATS_MORNING_READER);
      break;
    case ReadingTimeBucket::Afternoon:
      out.readerType = "afternoon";
      out.readerLabel = tr(STR_STATS_AFTERNOON_READER);
      break;
    case ReadingTimeBucket::Evening:
      out.readerType = "evening";
      out.readerLabel = tr(STR_STATS_EVENING_READER);
      break;
    case ReadingTimeBucket::Night:
    default:
      out.readerType = "night";
      out.readerLabel = tr(STR_STATS_NIGHT_READER);
      break;
  }
  return out;
}

struct MessageCtx {
  const WebsiteSyncMessage::Options* options;
  const WebsiteSyncMessage::Device* device;
  const ReadingStatsDate* sentAt;
  const std::vector<FinishedBookEntry>* books;
  const WebsiteSyncMessage::ReadingBook* reading;
  const WebsiteSyncMessage::ReaderStats* stats;
};

bool produceMessage(void* ctx, const WebsiteSyncClient::Writer write, void* writeCtx) {
  const auto* m = static_cast<const MessageCtx*>(ctx);
  return WebsiteSyncMessage::write(write, writeCtx, *m->options, *m->device, m->sentAt, *m->books, *m->reading,
                                   *m->stats);
}

// ---- Covers ----

struct KeyPath {
  uint64_t key;
  std::string cachePath;
};

// One walk over /.crosspoint finds the cache folder of every requested key.
// (A walk per key would read the directory once per cover.)
std::vector<KeyPath> findCachePaths(const std::vector<uint64_t>& keys) {
  std::vector<KeyPath> found;
  found.reserve(keys.size());
  HalFile dir = Storage.open(CACHE_ROOT);
  if (!dir) {
    LOG_ERR(LOG_TAG, "Cannot open %s", CACHE_ROOT);
    return found;
  }
  if (!dir.isDirectory()) {
    dir.close();
    return found;
  }
  char name[96];
  for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    const bool isDirectory = entry.isDirectory();
    const size_t nameLen = entry.getName(name, sizeof(name));
    entry.close();
    if (!isDirectory || nameLen == 0) continue;
    std::string path = std::string(CACHE_ROOT) + "/" + name;
    const uint64_t key = FinishedBooksIndex::keyForCachePath(path);
    if (std::find(keys.begin(), keys.end(), key) != keys.end()) found.push_back({key, std::move(path)});
  }
  dir.close();
  return found;
}

// The book's original cover image (EPUB), else the generated BMP (XTC has no other).
bool findCoverFile(const std::string& cachePath, std::string& outPath, const char*& outType) {
  static const struct {
    const char* name;
    const char* type;
  } CANDIDATES[] = {{"/cover_src.jpg", "image/jpeg"}, {"/cover_src.png", "image/png"}, {"/cover.bmp", "image/bmp"}};
  for (const auto& candidate : CANDIDATES) {
    std::string path = cachePath + candidate.name;
    if (Storage.exists(path.c_str())) {
      outPath = std::move(path);
      outType = candidate.type;
      return true;
    }
  }
  return false;
}

struct CoverCtx {
  const std::string* path;
  char* buffer;
};

bool produceCover(void* ctx, const WebsiteSyncClient::Writer write, void* writeCtx) {
  const auto* c = static_cast<const CoverCtx*>(ctx);
  FsFile file;
  if (!Storage.openFileForRead(LOG_TAG, *c->path, file)) return false;
  bool ok = true;
  while (ok) {
    const int n = file.read(c->buffer, COVER_CHUNK);
    if (n < 0) {
      LOG_ERR(LOG_TAG, "Read failed: %s", c->path->c_str());
      ok = false;
      break;
    }
    if (n == 0) break;
    ok = write(writeCtx, c->buffer, static_cast<size_t>(n));
  }
  file.close();
  return ok;
}

size_t fileSize(const std::string& path) {
  FsFile file;
  if (!Storage.openFileForRead(LOG_TAG, path, file)) return 0;
  const size_t size = file.fileSize();
  file.close();
  return size;
}

// ---- Result text ----

std::string formatText(const char* format, const unsigned a, const unsigned b = 0) {
  char buf[96];
  snprintf(buf, sizeof(buf), format, a, b);
  return buf;
}

std::string describeFailure(const WebsiteSyncClient::Result& result) {
  using WebsiteSyncClient::Outcome;
  switch (result.outcome) {
    case Outcome::TokenRejected:
      return tr(STR_SYNC_TOKEN_REJECTED);
    case Outcome::UrlNotAllowed:
      return tr(STR_SITE_HTTP_PUBLIC_ERROR);
    case Outcome::ConnectFailed:
    case Outcome::OutOfMemory:
    case Outcome::BodyFailed:
      return tr(STR_SYNC_CONNECT_FAILED);
    case Outcome::HttpError:
    case Outcome::Ok:
      break;
  }
  WebsiteSyncMessage::Response reply;
  if (WebsiteSyncMessage::parseResponse(result.reply.data(), result.reply.size(), reply) && !reply.error.empty()) {
    return reply.error;  // cut to fit when drawn
  }
  char buf[24];
  snprintf(buf, sizeof(buf), tr(STR_SYNC_HTTP_STATUS), result.status);
  return buf;
}
}  // namespace

WebsiteSyncActivity::WebsiteSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const Mode mode)
    : Activity("WebsiteSync", renderer, mappedInput), mode(mode) {}

void WebsiteSyncActivity::onEnter() {
  Activity::onEnter();
  results.clear();
  progressSite.clear();
  progressDetail.clear();
  state = mode == Mode::NotSetUp ? State::NotSetUp : State::Pending;
  requestUpdate();
}

void WebsiteSyncActivity::onExit() {
  WEBSITE_SYNC_STORE.release();
  Activity::onExit();
}

void WebsiteSyncActivity::loop() {
  if (state == State::Pending) {
    {
      RenderLock lock(*this);
      state = State::Running;
      progressDetail = tr(STR_SYNC_SENDING_BOOKS);
    }
    requestUpdateAndWait();
    runSync();
    {
      RenderLock lock(*this);
      state = State::Done;
    }
    requestUpdate(true);
    return;
  }
  if (state == State::Running) return;

  if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
      mappedInput.wasPressed(MappedInputManager::Button::Back) ||
      mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    mappedInput.suppressNextBackRelease();
    finish();
  }
}

void WebsiteSyncActivity::setProgress(const std::string& site, const std::string& detail, const bool force) {
  const unsigned long now = millis();
  {
    RenderLock lock(*this);
    progressSite = site;
    progressDetail = detail;
  }
  if (force || now - lastProgressRender >= PROGRESS_RENDER_MS) {
    lastProgressRender = now;
    requestUpdate();
  }
}

void WebsiteSyncActivity::runSync() {
  // Load every site, including its token, fresh from disk.
  WEBSITE_SYNC_STORE.loadFromFile();
  const std::vector<WebsiteSyncSite> sites = WEBSITE_SYNC_STORE.getSites();

  // Sync with per-book stats so times and dates match the book screens.
  const std::vector<FinishedBookEntry> books = FinishedBooksIndex::load(0, /*syncWithBookStats=*/true);
  const WebsiteSyncMessage::ReadingBook reading = findReadingBook();
  ReadingStatsDateTime now;
  const bool hasDate = getCurrentLocalReadingStatsDateTime(now);
  const WebsiteSyncMessage::ReaderStats readerStats = findReaderStats(hasDate ? &now.date : nullptr);
  const WebsiteSyncMessage::Device device{AppVersion::version(), CROSSINK_FIRMWARE_DEVICE_TYPE};
  LOG_INF(LOG_TAG, "Syncing %u finished books (reading: %s) to %u sites", static_cast<unsigned>(books.size()),
          reading.present ? "yes" : "no", static_cast<unsigned>(sites.size()));

  // Allocated once and reused for every cover upload.
  std::unique_ptr<char[]> coverBuffer;

  for (const auto& site : sites) {
    if (!site.enabled || site.url.empty()) continue;
    const std::string siteName = site.name.empty() ? site.url : site.name;
    SiteResult siteResult;
    siteResult.name = siteName;
    setProgress(siteName, tr(STR_SYNC_SENDING_BOOKS), true);

    // 1. The books message.
    const WebsiteSyncMessage::Options options{site.sendAuthor, site.sendStartDate, site.sendReadingTime};
    MessageCtx messageCtx{&options, &device, hasDate ? &now.date : nullptr, &books, &reading, &readerStats};
    WebsiteSyncClient::Request request;
    request.url = site.url;
    request.token = site.token;
    request.body.length =
        WebsiteSyncMessage::measure(options, device, messageCtx.sentAt, books, reading, readerStats);
    request.body.contentType = "application/json";
    request.body.produce = produceMessage;
    request.body.producerCtx = &messageCtx;
    const WebsiteSyncClient::Result sent = WebsiteSyncClient::post(request);

    if (sent.outcome != WebsiteSyncClient::Outcome::Ok) {
      siteResult.books = describeFailure(sent);
      LOG_ERR(LOG_TAG, "Site %s: %s", siteName.c_str(), siteResult.books.c_str());
      results.push_back(std::move(siteResult));
      continue;
    }

    WebsiteSyncMessage::Response reply;
    WebsiteSyncMessage::parseResponse(sent.reply.data(), sent.reply.size(), reply);
    const unsigned accepted = reply.accepted >= 0 ? static_cast<unsigned>(reply.accepted)
                                                  : static_cast<unsigned>(books.size());
    siteResult.books = formatText(tr(STR_SYNC_BOOKS_OK), accepted);

    // 2. Covers the site asked for.
    if (site.sendCovers && !reply.needCovers.empty()) {
      if (!coverBuffer) coverBuffer = makeUniqueNoThrow<char[]>(COVER_CHUNK);
      if (!coverBuffer) {
        LOG_ERR(LOG_TAG, "OOM: %u byte cover buffer", static_cast<unsigned>(COVER_CHUNK));
        siteResult.covers = tr(STR_SYNC_CONNECT_FAILED);
        results.push_back(std::move(siteResult));
        continue;
      }
      const std::vector<KeyPath> paths = findCachePaths(reply.needCovers);
      const unsigned asked = static_cast<unsigned>(reply.needCovers.size());
      unsigned uploaded = 0;
      unsigned done = 0;
      for (const auto& keyPath : paths) {
        setProgress(siteName, formatText(tr(STR_SYNC_UPLOADING_COVERS), done, asked), false);
        ++done;
        std::string coverPath;
        const char* coverType = nullptr;
        if (!findCoverFile(keyPath.cachePath, coverPath, coverType)) continue;  // no cover cached
        const size_t size = fileSize(coverPath);
        if (size == 0) continue;

        char keyHex[17];
        WebsiteSyncMessage::formatKey(keyPath.key, keyHex);
        CoverCtx coverCtx{&coverPath, coverBuffer.get()};
        WebsiteSyncClient::Request coverRequest;
        coverRequest.url = site.url;
        coverRequest.token = site.token;
        coverRequest.body.length = size;
        coverRequest.body.contentType = coverType;
        coverRequest.body.produce = produceCover;
        coverRequest.body.producerCtx = &coverCtx;
        coverRequest.extraHeaderName = "X-Book-Key";
        coverRequest.extraHeaderValue = keyHex;
        const WebsiteSyncClient::Result coverSent = WebsiteSyncClient::post(coverRequest);
        if (coverSent.outcome == WebsiteSyncClient::Outcome::Ok) {
          ++uploaded;
          continue;
        }
        if (coverSent.outcome == WebsiteSyncClient::Outcome::BodyFailed) continue;  // this file only
        // The site or the connection failed: stop; the next sync asks again.
        LOG_ERR(LOG_TAG, "Cover upload stopped for %s: %s", siteName.c_str(), describeFailure(coverSent).c_str());
        break;
      }
      siteResult.covers = uploaded == asked ? formatText(tr(STR_SYNC_COVERS_OK), uploaded)
                                            : formatText(tr(STR_SYNC_COVERS_PARTIAL), uploaded, asked);
    }
    results.push_back(std::move(siteResult));
  }
}

void WebsiteSyncActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();

  renderer.clearScreen();
  const Rect header{0, metrics.topPadding, pageWidth, TouchHeaderBackButton::height(metrics, mappedInput)};
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, header, tr(STR_SYNC_TO_WEBSITE), false);
  } else {
    GUI.drawHeader(renderer, header, tr(STR_SYNC_TO_WEBSITE));
  }

  const int sidePadding = metrics.contentSidePadding;
  const int textWidth = pageWidth - 2 * sidePadding;
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const int smallLineHeight = renderer.getLineHeight(SMALL_FONT_ID);

  if (state == State::NotSetUp) {
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2, tr(STR_WEBSITE_SYNC_NOT_SET_UP), true,
                              EpdFontFamily::BOLD);
  } else if (state == State::Pending || state == State::Running) {
    const int y = pageHeight / 2 - lineHeight;
    if (!progressSite.empty()) {
      const auto site = renderer.truncatedText(UI_10_FONT_ID, progressSite.c_str(), textWidth, EpdFontFamily::BOLD);
      renderer.drawCenteredText(UI_10_FONT_ID, y, site.c_str(), true, EpdFontFamily::BOLD);
    }
    renderer.drawCenteredText(UI_10_FONT_ID, y + lineHeight + 8, progressDetail.c_str(), true);
  } else {
    int y = header.y + header.height + metrics.verticalSpacing * 2;
    if (results.empty()) {
      renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2, tr(STR_WEBSITE_SYNC_NOT_SET_UP), true,
                                EpdFontFamily::BOLD);
    }
    const int bottom = pageHeight - metrics.buttonHintsHeight;
    for (const auto& result : results) {
      if (y + lineHeight + 2 * smallLineHeight > bottom) break;
      const auto name = renderer.truncatedText(UI_10_FONT_ID, result.name.c_str(), textWidth, EpdFontFamily::BOLD);
      renderer.drawText(UI_10_FONT_ID, sidePadding, y, name.c_str(), true, EpdFontFamily::BOLD);
      y += lineHeight + 4;
      const auto books = renderer.truncatedText(SMALL_FONT_ID, result.books.c_str(), textWidth);
      renderer.drawText(SMALL_FONT_ID, sidePadding, y, books.c_str(), true);
      y += smallLineHeight;
      if (!result.covers.empty()) {
        const auto covers = renderer.truncatedText(SMALL_FONT_ID, result.covers.c_str(), textWidth);
        renderer.drawText(SMALL_FONT_ID, sidePadding, y, covers.c_str(), true);
        y += smallLineHeight;
      }
      y += metrics.verticalSpacing * 2;
    }
  }

  const bool canLeave = state == State::NotSetUp || state == State::Done;
  const auto labels = mappedInput.mapLabels(
      canLeave ? mappedInput.withBackArrow(tr(STR_BACK)) : MappedInputManager::Label(""), "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer(screenTransitionRefresh.modeFor(static_cast<uint8_t>(state)));
}
