#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Sends one POST for Sync to Website.
//
// - https:// is checked against the public CA bundle (no setInsecure()).
// - http:// is allowed only for home network addresses (WebsiteSyncUrl).
// - 15 s timeout; one redirect at most, and only to https:// on the same host.
// - The body is streamed from a callback, so the books message and cover
//   files never have to be held in memory whole. In the simulator, which has
//   no streaming writes, the body is collected first and sent in one piece.
namespace WebsiteSyncClient {

enum class Outcome : uint8_t {
  Ok,             // 2xx
  TokenRejected,  // 401 / 403
  HttpError,      // any other status; see status and error
  ConnectFailed,  // DNS, TCP, TLS or timeout
  UrlNotAllowed,  // not https://, and not http:// on a home network
  OutOfMemory,
  BodyFailed,  // the body callback failed (e.g. SD read error)
};

// Receives body bytes from the producer. Returns false to stop.
using Writer = bool (*)(void* ctx, const char* data, size_t len);

struct Body {
  size_t length = 0;
  const char* contentType = "application/json";
  // Writes exactly `length` bytes through `write`. May run twice (redirect).
  bool (*produce)(void* producerCtx, Writer write, void* writeCtx) = nullptr;
  void* producerCtx = nullptr;
};

struct Request {
  std::string url;
  std::string token;
  Body body;
  const char* extraHeaderName = nullptr;  // e.g. "X-Book-Key"
  const char* extraHeaderValue = nullptr;
};

struct Result {
  Outcome outcome = Outcome::ConnectFailed;
  int status = 0;
  std::string reply;  // response body (bounded)
};

Result post(const Request& request);

}  // namespace WebsiteSyncClient
