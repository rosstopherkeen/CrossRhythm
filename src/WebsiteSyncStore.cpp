#include "WebsiteSyncStore.h"

#include <Logging.h>
#include <ObfuscationUtils.h>

#include <algorithm>
#include <utility>

namespace {
constexpr char LOG_TAG[] = "WSYNC";
}

void WebsiteSyncStore::toJson(JsonDocument& doc) const {
  JsonArray arr = doc["sites"].to<JsonArray>();
  for (const auto& site : sites) {
    JsonObject obj = arr.add<JsonObject>();
    obj["name"] = site.name;
    obj["url"] = site.url;
    obj["token_obf"] = obfuscation::obfuscateToBase64(site.token);
    obj["enabled"] = site.enabled;
    obj["sendAuthor"] = site.sendAuthor;
    obj["sendStartDate"] = site.sendStartDate;
    obj["sendReadingTime"] = site.sendReadingTime;
    obj["sendCovers"] = site.sendCovers;
  }
}

bool WebsiteSyncStore::fromJson(JsonVariantConst doc) {
  // A missing or invalid "sites" key is an empty list; a null array iterates zero times.
  sites.clear();
  JsonArrayConst arr = doc["sites"].as<JsonArrayConst>();
  sites.reserve(arr.size());
  bool needsResave = false;

  for (JsonObjectConst obj : arr) {
    WebsiteSyncSite site;
    site.name = obj["name"] | "";
    site.url = obj["url"] | "";
    site.enabled = obj["enabled"] | true;
    site.sendAuthor = obj["sendAuthor"] | true;
    site.sendStartDate = obj["sendStartDate"] | true;
    site.sendReadingTime = obj["sendReadingTime"] | true;
    site.sendCovers = obj["sendCovers"] | true;
    obfuscation::DecodeStatus status = obfuscation::DecodeStatus::INVALID;
    site.token = obfuscation::deobfuscateFromBase64(obj["token_obf"] | "", &status);
    if (status == obfuscation::DecodeStatus::LEGACY && !site.token.empty()) needsResave = true;
    if (status == obfuscation::DecodeStatus::INVALID) {
      site.token.clear();
      LOG_ERR(LOG_TAG, "Ignoring unreadable token for site: %s", site.name.c_str());
    }
    sites.push_back(std::move(site));
  }

  if (needsResave) requestResave();
  return true;
}

void WebsiteSyncStore::release() {
  std::vector<WebsiteSyncSite>().swap(sites);
  loadAttempted_ = false;
}

bool WebsiteSyncStore::addSite(const WebsiteSyncSite& site) {
  ensureLoaded();
  sites.push_back(site);
  return saveToFile();
}

bool WebsiteSyncStore::updateSite(const size_t index, const WebsiteSyncSite& site) {
  ensureLoaded();
  if (index >= sites.size()) return false;
  sites[index] = site;
  return saveToFile();
}

bool WebsiteSyncStore::removeSite(const size_t index) {
  ensureLoaded();
  if (index >= sites.size()) return false;
  sites.erase(sites.begin() + static_cast<ptrdiff_t>(index));
  return saveToFile();
}

const WebsiteSyncSite* WebsiteSyncStore::getSite(const size_t index) const {
  ensureLoaded();
  return index < sites.size() ? &sites[index] : nullptr;
}

bool WebsiteSyncStore::hasEnabledSites() const {
  ensureLoaded();
  return std::any_of(sites.begin(), sites.end(),
                     [](const WebsiteSyncSite& s) { return s.enabled && !s.url.empty(); });
}
