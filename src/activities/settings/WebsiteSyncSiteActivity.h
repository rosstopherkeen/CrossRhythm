#pragma once

#include <FreeInkApp.h>
#include <FreeInkUIGfxRenderer.h>
#include <I18n.h>

#include <atomic>

#include "WebsiteSyncStore.h"
#include "activities/Activity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "util/ButtonNavigator.h"

/**
 * Edit screen for one Website Sync site: Name, URL, Token, On/Off and what
 * each book entry includes. Existing sites also show Delete. Each change is
 * saved immediately, as on the OPDS server screen.
 */
class WebsiteSyncSiteActivity final : public Activity {
 public:
  /**
   * @param siteIndex Index into WebsiteSyncStore, or -1 for a new site
   */
  explicit WebsiteSyncSiteActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, int siteIndex = -1);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  using UiApp = freeink::ui::FreeInkApp<16, 4>;

  ButtonNavigator buttonNavigator;

  int selectedIndex = 0;
  int siteIndex;
  WebsiteSyncSite editSite;
  bool isNewSite = false;
  bool showSaveError = false;

  freeink::ui::GfxRendererTarget uiTarget;  // must precede `app`: the app holds a reference to it
  UiApp app;
  std::atomic<bool> uiReady{false};
  int visibleRows = 1;
  int topIndex = 0;

  static void listScreen(UiApp::ScreenType& screen, void* user);
  static void onRowEvent(const freeink::ui::ActionEvent& event, void* user);
  void buildListScreen(UiApp::ScreenType& screen);

  int getMenuItemCount() const;
  void handleSelection();
  void editText(StrId title, std::string& field, const std::string& prefill, InputType type);
  bool saveSite();
};
