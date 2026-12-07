#pragma once

#include "activities/UiListActivity.h"

// MeshFu Pocket home: a small logo + title and a grid of tiles (Read, Mesh, Settings,
// and Plugins when plugins are on). Reuses the list base for button and touch
// navigation; the selection index is the tile index.
class PocketHomeActivity final : public UiListActivity {
 public:
  enum class Tile : int16_t { Read, Mesh, Settings, Plugins };

  PocketHomeActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, HomeMenuItem initialItem);

  void onEnter() override;
  bool isHomeActivity() const override { return true; }

 private:
  static constexpr int kMaxTiles = 4;

  int listCount() const override { return tileCount; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override {}
  void drawChrome() override;
  void drawFooter() override;

  void drawLogo(int x, int y, int height) const;

  const HomeMenuItem initialItem;
  Tile tiles[kMaxTiles]{};
  int tileCount = 0;
  freeink::ui::TileGridItem items[kMaxTiles]{};
  int headerBottom = 0;
};
