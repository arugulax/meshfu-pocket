#if CROSSPOINT_MESH
// MeshFu Pocket Read menu: built only for boards that set CROSSPOINT_MESH (x4pro).

#include "ReadMenuActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "MappedInputManager.h"
#include "OpdsServerStore.h"
#include "RecentBooksStore.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"

namespace fui = freeink::ui;

ReadMenuActivity::ReadMenuActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("ReadMenu", renderer, mappedInput) {}

void ReadMenuActivity::onEnter() {
  UiListActivity::onEnter();
  const auto& books = RECENT_BOOKS.getBooks();
  continuePath.clear();
  continueTitle.clear();
  if (!books.empty()) {
    continuePath = books.front().path;
    continueTitle = books.front().title.empty() ? books.front().path : books.front().title;
  }

  rowCount = 0;
  auto add = [this](Entry entry, const char* label, const char* subtitle, UIIcon icon) {
    fui::ListItem item;
    item.label = label;
    item.subtitle = subtitle;
    item.icon = listIconFor(icon, 32);
    item.actionValue = static_cast<int16_t>(rowCount);
    entries[rowCount] = entry;
    rows[rowCount++] = item;
  };
  if (!continuePath.empty()) add(Entry::Continue, tr(STR_CONTINUE_READING), continueTitle.c_str(), UIIcon::Book);
  add(Entry::Library, tr(STR_LIBRARY), nullptr, UIIcon::Library);
  add(Entry::Files, tr(STR_BROWSE_FILES), nullptr, UIIcon::Folder);
  if (OPDS_STORE.hasServers()) add(Entry::Opds, tr(STR_OPDS_BROWSER), nullptr, UIIcon::Wifi);
  nav.selected = 0;
}

void ReadMenuActivity::activateIndex(const int index) {
  if (index < 0 || index >= rowCount) return;
  app.clearTapFlash();
  switch (entries[index]) {
    case Entry::Continue:
      activityManager.goToReader(continuePath);
      break;
    case Entry::Library:
      activityManager.goToLibrary();
      break;
    case Entry::Files:
      activityManager.goToFileBrowser();
      break;
    case Entry::Opds:
      activityManager.goToBrowser();
      break;
  }
}

void ReadMenuActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  screen.setContentMarginFromScreen(fui::Insets{
      static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
      static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
      static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), static_cast<int16_t>(safe.x)});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  fui::ListProps props;
  props.items = rows;
  props.count = static_cast<uint16_t>(rowCount);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  syncListViewport(screen, props);
  screen.list(props);
}

#endif  // CROSSPOINT_MESH
