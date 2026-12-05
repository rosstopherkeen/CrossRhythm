#include "WebsiteSyncClient.h"

#include <Arduino.h>
#include <Logging.h>
#include <esp_http_client.h>
#include <strings.h>

#ifndef SIMULATOR
#include <esp_crt_bundle.h>
#endif

#include <algorithm>
#include <string>

#include "AppVersion.h"
#include "network/HttpRedirectPolicy.h"
#include "network/WebsiteSyncUrl.h"

namespace WebsiteSyncClient {
namespace {
constexpr char LOG_TAG[] = "WSYNC";
constexpr int TIMEOUT_MS = 15000;
constexpr int RX_BUFFER = 4096;
constexpr int TX_BUFFER = 1024;
constexpr int MAX_HOPS = 2;  // the request plus one redirect
// The reply is a small JSON object; needCovers is the only part that grows
// (about 20 bytes per book). The reply is held in a std::string, which aborts
// if it cannot allocate, so the bound follows the memory the board has: with
// PSRAM (S3) about 50,000 keys fit; without it (C3) about 1,600.
#if CONFIG_SPIRAM
constexpr size_t MAX_REPLY_BYTES = 1024 * 1024;
#else
constexpr size_t MAX_REPLY_BYTES = 32 * 1024;
#endif

bool isRedirect(const int status) {
  return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

esp_err_t captureLocationHeader(esp_http_client_event_t* evt) {
  auto* location = static_cast<std::string*>(evt->user_data);
  if (evt->event_id == HTTP_EVENT_ON_HEADER && location != nullptr && evt->header_key != nullptr &&
      evt->header_value != nullptr && strcasecmp(evt->header_key, "Location") == 0) {
    location->assign(evt->header_value);
  }
  return ESP_OK;
}

void setHeaders(esp_http_client_handle_t client, const Request& request, const char* userAgent) {
  esp_http_client_set_header(client, "Content-Type", request.body.contentType);
  esp_http_client_set_header(client, "User-Agent", userAgent);
  if (!request.token.empty()) {
    const std::string auth = "Bearer " + request.token;
    esp_http_client_set_header(client, "Authorization", auth.c_str());
  }
  if (request.extraHeaderName && request.extraHeaderValue) {
    esp_http_client_set_header(client, request.extraHeaderName, request.extraHeaderValue);
  }
}

Outcome outcomeForStatus(const int status) {
  if (status >= 200 && status < 300) return Outcome::Ok;
  if (status == 401 || status == 403) return Outcome::TokenRejected;
  return Outcome::HttpError;
}

// Reads the reply body. Bodies over MAX_REPLY_BYTES are cut.
bool readReply(esp_http_client_handle_t client, std::string& out) {
  out.clear();
  char chunk[512];
  while (out.size() < MAX_REPLY_BYTES) {
    const int n = esp_http_client_read(client, chunk, sizeof(chunk));
    if (n < 0) return false;
    if (n == 0) break;
    out.append(chunk, static_cast<size_t>(std::min<size_t>(static_cast<size_t>(n), MAX_REPLY_BYTES - out.size())));
  }
  return true;
}

#ifndef SIMULATOR
struct StreamCtx {
  esp_http_client_handle_t client;
  size_t written = 0;
};

bool writeToClient(void* ctx, const char* data, const size_t len) {
  auto* stream = static_cast<StreamCtx*>(ctx);
  size_t offset = 0;
  while (offset < len) {
    const int n = esp_http_client_write(stream->client, data + offset, static_cast<int>(len - offset));
    if (n <= 0) return false;
    offset += static_cast<size_t>(n);
  }
  stream->written += len;
  return true;
}
#else
bool appendToString(void* ctx, const char* data, const size_t len) {
  static_cast<std::string*>(ctx)->append(data, len);
  return true;
}
#endif

}  // namespace

Result post(const Request& request) {
  Result result;
  char userAgent[96];
  snprintf(userAgent, sizeof(userAgent), "CrossRhythm/%s (%s)", AppVersion::version(), CROSSINK_FIRMWARE_DEVICE_TYPE);

  std::string currentUrl = request.url;
  for (int hop = 0; hop < MAX_HOPS; ++hop) {
    if (!WebsiteSyncUrl::isSendable(WebsiteSyncUrl::classify(currentUrl))) {
      LOG_ERR(LOG_TAG, "URL not allowed (https://, or http:// on a home network only)");
      result.outcome = Outcome::UrlNotAllowed;
      return result;
    }

    std::string location;
    esp_http_client_config_t config = {};
    config.url = currentUrl.c_str();
    config.method = HTTP_METHOD_POST;
    config.timeout_ms = TIMEOUT_MS;
    config.buffer_size = RX_BUFFER;
    config.buffer_size_tx = TX_BUFFER;
    config.keep_alive_enable = false;
    config.event_handler = captureLocationHeader;
    config.user_data = &location;
#ifndef SIMULATOR
    config.crt_bundle_attach = esp_crt_bundle_attach;
#endif

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
      LOG_ERR(LOG_TAG, "HTTP client init failed (free=%u)", static_cast<unsigned>(ESP.getFreeHeap()));
      result.outcome = Outcome::OutOfMemory;
      return result;
    }
    setHeaders(client, request, userAgent);

#ifndef SIMULATOR
    esp_err_t err = esp_http_client_open(client, static_cast<int>(request.body.length));
    if (err != ESP_OK) {
      LOG_ERR(LOG_TAG, "Connect failed: %s", esp_err_to_name(err));
      esp_http_client_cleanup(client);
      result.outcome = Outcome::ConnectFailed;
      return result;
    }
    StreamCtx stream{client};
    const bool bodyOk = request.body.produce(request.body.producerCtx, writeToClient, &stream);
    if (!bodyOk || stream.written != request.body.length) {
      LOG_ERR(LOG_TAG, "Body write failed (%u of %u bytes)", static_cast<unsigned>(stream.written),
              static_cast<unsigned>(request.body.length));
      esp_http_client_cleanup(client);
      result.outcome = bodyOk ? Outcome::ConnectFailed : Outcome::BodyFailed;
      return result;
    }
#else
    // The simulator's client sends a body only through set_post_field.
    std::string body;
    body.reserve(request.body.length);
    if (!request.body.produce(request.body.producerCtx, appendToString, &body)) {
      esp_http_client_cleanup(client);
      result.outcome = Outcome::BodyFailed;
      return result;
    }
    esp_http_client_set_post_field(client, body.data(), static_cast<int>(body.size()));
    if (esp_http_client_open(client, 0) != ESP_OK) {
      LOG_ERR(LOG_TAG, "Connect failed");
      esp_http_client_cleanup(client);
      result.outcome = Outcome::ConnectFailed;
      return result;
    }
#endif

    if (esp_http_client_fetch_headers(client) < 0) {
      LOG_ERR(LOG_TAG, "No response headers");
      esp_http_client_cleanup(client);
      result.outcome = Outcome::ConnectFailed;
      return result;
    }
    result.status = esp_http_client_get_status_code(client);

    if (isRedirect(result.status)) {
      const std::string next = HttpRedirectPolicy::buildRedirectUrl(currentUrl, location);
      HttpRedirectPolicy::Url from;
      HttpRedirectPolicy::Url to;
      esp_http_client_cleanup(client);
      if (hop + 1 >= MAX_HOPS || location.empty() || !HttpRedirectPolicy::parseUrl(currentUrl, from) ||
          !HttpRedirectPolicy::parseUrl(next, to) || !WebsiteSyncUrl::isAllowedRedirect(from, to)) {
        LOG_ERR(LOG_TAG, "Redirect refused (HTTP %d): only one, to https:// on the same host", result.status);
        result.outcome = Outcome::HttpError;
        return result;
      }
      LOG_DBG(LOG_TAG, "Following redirect to %s", to.host.c_str());
      currentUrl = next;
      continue;
    }

    if (!readReply(client, result.reply)) {
      LOG_ERR(LOG_TAG, "Reply read failed after %u bytes", static_cast<unsigned>(result.reply.size()));
    }
    esp_http_client_cleanup(client);
    result.outcome = outcomeForStatus(result.status);
    if (result.outcome != Outcome::Ok) LOG_ERR(LOG_TAG, "Site replied HTTP %d", result.status);
    return result;
  }

  result.outcome = Outcome::HttpError;
  return result;
}

}  // namespace WebsiteSyncClient
