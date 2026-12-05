#include "WebsiteSyncListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include "MappedInputManager.h"
#include "WebsiteSyncSiteActivity.h"
#include "WebsiteSyncStore.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_ROW = 1;
}  // namespace

int WebsiteSyncListActivity::getItemCount() const {
  return static_cast<int>(WEBSITE_SYNC_STORE.getCount()) + 1;  // + "Add Site"
}

WebsiteSyncListActivity::WebsiteSyncListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("WebsiteSyncList", renderer, mappedInput),
      uiTarget(makeUiTarget(renderer)),
      app(uiTarget, uiTarget.deviceContext()) {}

void WebsiteSyncListActivity::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<WebsiteSyncListActivity*>(user);
  if (event.value < 0 || event.value >= static_cast<int16_t>(self->getItemCount())) return;
  self->selectedIndex = event.value;
  // Activation opens the editor; a lingering flash would gray an unrelated row.
  self->app.clearTapFlash();
  self->handleSelection();
  self->requestUpdate();
}

void WebsiteSyncListActivity::onEnter() {
  Activity::onEnter();

  // Reload from disk in case sites were changed by the editor or the web portal.
  WEBSITE_SYNC_STORE.loadFromFile();
  selectedIndex = 0;
  uiReady = false;
  visibleRows = 1;
  topIndex = 0;
  applySharedUiTheme(app, uiTarget);
  app.on(ACTION_ROW, &WebsiteSyncListActivity::onRowEvent, this);
  app.setScreen(&WebsiteSyncListActivity::listScreen, this);
  requestUpdate();
}

void WebsiteSyncListActivity::onExit() {
  WEBSITE_SYNC_STORE.release();
  Activity::onExit();
}

void WebsiteSyncListActivity::loop() {
  if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
      mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    finish();
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    handleSelection();
    return;
  }

  // Touch goes through the FreeInkApp: render() registered the row hit rects;
  // route the snapshot and let onRowEvent dispatch.
  if (uiReady) {
    const fui::InputSnapshot snap = touchSnapshotFrom(mappedInput);
    if (snap.touchPressed || snap.touchReleased) {
      const auto event = app.route(snap);
      if (app.invalidated()) requestUpdate();
      if (event) return;  // dispatched to onRowEvent
    }
  }

  const int itemCount = getItemCount();
  // Swipes scroll the viewport; the selection stays put and button
  // navigation pulls the view back to it.
  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
    const int delta = swipe == MappedInputManager::SwipeDir::Up ? visibleRows : -visibleRows;
    const int next = scrollListBy(topIndex, delta, visibleRows, itemCount);
    if (next != topIndex) {
      topIndex = next;
      requestUpdate();
    }
    return;
  }
  const auto moveSelection = [this, itemCount](const int index) {
    selectedIndex = index;
    topIndex = followListSelection(selectedIndex, topIndex, visibleRows, itemCount);
    requestUpdate();
  };
  buttonNavigator.onNext(
      [this, itemCount, &moveSelection] { moveSelection(ButtonNavigator::nextIndex(selectedIndex, itemCount)); });
  buttonNavigator.onPrevious(
      [this, itemCount, &moveSelection] { moveSelection(ButtonNavigator::previousIndex(selectedIndex, itemCount)); });
}

void WebsiteSyncListActivity::handleSelection() {
  const int siteCount = static_cast<int>(WEBSITE_SYNC_STORE.getCount());
  // Item layout: configured sites, then Add Site (index == siteCount).
  const int siteIndex = selectedIndex < siteCount ? selectedIndex : -1;
  auto editor = makeUniqueNoThrow<WebsiteSyncSiteActivity>(renderer, mappedInput, siteIndex);
  if (!editor) {
    LOG_ERR("WSYNC", "OOM: website sync site editor");
    return;
  }
  startActivityForResult(std::move(editor), [this](const ActivityResult&) {
    WEBSITE_SYNC_STORE.loadFromFile();
    selectedIndex = 0;
    topIndex = 0;
    requestUpdate();
  });
}

void WebsiteSyncListActivity::listScreen(UiApp::ScreenType& screen, void* user) {
  static_cast<WebsiteSyncListActivity*>(user)->buildListScreen(screen);
}

void WebsiteSyncListActivity::buildListScreen(UiApp::ScreenType& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  // Content below the GUI.drawHeader band, above the button hints.
  screen.setContentMargin(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + TouchHeaderBackButton::height(metrics, mappedInput)), 0,
                  static_cast<int16_t>(metrics.buttonHintsHeight), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  const auto& sites = WEBSITE_SYNC_STORE.getSites();
  const int siteCount = static_cast<int>(sites.size());
  const int itemCount = siteCount + 1;

  // Primary label: site name (falling back to the URL); subtitle is the URL,
  // or "Off" for a disabled site.
  std::vector<fui::ListItem> items;
  items.reserve(itemCount);
  for (int i = 0; i < siteCount; i++) {
    fui::ListItem item;
    item.label = sites[i].name.empty() ? sites[i].url.c_str() : sites[i].name.c_str();
    if (!sites[i].enabled) {
      item.subtitle = tr(STR_OFF);
    } else if (!sites[i].name.empty()) {
      item.subtitle = sites[i].url.c_str();
    }
    item.actionValue = static_cast<int16_t>(i);
    items.push_back(item);
  }
  fui::ListItem addSite;
  addSite.label = tr(STR_ADD_SITE);
  addSite.actionValue = static_cast<int16_t>(siteCount);
  items.push_back(addSite);

  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.selectedIndex = static_cast<int16_t>(selectedIndex);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  const auto rows = configureUiList(props, screen.theme(), screen.body(), UiListRowType::WithSubtitle);
  visibleRows = rows > 0 ? rows : 1;
  topIndex = scrollListBy(topIndex, 0, visibleRows, itemCount);  // clamp to range
  props.topIndex = static_cast<uint16_t>(topIndex);
  screen.list(props);
}

void WebsiteSyncListActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, uiTarget, header, tr(STR_WEBSITE_SYNC), false);
  } else {
    GUI.drawHeader(renderer, header, tr(STR_WEBSITE_SYNC));
  }

  uiReady = false;
  app.render();
  uiReady = true;

  const auto labels =
      mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  renderer.displayBuffer();
}
