#pragma once
#include <ArduinoJson.h>
#include <PersistableStore.h>

#include <cstddef>
#include <string>
#include <vector>

// One website that "Sync to Website" sends finished books to. The site
// implements the receiver described in docs/website-sync.md.
struct WebsiteSyncSite {
  std::string name;
  std::string url;
  std::string token;  // Plaintext in memory; obfuscated with the device key on disk
  bool enabled = true;
  // What each book entry includes. Title, key and finish date are always sent.
  bool sendAuthor = true;
  bool sendStartDate = true;
  bool sendReadingTime = true;
  bool sendCovers = true;
};

/**
 * Website Sync targets, saved to /.crosspoint/website_sync.json. Tokens are
 * obfuscated the same way as OPDS passwords. There is no limit on the number
 * of sites.
 */
class WebsiteSyncStore : public PersistableStore<WebsiteSyncStore> {
 private:
  std::vector<WebsiteSyncSite> sites;

  WebsiteSyncStore() = default;

  friend class PersistableStore<WebsiteSyncStore>;

 public:
  static const char* getFilePath() { return "/.crosspoint/website_sync.json"; }
  void toJson(JsonDocument& doc) const;
  bool fromJson(JsonVariantConst doc);
  void release();

  bool addSite(const WebsiteSyncSite& site);
  bool updateSite(size_t index, const WebsiteSyncSite& site);
  bool removeSite(size_t index);

  const std::vector<WebsiteSyncSite>& getSites() const {
    ensureLoaded();
    return sites;
  }
  const WebsiteSyncSite* getSite(size_t index) const;
  size_t getCount() const {
    ensureLoaded();
    return sites.size();
  }
  bool hasEnabledSites() const;
};

#define WEBSITE_SYNC_STORE WebsiteSyncStore::getInstance()
