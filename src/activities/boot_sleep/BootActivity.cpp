#include "BootActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "fontIds.h"
#include "images/Logo120.h"
#if CROSSPOINT_MESH
#include "images/PocketLogo160.h"
#endif

void BootActivity::onEnter() {
  Activity::onEnter();

  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  renderer.clearScreen();
#if CROSSPOINT_MESH
  // MeshFu Pocket logo, same placement as the sleep screen.
  constexpr int kLogo = 160;
  const int logoY = (pageHeight - kLogo) / 2 - 24;
  renderer.drawIcon(PocketLogo160, (pageWidth - kLogo) / 2, logoY, kLogo);
  renderer.drawCenteredText(UI_12_FONT_ID, logoY + kLogo + 28, "MeshFu Pocket", true, EpdFontFamily::BOLD);
  renderer.drawCenteredText(SMALL_FONT_ID, logoY + kLogo + 28 + renderer.getLineHeight(UI_12_FONT_ID) + 6,
                            tr(STR_BOOTING));
#else
  renderer.drawImage(Logo120, (pageWidth - 120) / 2, (pageHeight - 120) / 2, 120, 120);
  renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2 + 70, tr(STR_CROSSPOINT), true, EpdFontFamily::BOLD);
  renderer.drawCenteredText(SMALL_FONT_ID, pageHeight / 2 + 95, tr(STR_BOOTING));
#endif
  renderer.drawCenteredText(SMALL_FONT_ID, pageHeight - 30, CROSSPOINT_VERSION);
  renderer.displayBuffer();
}
