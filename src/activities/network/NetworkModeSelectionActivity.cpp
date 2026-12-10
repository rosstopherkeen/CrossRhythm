#include "NetworkModeSelectionActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "CrossPointSettings.h"
#include "WebsiteSyncStore.h"
#include "MappedInputManager.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/icons/libraryIcons.h"
#include "components/icons/listIcons.h"
#include "components/icons/readingStatsIcons.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_ROW = 1;

struct MenuEntry {
  NetworkMode mode;
  StrId label;
  StrId desc;
  UIIcon icon;
};

// Wi-Fi modes first, then the Nearby Device section (always last).
constexpr MenuEntry ALL_ENTRIES[] = {
    {NetworkMode::JOIN_NETWORK, StrId::STR_JOIN_NETWORK, StrId::STR_JOIN_DESC, UIIcon::Wifi},
    {NetworkMode::CONNECT_CALIBRE, StrId::STR_CALIBRE_WIRELESS, StrId::STR_CALIBRE_DESC, UIIcon::Library},
    {NetworkMode::CREATE_HOTSPOT, StrId::STR_CREATE_HOTSPOT, StrId::STR_HOTSPOT_DESC, UIIcon::Hotspot},
#if CROSSINK_APP_CAP_USB_DRIVE
    {NetworkMode::USB_DRIVE, StrId::STR_USB_DRIVE, StrId::STR_USB_DRIVE_DESC, UIIcon::Transfer},
#endif
    {NetworkMode::WEBSITE_SYNC, StrId::STR_SYNC_TO_WEBSITE, StrId::STR_SYNC_TO_WEBSITE_DESC, UIIcon::Transfer},
    {NetworkMode::NEARBY_BOOK_RECEIVE, StrId::STR_RECEIVE_NEARBY_BOOK, StrId::STR_RECEIVE_NEARBY_BOOK_DESC,
     UIIcon::Transfer},
    {NetworkMode::NEARBY_STATS_SYNC, StrId::STR_NEARBY_STATS_SYNC, StrId::STR_NEARBY_STATS_SYNC_DESC,
     UIIcon::Transfer},
};
constexpr int ALL_ENTRY_COUNT = sizeof(ALL_ENTRIES) / sizeof(ALL_ENTRIES[0]);

bool isNearby(const NetworkMode mode) {
  return mode == NetworkMode::NEARBY_BOOK_RECEIVE || mode == NetworkMode::NEARBY_STATS_SYNC;
}

// Both sync entries work from reading stats, so they are hidden when stats
// tracking is off. Rows are looked up by mode, never by position.
bool isVisible(const NetworkMode mode) {
  if (mode == NetworkMode::NEARBY_STATS_SYNC || mode == NetworkMode::WEBSITE_SYNC) {
    return SETTINGS.shouldTrackReadingStats();
  }
  return true;
}

// The entry shown at menu position `menuIndex`, or nullptr past the end.
const MenuEntry* entryAt(const int menuIndex) {
  int visible = 0;
  for (const auto& entry : ALL_ENTRIES) {
    if (!isVisible(entry.mode)) continue;
    if (visible == menuIndex) return &entry;
    ++visible;
  }
  return nullptr;
}

int menuItemCount() {
  int count = 0;
  for (const auto& entry : ALL_ENTRIES) count += isVisible(entry.mode) ? 1 : 0;
  return count;
}

// Menu position of the first Nearby Device entry; the section header row sits before it.
int nearbySectionIndex() {
  int index = 0;
  for (const auto& entry : ALL_ENTRIES) {
    if (!isVisible(entry.mode)) continue;
    if (isNearby(entry.mode)) return index;
    ++index;
  }
  return index;
}

int listItemCount() { return menuItemCount() + 1; }

int listIndexForMenuIndex(const int menuIndex) {
  return menuIndex < nearbySectionIndex() ? menuIndex : menuIndex + 1;
}
}  // namespace

NetworkModeSelectionActivity::NetworkModeSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("NetworkModeSelection", renderer, mappedInput), ui(renderer) {}

void NetworkModeSelectionActivity::selectCurrent() {
  const MenuEntry* entry = entryAt(selectedIndex);
  if (entry) onModeSelected(entry->mode);
}

void NetworkModeSelectionActivity::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<NetworkModeSelectionActivity*>(user);
  if (event.value < 0 || event.value >= menuItemCount()) return;
  self->selectedIndex = event.value;
  // Selection leaves this screen; a lingering flash would gray an unrelated
  // element on the next render.
  self->ui.app.clearTapFlash();
  self->selectCurrent();
}

void NetworkModeSelectionActivity::onEnter() {
  Activity::onEnter();
  // Sites may have changed in Settings or the web portal since the last visit.
  WEBSITE_SYNC_STORE.loadFromFile();

  selectedIndex = 0;
  buttonSelectionActive = !mappedInput.hasTouchHardware();
  ui.closeRouting();
  visibleRows = 1;
  topIndex = 0;
  listNav.reset(buttonSelectionActive ? listIndexForMenuIndex(selectedIndex) : -1);
  ui.reset();
  ui.app.on(ACTION_ROW, &NetworkModeSelectionActivity::onRowEvent, this);
  ui.app.setScreen(&NetworkModeSelectionActivity::listScreen, this);
  requestUpdate();
}

void NetworkModeSelectionActivity::onExit() { Activity::onExit(); }

void NetworkModeSelectionActivity::loop() {
  if (TouchHeaderBackButton::wasTapped(mappedInput, renderer)) {
    onCancel();
    return;
  }
  // Handle back button - cancel
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    onCancel();
    return;
  }

  // Handle confirm button - select current option
  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    mappedInput.suppressNextConfirmRelease();
    selectCurrent();
    return;
  }

  // Touch goes through the FreeInkApp: render() registered the row hit rects;
  // route the snapshot and let onRowEvent dispatch.
  if (ui.routingReady()) {
    fui::ActionEvent event{};
    if (ui.routeTouch(mappedInput, event)) {
      if (ui.app.invalidated()) requestUpdate();
      if (event) return;  // dispatched to onRowEvent
    }
  }

  // Swipes scroll the viewport; the selection stays put and button
  // navigation pulls the view back to it.
  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
    bool moved = false;
    {
      RenderLock lock(*this);
      listNav.selected = buttonSelectionActive ? listIndexForMenuIndex(selectedIndex) : -1;
      listNav.top = topIndex;
      listNav.visibleRows = visibleRows;
      // Page by the rows the last layout measured, not the fixed-height
      // estimate: wrapped subtitles fit fewer rows, and paging by the larger
      // estimate would skip the ones in between.
      const int page = listNav.pageRowsFor(listItemCount());
      moved = listNav.scrollBy(swipe == MappedInputManager::SwipeDir::Up ? page : -page, listItemCount());
      topIndex = listNav.top;
    }
    if (moved) {
      requestUpdate();
    }
    return;
  }

  // Handle navigation
  buttonNavigator.onNext([this] {
    {
      RenderLock lock(*this);
      selectedIndex = ButtonNavigator::nextIndex(selectedIndex, menuItemCount());
      buttonSelectionActive = true;
      listNav.selected = listIndexForMenuIndex(selectedIndex);
      listNav.top = topIndex;
      listNav.visibleRows = visibleRows;
      listNav.follow(listItemCount());
      topIndex = listNav.top;
    }
    requestUpdate();
  });

  buttonNavigator.onPrevious([this] {
    {
      RenderLock lock(*this);
      selectedIndex = ButtonNavigator::previousIndex(selectedIndex, menuItemCount());
      buttonSelectionActive = true;
      listNav.selected = listIndexForMenuIndex(selectedIndex);
      listNav.top = topIndex;
      listNav.visibleRows = visibleRows;
      listNav.follow(listItemCount());
      topIndex = listNav.top;
    }
    requestUpdate();
  });
}

void NetworkModeSelectionActivity::listScreen(UiApp::ScreenType& screen, void* user) {
  static_cast<NetworkModeSelectionActivity*>(user)->buildListScreen(screen);
}

void NetworkModeSelectionActivity::buildListScreen(UiApp::ScreenType& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  // Content below the GUI.drawHeader band, above the button hints.
  screen.setContentMargin(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + TouchHeaderBackButton::height(metrics, mappedInput)), 0,
                  static_cast<int16_t>(metrics.buttonHintsHeight), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  std::vector<fui::ListItem> items;
  items.reserve(listItemCount());
  const int nearbyIndex = nearbySectionIndex();
  const bool hasWebsiteSites = WEBSITE_SYNC_STORE.hasEnabledSites();
  for (int i = 0; i < menuItemCount(); i++) {
    const MenuEntry& entry = *entryAt(i);
    if (i == nearbyIndex) {
      fui::ListItem header;
      header.label = I18N.get(StrId::STR_NEARBY_DEVICE);
      header.isHeader = true;
      items.push_back(header);
    }

    fui::ListItem item;
    item.label = I18N.get(entry.label);
    // Without a site set up, the row says where to set one up.
    item.subtitle = entry.mode == NetworkMode::WEBSITE_SYNC && !hasWebsiteSites ? tr(STR_WEBSITE_SYNC_NOT_SET_UP)
                                                                                 : I18N.get(entry.desc);
    if (entry.mode == NetworkMode::USB_DRIVE) {
      item.icon = fui::bitmapFromIcon(icon_usb_32);
    } else if (entry.mode == NetworkMode::NEARBY_BOOK_RECEIVE) {
      item.icon = fui::bitmapFromIcon(icon_chevrons_left_right_ellipsis_32);
    } else if (entry.mode == NetworkMode::NEARBY_STATS_SYNC) {
      item.icon = fui::bitmapFromIcon(icon_reading_stats_32);
    } else if (entry.mode == NetworkMode::WEBSITE_SYNC) {
      item.icon = fui::bitmapFromIcon(icon_refresh_cw_32);
    } else {
      item.icon = listIconFor(entry.icon, 32);  // subtitle rows carry the larger icon
    }
    item.actionValue = static_cast<int16_t>(i);
    items.push_back(item);
  }

  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.labelText = screen.theme().bodyText;
  props.labelText.bold = true;
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.bold = false;
  props.subtitleText.maxLines = 2;
  props.headerText = screen.theme().bodyText;
  props.headerText.bold = true;
  props.rowGap = 10;
  // The normal 10px row gap plus this extra 10px separates Nearby Device
  // from the hotspot group by about 20px.
  props.sectionGap = 10;
  const auto rows = configureUiList(props, screen.theme(), screen.body(), UiListRowType::WithSubtitle);
  visibleRows = rows > 0 ? rows : 1;
  listNav.selected = buttonSelectionActive ? listIndexForMenuIndex(selectedIndex) : -1;
  listNav.top = topIndex;
  listNav.visibleRows = visibleRows;
  listNav.syncToProps(screen.body(), props.rowHeight, props.rowGap, listItemCount(), props);
  topIndex = listNav.top;
  screen.list(props);
  topIndex = listNav.top;
}

void NetworkModeSelectionActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto pageWidth = renderer.getScreenWidth();

  // Header via GUI.drawHeader (already FreeInkUI-themed) for the battery
  // indicator; the rest of the screen renders through the app.
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, ui.target, header, tr(STR_FILE_TRANSFER), false);
  } else {
    GUI.drawHeader(renderer, header, tr(STR_FILE_TRANSFER));
  }

  ui.closeRouting();
  for (int pass = 0; pass < 8; ++pass) {
    ui.render();
    if (!listNav.consumeRebuildNeeded()) break;
  }

  const auto labels =
      mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  renderer.displayBuffer(screenTransitionRefresh.modeFor(0));
}

void NetworkModeSelectionActivity::onModeSelected(NetworkMode mode) {
  setResult(NetworkModeResult{mode});
  finish();
}

void NetworkModeSelectionActivity::onCancel() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}
