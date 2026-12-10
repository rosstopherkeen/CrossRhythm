#pragma once

#include <cstdint>
#include <string_view>

#include "HttpRedirectPolicy.h"

// URL rules for Website Sync targets. Header-only so the native tests can
// check them without the network stack.
//
// - https:// is always allowed.
// - http:// is allowed only for addresses on a home network (10.x, 172.16-31.x,
//   192.168.x, or a .local name), for people who host the receiver at home.
// - One redirect is followed, and only to https:// on the same host.
namespace WebsiteSyncUrl {

enum class Kind : uint8_t { Https, HttpLocal, HttpPublic, Invalid };

inline bool parseIpv4(const std::string_view host, uint8_t (&octets)[4]) {
  int part = 0;
  uint32_t value = 0;
  bool hasDigit = false;
  for (const char c : host) {
    if (c == '.') {
      if (!hasDigit || part >= 3) return false;
      octets[part++] = static_cast<uint8_t>(value);
      value = 0;
      hasDigit = false;
      continue;
    }
    if (c < '0' || c > '9') return false;
    value = value * 10 + static_cast<uint32_t>(c - '0');
    if (value > 255) return false;
    hasDigit = true;
  }
  if (!hasDigit || part != 3) return false;
  octets[3] = static_cast<uint8_t>(value);
  return true;
}

inline bool isLocalHost(const std::string_view host) {
  uint8_t ip[4];
  if (parseIpv4(host, ip)) {
    return ip[0] == 10 || (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) || (ip[0] == 192 && ip[1] == 168);
  }
  constexpr std::string_view LOCAL_SUFFIX = ".local";
  return host.size() > LOCAL_SUFFIX.size() &&
         HttpRedirectPolicy::equalsIgnoreCase(host.substr(host.size() - LOCAL_SUFFIX.size()), LOCAL_SUFFIX);
}

inline Kind classify(const std::string_view url) {
  HttpRedirectPolicy::Url parsed;
  if (!HttpRedirectPolicy::parseUrl(url, parsed)) return Kind::Invalid;
  // Credentials in the URL would be sent in clear text to logs; the token goes in a header instead.
  if (parsed.host.find('@') != std::string::npos) return Kind::Invalid;
  if (parsed.https) return Kind::Https;
  return isLocalHost(parsed.host) ? Kind::HttpLocal : Kind::HttpPublic;
}

inline bool isSendable(const Kind kind) { return kind == Kind::Https || kind == Kind::HttpLocal; }

inline bool isAllowedRedirect(const HttpRedirectPolicy::Url& from, const HttpRedirectPolicy::Url& to) {
  return to.https && HttpRedirectPolicy::equalsIgnoreCase(from.host, to.host);
}

}  // namespace WebsiteSyncUrl
