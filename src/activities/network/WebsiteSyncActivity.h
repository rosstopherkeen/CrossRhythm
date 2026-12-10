#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "activities/Activity.h"
#include "activities/ScreenTransitionRefresh.h"

/**
 * File Transfer > Sync to Website.
 *
 * Runs after Wi-Fi is connected (CrossPointWebServerActivity joins it, the
 * same way File Transfer does). For every enabled site it sends the
 * "crossrhythm.books/1" message (all finished EPUB/XTC books plus the book
 * being read), then uploads the covers the site's reply asks for, and shows
 * one result per site. Leaving returns to CrossPointWebServerActivity, whose
 * exit reboots the device and so turns Wi-Fi off.
 *
 * With no enabled site it only says where to set one up (no Wi-Fi needed).
 */
class WebsiteSyncActivity final : public Activity {
 public:
  enum class Mode : uint8_t { Sync, NotSetUp };

  WebsiteSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Mode mode);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state == State::Pending || state == State::Running; }
  bool skipLoopDelay() override { return state == State::Pending || state == State::Running; }

 private:
  enum class State : uint8_t { NotSetUp, Pending, Running, Done };

  struct SiteResult {
    std::string name;
    std::string books;   // e.g. "Synced 120 books" or the error
    std::string covers;  // e.g. "3 covers uploaded"; empty when none were asked for
  };

  Mode mode;
  State state = State::Pending;
  ScreenTransitionRefresh screenTransitionRefresh;

  // Progress, written by loop() under RenderLock and drawn by render().
  std::string progressSite;
  std::string progressDetail;
  std::vector<SiteResult> results;
  unsigned long lastProgressRender = 0;

  void runSync();
  void setProgress(const std::string& site, const std::string& detail, bool force);
};
