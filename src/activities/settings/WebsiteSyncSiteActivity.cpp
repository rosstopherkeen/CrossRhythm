#include "WebsiteSyncSiteActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include "MappedInputManager.h"
#include "WebsiteSyncStore.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"
#include "network/WebsiteSyncUrl.h"

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_ROW = 1;

// Row order on the edit screen. Existing sites add Delete after the last field.
enum Field : int {
  FIELD_NAME = 0,
  FIELD_URL,
  FIELD_TOKEN,
  FIELD_ENABLED,
  FIELD_SEND_AUTHOR,
  FIELD_SEND_START_DATE,
  FIELD_SEND_READING_TIME,
  FIELD_SEND_COVERS,
  FIELD_COUNT,
};
constexpr int FIELD_DELETE = FIELD_COUNT;
}  // namespace

WebsiteSyncSiteActivity::WebsiteSyncSiteActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                 const int siteIndex)
    : Activity("WebsiteSyncSite", renderer, mappedInput),
      siteIndex(siteIndex),
      uiTarget(makeUiTarget(renderer)),
      app(uiTarget, uiTarget.deviceContext()) {}

void WebsiteSyncSiteActivity::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<WebsiteSyncSiteActivity*>(user);
  if (event.value < 0 || event.value >= static_cast<int16_t>(self->getMenuItemCount())) return;
  self->selectedIndex = event.value;
  // Activation opens a keyboard, toggles a value or leaves the screen; a
  // lingering flash would gray an unrelated row.
  self->app.clearTapFlash();
  self->handleSelection();
}

int WebsiteSyncSiteActivity::getMenuItemCount() const { return isNewSite ? FIELD_COUNT : FIELD_COUNT + 1; }

void WebsiteSyncSiteActivity::onEnter() {
  Activity::onEnter();

  selectedIndex = 0;
  isNewSite = siteIndex < 0;
  showSaveError = false;

  if (!isNewSite) {
    const auto* site = WEBSITE_SYNC_STORE.getSite(static_cast<size_t>(siteIndex));
    if (site) {
      editSite = *site;
    } else {
      // Removed (e.g. from the web portal) between the list and this screen.
      isNewSite = true;
      siteIndex = -1;
    }
  }

  uiReady = false;
  visibleRows = 1;
  topIndex = 0;
  applySharedUiTheme(app, uiTarget);
  app.on(ACTION_ROW, &WebsiteSyncSiteActivity::onRowEvent, this);
  app.setScreen(&WebsiteSyncSiteActivity::listScreen, this);
  requestUpdate();
}

void WebsiteSyncSiteActivity::onExit() { Activity::onExit(); }

void WebsiteSyncSiteActivity::loop() {
  if (TouchHeaderBackButton::wasTapped(mappedInput, renderer)) {
    finish();
    return;
  }
  if (uiReady) {
    const fui::InputSnapshot snap = touchSnapshotFrom(mappedInput);
    if (snap.touchPressed || snap.touchReleased) {
      const auto event = app.route(snap);
      if (app.invalidated()) requestUpdate();
      if (event) return;  // dispatched to onRowEvent
    }
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    finish();
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    handleSelection();
    return;
  }

  const int menuItems = getMenuItemCount();
  const auto moveSelection = [this, menuItems](const int index) {
    selectedIndex = index;
    topIndex = followListSelection(selectedIndex, topIndex, visibleRows, menuItems);
    requestUpdate();
  };
  buttonNavigator.onNext(
      [this, menuItems, &moveSelection] { moveSelection(ButtonNavigator::nextIndex(selectedIndex, menuItems)); });
  buttonNavigator.onPrevious(
      [this, menuItems, &moveSelection] { moveSelection(ButtonNavigator::previousIndex(selectedIndex, menuItems)); });
}

bool WebsiteSyncSiteActivity::saveSite() {
  bool success = false;
  if (isNewSite) {
    success = WEBSITE_SYNC_STORE.addSite(editSite);
    if (success) {
      // Later edits update this entry instead of adding duplicates.
      isNewSite = false;
      siteIndex = static_cast<int>(WEBSITE_SYNC_STORE.getCount()) - 1;
    } else {
      LOG_ERR("WSYNC", "Failed to add site");
    }
  } else {
    success = WEBSITE_SYNC_STORE.updateSite(static_cast<size_t>(siteIndex), editSite);
    if (!success) LOG_ERR("WSYNC", "Failed to update site at index %d", siteIndex);
  }
  showSaveError = !success;
  requestUpdate();
  return success;
}

void WebsiteSyncSiteActivity::editText(const StrId title, std::string& field, const std::string& prefill,
                                       const InputType type) {
  auto handler = [this, &field, type](const ActivityResult& result) {
    if (result.isCancelled) return;
    const auto& kb = std::get<KeyboardResult>(result.data);
    // A URL left at the bare prefill means "not set".
    field = (type == InputType::Url && (kb.text == "https://" || kb.text == "http://")) ? "" : kb.text;
    saveSite();
  };
  // No length limit: URLs and tokens are whatever the site needs.
  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, I18N.get(title), prefill, 0,
                                                                 type),
                         handler);
}

void WebsiteSyncSiteActivity::handleSelection() {
  switch (selectedIndex) {
    case FIELD_NAME:
      editText(StrId::STR_SITE_NAME, editSite.name, editSite.name, InputType::Text);
      return;
    case FIELD_URL:
      editText(StrId::STR_SITE_URL, editSite.url, editSite.url.empty() ? "https://" : editSite.url, InputType::Url);
      return;
    case FIELD_TOKEN:
      editText(StrId::STR_SITE_TOKEN, editSite.token, editSite.token, InputType::Text);
      return;
    case FIELD_ENABLED:
      editSite.enabled = !editSite.enabled;
      saveSite();
      return;
    case FIELD_SEND_AUTHOR:
      editSite.sendAuthor = !editSite.sendAuthor;
      saveSite();
      return;
    case FIELD_SEND_START_DATE:
      editSite.sendStartDate = !editSite.sendStartDate;
      saveSite();
      return;
    case FIELD_SEND_READING_TIME:
      editSite.sendReadingTime = !editSite.sendReadingTime;
      saveSite();
      return;
    case FIELD_SEND_COVERS:
      editSite.sendCovers = !editSite.sendCovers;
      saveSite();
      return;
    default:
      break;
  }
  if (selectedIndex == FIELD_DELETE && !isNewSite) {
    if (!WEBSITE_SYNC_STORE.removeSite(static_cast<size_t>(siteIndex))) {
      LOG_ERR("WSYNC", "Failed to remove site at index %d", siteIndex);
      showSaveError = true;
      requestUpdate();
      return;
    }
    finish();
  }
}

void WebsiteSyncSiteActivity::listScreen(UiApp::ScreenType& screen, void* user) {
  static_cast<WebsiteSyncSiteActivity*>(user)->buildListScreen(screen);
}

void WebsiteSyncSiteActivity::buildListScreen(UiApp::ScreenType& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  screen.setContentMargin(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + TouchHeaderBackButton::height(metrics, mappedInput)), 0,
                  static_cast<int16_t>(metrics.buttonHintsHeight), 0});

  // Hint band: warns when the URL will not be sent as it stands.
  const WebsiteSyncUrl::Kind kind = WebsiteSyncUrl::classify(editSite.url);
  const char* hint = tr(STR_SITE_URL_HINT);
  if (!editSite.url.empty()) {
    if (kind == WebsiteSyncUrl::Kind::HttpLocal) {
      hint = tr(STR_SITE_HTTP_LOCAL_WARNING);
    } else if (kind == WebsiteSyncUrl::Kind::HttpPublic) {
      hint = tr(STR_SITE_HTTP_PUBLIC_ERROR);
    } else if (kind == WebsiteSyncUrl::Kind::Invalid) {
      hint = tr(STR_SITE_URL_INVALID);
    }
  }
  const fui::Rect band = screen.takeTop(static_cast<int16_t>(metrics.tabBarHeight));
  const int16_t pad = screen.theme().headerSidePadding;
  screen.target().text(band.inset(fui::Insets{0, pad, 0, pad}), hint, screen.theme().smallText);
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  const auto onOff = [](const bool value) { return value ? tr(STR_ON) : tr(STR_OFF); };
  const StrId labels[FIELD_COUNT] = {StrId::STR_SITE_NAME,         StrId::STR_SITE_URL,
                                     StrId::STR_SITE_TOKEN,        StrId::STR_ENABLED,
                                     StrId::STR_SEND_AUTHOR,       StrId::STR_SEND_START_DATE,
                                     StrId::STR_SEND_READING_TIME, StrId::STR_SEND_COVERS};
  const char* values[FIELD_COUNT] = {
      editSite.name.empty() ? tr(STR_NOT_SET) : editSite.name.c_str(),
      editSite.url.empty() ? tr(STR_NOT_SET) : editSite.url.c_str(),
      editSite.token.empty() ? tr(STR_NOT_SET) : "******",
      onOff(editSite.enabled),
      onOff(editSite.sendAuthor),
      onOff(editSite.sendStartDate),
      onOff(editSite.sendReadingTime),
      onOff(editSite.sendCovers),
  };

  const int menuItems = getMenuItemCount();
  std::vector<fui::ListItem> items;
  items.reserve(menuItems);
  for (int i = 0; i < menuItems; i++) {
    fui::ListItem item;
    item.label = i < FIELD_COUNT ? I18N.get(labels[i]) : tr(STR_DELETE_SITE);
    if (i < FIELD_COUNT) item.value = values[i];
    item.actionValue = static_cast<int16_t>(i);
    items.push_back(item);
  }

  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.selectedIndex = static_cast<int16_t>(selectedIndex);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.valueInset = 8;
  const auto rows = configureUiList(props, screen.theme(), screen.body());
  visibleRows = rows > 0 ? rows : 1;
  topIndex = scrollListBy(topIndex, 0, visibleRows, menuItems);  // clamp to range
  props.topIndex = static_cast<uint16_t>(topIndex);
  screen.list(props);
}

void WebsiteSyncSiteActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const char* header = isNewSite ? tr(STR_ADD_SITE) : tr(STR_WEBSITE_SYNC);
  const Rect headerRect = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, uiTarget, headerRect, header, false);
  } else {
    GUI.drawHeader(renderer, headerRect, header);
  }
  uiReady = false;
  app.render();
  uiReady = true;

  const auto labels =
      mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  if (showSaveError) GUI.drawPopup(renderer, tr(STR_ERROR_GENERAL_FAILURE));

  renderer.displayBuffer();
}
