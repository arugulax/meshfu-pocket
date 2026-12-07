#if CROSSPOINT_MESH
// MeshFu Pocket home screen: built only for boards that set CROSSPOINT_MESH (x4pro).

#include "PocketHomeActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "ReadMenuActivity.h"
#include "activities/mesh/MeshActivity.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {
constexpr const char* kTitle = "MeshFu Pocket";
constexpr int kLogoHeight = 40;
constexpr int kTileHeight = 150;
constexpr int kTileGap = 16;
}  // namespace

PocketHomeActivity::PocketHomeActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                         HomeMenuItem initialItem)
    : UiListActivity("Home", renderer, mappedInput), initialItem(initialItem) {}

void PocketHomeActivity::onEnter() {
  UiListActivity::onEnter();
  tileCount = 0;
  tiles[tileCount++] = Tile::Read;
  tiles[tileCount++] = Tile::Mesh;
  tiles[tileCount++] = Tile::Settings;
  if (SETTINGS.pluginsEnabled) tiles[tileCount++] = Tile::Plugins;

  for (int i = 0; i < tileCount; ++i) {
    fui::TileGridItem& item = items[i];
    item = fui::TileGridItem{};
    item.value = static_cast<int16_t>(i);
    switch (tiles[i]) {
      case Tile::Read:
        item.label = "Read";
        item.icon = fui::bitmapFromIcon(icon_book_open_32);
        break;
      case Tile::Mesh:
        item.label = "Mesh";
        item.icon = fui::bitmapFromIcon(icon_radio_tower_32);
        break;
      case Tile::Settings:
        item.label = tr(STR_SETTINGS_TITLE);
        item.icon = fui::bitmapFromIcon(icon_settings_32);
        break;
      case Tile::Plugins:
        item.label = tr(STR_PLUGINS);
        item.icon = fui::bitmapFromIcon(icon_blocks_32);
        break;
    }
  }

  // Return to the tile the user came from.
  Tile start = Tile::Read;
  if (initialItem == HomeMenuItem::SETTINGS_MENU || initialItem == HomeMenuItem::FILE_TRANSFER) start = Tile::Settings;
  if (initialItem == HomeMenuItem::OPDS_BROWSER && SETTINGS.pluginsEnabled) start = Tile::Plugins;
  for (int i = 0; i < tileCount; ++i) {
    if (tiles[i] == start) nav.selected = i;
  }
}

void PocketHomeActivity::activateIndex(const int index) {
  if (index < 0 || index >= tileCount) return;
  app.clearTapFlash();
  nav.selected = index;
  switch (tiles[index]) {
    case Tile::Read: {
      auto activity = makeUniqueNoThrow<ReadMenuActivity>(renderer, mappedInput);
      if (activity) startActivityForResult(std::move(activity), [](const ActivityResult&) {});
      break;
    }
    case Tile::Mesh: {
      auto activity = makeUniqueNoThrow<MeshActivity>(renderer, mappedInput);
      if (activity) startActivityForResult(std::move(activity), [](const ActivityResult&) {});
      break;
    }
    case Tile::Settings:
      activityManager.goToSettings();
      break;
    case Tile::Plugins:
      activityManager.goToPlugins(false);
      break;
  }
}

// Logo: outline of an e-reader with a lambda set slightly off-centre, breaking
// out of the right edge of the frame. Drawn from primitives at any height.
void PocketHomeActivity::drawLogo(const int x, const int y, const int h) const {
  const int w = h * 7 / 10;
  const int stroke = h >= 36 ? 3 : 2;
  renderer.drawRoundedRect(x, y, w, h, stroke, h / 8, true);
  // Screen area and home button.
  const int inset = stroke + h / 12;
  renderer.drawRect(x + inset, y + inset, w - 2 * inset, h - 2 * inset - h / 7, 1, true);
  renderer.fillRect(x + w / 2 - h / 14, y + h - inset - h / 14, h / 7, std::max(2, h / 20), true);

  // Lambda box, offset right of the screen centre.
  const int lw = h * 45 / 100;
  const int lh = h * 55 / 100;
  const int lx = x + w / 2 - lw / 2 + h / 8;
  const int ly = y + h * 16 / 100;
  const int ax = lx + lw * 10 / 100, ay = ly;                  // long stroke start
  const int bx = lx + lw, by = ly + lh;                         // long stroke end
  const int cx = lx + lw * 52 / 100, cy = ly + lh * 48 / 100;  // short stroke start (on long stroke)
  const int dx = lx, dy = ly + lh;                              // short stroke end
  // White halo so the lambda reads where it crosses the frame.
  renderer.drawLine(ax, ay, bx, by, stroke + 4, false);
  renderer.drawLine(cx, cy, dx, dy, stroke + 4, false);
  renderer.drawLine(ax, ay, bx, by, stroke + 1, true);
  renderer.drawLine(cx, cy, dx, dy, stroke + 1, true);
}

void PocketHomeActivity::drawChrome() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  // The theme header with no title keeps battery and clock in their usual place.
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight}, "");

  const int logoX = safe.x + metrics.contentSidePadding;
  const int logoY = metrics.topPadding + (metrics.headerHeight - kLogoHeight) / 2;
  drawLogo(logoX, logoY, kLogoHeight);
  const int textX = logoX + kLogoHeight * 7 / 10 + kLogoHeight / 3 + 12;
  const int textY = logoY + (kLogoHeight - renderer.getLineHeight(UI_12_FONT_ID)) / 2;
  renderer.drawText(UI_12_FONT_ID, textX, textY, kTitle, true, EpdFontFamily::BOLD);
  headerBottom = metrics.topPadding + metrics.headerHeight;
}

void PocketHomeActivity::drawFooter() {
  const auto labels = mappedInput.mapLabels("", tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void PocketHomeActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  screen.setContentMarginFromScreen(fui::Insets{
      static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
      static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width) + metrics.contentSidePadding),
      static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + metrics.buttonHintsHeight),
      static_cast<int16_t>(safe.x + metrics.contentSidePadding)});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing * 2));

  for (int i = 0; i < tileCount; ++i) {
    items[i].state = (i == nav.selected) ? fui::StateSelected : fui::StateNormal;
  }
  fui::TileGridProps props;
  props.items = items;
  props.count = static_cast<uint16_t>(tileCount);
  props.action = ACTION_ROW;
  props.columns = 2;
  props.gap = kTileGap;
  props.tileHeight = kTileHeight;
  props.iconSize = 32;
  props.inputMask = fui::InputTouch;
  props.text = screen.theme().bodyText;
  screen.tileGrid(props);
}

#endif  // CROSSPOINT_MESH
