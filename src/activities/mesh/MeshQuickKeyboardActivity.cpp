#if CROSSPOINT_MESH

#include "MeshQuickKeyboardActivity.h"

#include <HalGPIO.h>
#include <I18n.h>

#include <Arduino.h>

#include <algorithm>
#include <cstdio>
#include <utility>
#include <vector>

#include "MappedInputManager.h"
#include "activities/RenderLock.h"
#include "mesh/MeshWords.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

enum class Kind : uint8_t { Char, Space, More, Punct, Symbols, Letters };

struct QKey {
  const char* out;      // the character typed (Char)
  const char* label;    // shown when choosing the letter
  const char* summary;  // shown in the group overview
  Kind kind;
};

#define QK_C(s) {s, s, s, Kind::Char}
constexpr QKey kSpace = {" ", "space", "spc", Kind::Space};
constexpr QKey kMore = {"", "j q x z '", "j-z", Kind::More};
constexpr QKey kPunct = {"", ". , ? !", ".?!", Kind::Punct};
constexpr QKey kSym = {"", "123", "123", Kind::Symbols};
constexpr QKey kAbc = {"", "abc", "abc", Kind::Letters};

// Slot order in every group: Confirm, Up, Right, Down, Left.
// Letters by English frequency: the first group (Confirm) holds space and the
// four most common letters, so the most typed characters are Confirm twice
// or Confirm then one more press.
constexpr QKey kLetters[5][5] = {
    {kSpace, QK_C("e"), QK_C("t"), QK_C("a"), QK_C("o")},
    {QK_C("i"), QK_C("n"), QK_C("s"), QK_C("h"), QK_C("r")},
    {QK_C("d"), QK_C("l"), QK_C("u"), QK_C("c"), QK_C("m")},
    {QK_C("w"), QK_C("f"), QK_C("g"), QK_C("y"), QK_C("p")},
    {QK_C("b"), QK_C("v"), QK_C("k"), kMore, kPunct},
};
constexpr QKey kMoreGroup[5] = {QK_C("j"), QK_C("q"), QK_C("x"), QK_C("z"), QK_C("'")};
constexpr QKey kPunctGroup[5] = {QK_C("."), QK_C(","), QK_C("?"), QK_C("!"), kSym};
constexpr QKey kSymbols[5][5] = {
    {kSpace, QK_C("."), QK_C(","), QK_C("?"), QK_C("!")},
    {QK_C("1"), QK_C("2"), QK_C("3"), QK_C("4"), QK_C("5")},
    {QK_C("6"), QK_C("7"), QK_C("8"), QK_C("9"), QK_C("0")},
    {QK_C("'"), QK_C(":"), QK_C("-"), QK_C("/"), QK_C("@")},
    {QK_C("("), QK_C(")"), QK_C("#"), QK_C("+"), kAbc},
};
#undef QK_C

using Layer = MeshQuickKeyboardActivity::Layer;

const QKey* groupKeys(const Layer layer, const int group) {
  switch (layer) {
    case Layer::More:
      return kMoreGroup;
    case Layer::Punct:
      return kPunctGroup;
    case Layer::Symbols:
      return kSymbols[group];
    case Layer::Letters:
    default:
      return kLetters[group];
  }
}

// Buttons tracked by loop(): index 0 Back, then the five slots.
constexpr MappedInputManager::Button kButtons[6] = {
    MappedInputManager::Button::Back, MappedInputManager::Button::Confirm, MappedInputManager::Button::Up,
    MappedInputManager::Button::Right, MappedInputManager::Button::Down, MappedInputManager::Button::Left,
};
// kButtons index -> slot (index 0, Back, has no slot).
constexpr int kSlotOf[6] = {-1, MeshQuickKeyboardActivity::SlotConfirm, MeshQuickKeyboardActivity::SlotUp,
                            MeshQuickKeyboardActivity::SlotRight, MeshQuickKeyboardActivity::SlotDown,
                            MeshQuickKeyboardActivity::SlotLeft};

constexpr unsigned long kHoldMs = 600;       // hold a letter: other case; hold Confirm: send
constexpr unsigned long kLeaveHoldMs = 1000;  // hold Back while choosing a group: leave

bool isLower(const char c) { return c >= 'a' && c <= 'z'; }

// Draws up to three centred lines in a box with the largest UI font that fits.
void drawBoxLines(const GfxRenderer& renderer, const int x, const int y, const int w, const int h,
                  const std::vector<std::string>& lines, const bool bold) {
  renderer.drawRect(x, y, w, h, 2, true);
  const int fonts[] = {UI_12_FONT_ID, UI_10_FONT_ID, SMALL_FONT_ID};
  const auto style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  int font = SMALL_FONT_ID;
  for (const int f : fonts) {
    bool fits = renderer.getLineHeight(f) * static_cast<int>(lines.size()) <= h - 6;
    for (const auto& line : lines) {
      if (renderer.getTextWidth(f, line.c_str(), style) > w - 10) fits = false;
    }
    if (fits) {
      font = f;
      break;
    }
  }
  const int lineH = renderer.getLineHeight(font);
  int ty = y + (h - lineH * static_cast<int>(lines.size())) / 2;
  for (const auto& line : lines) {
    const int tw = renderer.getTextWidth(font, line.c_str(), style);
    renderer.drawText(font, x + (w - tw) / 2, ty, line.c_str(), true, style);
    ty += lineH;
  }
}

}  // namespace

MeshQuickKeyboardActivity::MeshQuickKeyboardActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                     std::string title, const size_t maxLength)
    : Activity("MeshQuickKeyboard", renderer, mappedInput), title(std::move(title)), maxLength(maxLength) {}

void MeshQuickKeyboardActivity::onEnter() {
  Activity::onEnter();
  text.reserve(maxLength ? maxLength : 64);
  mesh::words::collectPersonal(personal);
  refreshSuggestions();
  requestUpdate();
}

bool MeshQuickKeyboardActivity::autoCapital() const {
  // Capital at the start and after ". ", "? ", "! ".
  if (text.empty()) return true;
  if (text.back() != ' ') return false;
  size_t i = text.size();
  while (i > 0 && text[i - 1] == ' ') --i;
  if (i == 0) return true;
  const char c = text[i - 1];
  return c == '.' || c == '?' || c == '!';
}

void MeshQuickKeyboardActivity::deleteLast() {
  if (text.empty()) return;
  size_t i = text.size() - 1;
  while (i > 0 && (static_cast<uint8_t>(text[i]) & 0xC0) == 0x80) --i;
  text.erase(i);
}

void MeshQuickKeyboardActivity::refreshSuggestions() {
  mesh::words::suggest(mesh::words::currentPrefix(text), personal, suggestions, SlotCount);
}

void MeshQuickKeyboardActivity::pick(const int slot, const bool longPress) {
  if (group < 0 || slot < 0 || slot >= SlotCount) return;
  if (wordsMode) {
    if (static_cast<size_t>(slot) < suggestions.size()) {
      std::string next = text;
      mesh::words::applySuggestion(next, suggestions[slot]);
      if (maxLength == 0 || next.size() <= maxLength) text = std::move(next);
    }
    wordsMode = false;
    group = -1;
    return;
  }
  const QKey& k = groupKeys(layer, group)[slot];
  switch (k.kind) {
    case Kind::More:
      layer = Layer::More;
      group = 0;
      return;
    case Kind::Punct:
      layer = Layer::Punct;
      group = 0;
      return;
    case Kind::Symbols:
      layer = Layer::Symbols;
      group = -1;
      return;
    case Kind::Letters:
      layer = Layer::Letters;
      group = -1;
      return;
    case Kind::Space:
    case Kind::Char: {
      char c = k.out[0];
      if (isLower(c) && (autoCapital() != longPress)) c = static_cast<char>(c - 'a' + 'A');
      if (maxLength == 0 || text.size() < maxLength) text.push_back(c);
      break;
    }
  }
  if (layer == Layer::More || layer == Layer::Punct) layer = Layer::Letters;
  group = -1;
}

void MeshQuickKeyboardActivity::done() {
  if (text.empty()) {
    cancel();
    return;
  }
  setResult(KeyboardResult{text});
  finish();
}

void MeshQuickKeyboardActivity::cancel() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}

void MeshQuickKeyboardActivity::loop() {
  enum class Exit : uint8_t { None, Done, Cancel };
  Exit exitAction = Exit::None;
  bool changed = false;
  const unsigned long now = millis();
  {
    // Same lock as render(): text, group and suggestions change here.
    RenderLock lock(*this);
    for (int i = 0; i < 6 && exitAction == Exit::None; ++i) {
      const auto b = kButtons[i];
      if (mappedInput.wasPressed(b)) {
        down[i] = true;
        longDone[i] = false;
        pressedAt[i] = now;
      }
      if (down[i] && !longDone[i] && mappedInput.isPressed(b)) {
        const unsigned long held = now - pressedAt[i];
        if (i == 0 && group < 0 && held >= kLeaveHoldMs) {
          longDone[i] = true;
          exitAction = Exit::Cancel;
        } else if (i == 1 && group < 0 && held >= kHoldMs) {
          longDone[i] = true;
          exitAction = Exit::Done;
        } else if (i == 5 && group < 0 && held >= kHoldMs && !suggestions.empty()) {
          longDone[i] = true;
          wordsMode = true;
          group = 0;
          changed = true;
        } else if (i > 0 && group >= 0 && !wordsMode && held >= kHoldMs) {
          longDone[i] = true;
          pick(kSlotOf[i], true);
          changed = true;
        }
      }
      if (mappedInput.wasReleased(b)) {
        const bool shortPress = down[i] && !longDone[i];
        down[i] = false;
        if (!shortPress) continue;
        if (i == 0) {
          if (group >= 0) {
            group = -1;
            wordsMode = false;
            if (layer == Layer::More || layer == Layer::Punct) layer = Layer::Letters;
          } else if (text.empty()) {
            exitAction = Exit::Cancel;
            continue;
          } else {
            deleteLast();
          }
        } else if (group < 0) {
          group = kSlotOf[i];
        } else {
          pick(kSlotOf[i], false);
        }
        changed = true;
      }
    }
    if (changed) refreshSuggestions();
  }
  if (exitAction == Exit::Done) {
    done();
    return;
  }
  if (exitAction == Exit::Cancel) {
    cancel();
    return;
  }
  if (changed) requestUpdate();
}

void MeshQuickKeyboardActivity::render(RenderLock&&) {
  // Portrait, like the button hints: the boxes sit next to the physical buttons.
  const GfxRenderer::Orientation orig = renderer.getOrientation();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  renderer.clearScreen();

  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, W, metrics.headerHeight}, title.c_str());

  const bool choosingGroup = group < 0;
  // Text for each slot: the group overview, or the single keys of the chosen group.
  std::vector<std::string> slotLines[SlotCount];
  for (int s = 0; s < SlotCount; ++s) {
    if (wordsMode) {
      slotLines[s] = {static_cast<size_t>(s) < suggestions.size() ? suggestions[s] : std::string()};
    } else if (choosingGroup) {
      const QKey* keys = groupKeys(layer, s);
      std::string a;
      std::string b;
      for (int j = 0; j < 5; ++j) {
        std::string& line = j < 3 ? a : b;
        if (!line.empty()) line += ' ';
        line += keys[j].summary;
      }
      slotLines[s] = {a, b};
    } else {
      const QKey& k = groupKeys(layer, group)[s];
      std::string label = k.label;
      if (k.kind == Kind::Char && isLower(k.out[0]) && autoCapital()) {
        label[0] = static_cast<char>(label[0] - 'a' + 'A');
      }
      slotLines[s] = {label};
    }
  }

  // Front buttons: same columns as the theme's button hints.
  const int lineH = renderer.getLineHeight(UI_12_FONT_ID);
  const int frontH = lineH * 2 + 16;
  const int frontY = H - frontH - 2;
  constexpr int kNarrow[] = {25, 130, 245, 350};
  constexpr int kWide[] = {38, 154, 268, 384};
  const int* cols = W >= 528 ? kWide : kNarrow;
  constexpr int kColW = 106;
  // Which logical button sits at each physical position.
  static const char* const kTagBack = "B";
  static const char* const kTagConfirm = "C";
  static const char* const kTagLeft = "L";
  static const char* const kTagRight = "R";
  const auto order = mappedInput.mapLabels(kTagBack, kTagConfirm, kTagLeft, kTagRight);
  const char* physical[4] = {order.btn1, order.btn2, order.btn3, order.btn4};
  for (int p = 0; p < 4; ++p) {
    std::vector<std::string> lines;
    bool bold = true;
    if (physical[p] == kTagBack) {
      lines = choosingGroup ? std::vector<std::string>{text.empty() ? "Close" : "Delete"}
                            : std::vector<std::string>{"Back"};
      bold = false;
    } else if (physical[p] == kTagConfirm) {
      lines = slotLines[SlotConfirm];
      if (lines.size() == 1 && lines[0].empty()) lines.clear();
    } else if (physical[p] == kTagLeft) {
      lines = slotLines[SlotLeft];
      if (lines.size() == 1 && lines[0].empty()) lines.clear();
    } else if (physical[p] == kTagRight) {
      lines = slotLines[SlotRight];
      if (lines.size() == 1 && lines[0].empty()) lines.clear();
    }
    if (!lines.empty()) drawBoxLines(renderer, cols[p], frontY, kColW, frontH, lines, bold);
  }

  // Side buttons (Up, Down): three short lines each.
  auto sideLines = [&](const int slot) {
    const std::vector<std::string>& src = slotLines[slot];
    if (!choosingGroup || wordsMode) return src;
    const QKey* keys = groupKeys(layer, slot);
    return std::vector<std::string>{std::string(keys[0].summary) + " " + keys[1].summary,
                                    std::string(keys[2].summary) + " " + keys[3].summary, keys[4].summary};
  };
  const int sideW = 84;
  const int sideH = lineH * 3 + 16;
  int textX0 = 12;
  int textX1 = W - 12;
  if (gpio.hasEdgeSideButtons()) {
    // X3, X4 Pro: Up on the left edge, Down on the right edge, near the top.
    const int y = std::max(metrics.topPadding + metrics.headerHeight + 4, 195 - sideH / 2);
    const auto up = sideLines(SlotUp);
    const auto dn = sideLines(SlotDown);
    if (!(up.size() == 1 && up[0].empty())) drawBoxLines(renderer, 2, y, sideW, sideH, up, true);
    if (!(dn.size() == 1 && dn[0].empty())) drawBoxLines(renderer, W - sideW - 2, y, sideW, sideH, dn, true);
    textX0 = sideW + 10;
    textX1 = W - sideW - 10;
  } else {
    // Both side buttons on the right edge, stacked.
    const int y = 345 + 40 - sideH;
    drawBoxLines(renderer, W - sideW - 2, y, sideW, sideH, sideLines(SlotUp), true);
    drawBoxLines(renderer, W - sideW - 2, y + sideH + 6, sideW, sideH, sideLines(SlotDown), true);
    textX1 = W - sideW - 10;
  }

  // Text field: wrapped, newest lines visible, cursor bar at the end.
  const int textY0 = metrics.topPadding + metrics.headerHeight + 8;
  const int helpH = renderer.getLineHeight(UI_10_FONT_ID) + renderer.getLineHeight(SMALL_FONT_ID) + 6;
  const int textY1 = frontY - helpH - 8;
  renderer.drawRect(textX0, textY0, textX1 - textX0, textY1 - textY0, 1, true);
  const int innerW = textX1 - textX0 - 16;
  std::vector<std::string> lines;
  {
    const std::string shown = text + "|";
    std::string line;
    size_t lastSpace = std::string::npos;
    for (size_t i = 0; i < shown.size(); ++i) {
      line.push_back(shown[i]);
      if (shown[i] == ' ') lastSpace = line.size();
      if (renderer.getTextWidth(UI_12_FONT_ID, line.c_str()) > innerW && line.size() > 1) {
        std::string rest;
        if (lastSpace != std::string::npos && lastSpace < line.size()) {
          rest = line.substr(lastSpace);
          line.erase(lastSpace);
        } else {
          // No space: break before this character (keep UTF-8 sequences whole).
          size_t cut = line.size() - 1;
          while (cut > 0 && (static_cast<uint8_t>(line[cut]) & 0xC0) == 0x80) --cut;
          if (cut == 0) cut = line.size() - 1;
          rest = line.substr(cut);
          line.erase(cut);
        }
        lines.push_back(line);
        line = rest;
        lastSpace = std::string::npos;
      }
    }
    lines.push_back(line);
  }
  const int maxLines = std::max(1, (textY1 - textY0 - 12) / lineH);
  const size_t first = lines.size() > static_cast<size_t>(maxLines) ? lines.size() - maxLines : 0;
  int ty = textY0 + 6;
  for (size_t i = first; i < lines.size(); ++i) {
    renderer.drawText(UI_12_FONT_ID, textX0 + 8, ty, lines[i].c_str());
    ty += lineH;
  }

  // Help and count under the text field.
  char count[24];
  snprintf(count, sizeof count, "%u/%u", static_cast<unsigned>(text.size()), static_cast<unsigned>(maxLength));
  // Line 1: suggestions (or what to press); line 2: holds.
  std::string help1;
  if (wordsMode) {
    help1 = "Press the button for the word";
  } else if (choosingGroup && !suggestions.empty()) {
    help1 = "Hold Left:";
    for (size_t i = 0; i < suggestions.size() && i < 3; ++i) help1 += "  " + suggestions[i];
  } else {
    help1 = choosingGroup ? "Press a button for its group" : "Press the button for the letter";
  }
  const char* help2 = (choosingGroup && !wordsMode) ? "Hold OK: send   Hold Back: close"
                      : wordsMode                 ? "Back: groups"
                                                  : "Hold: other case   Back: groups";
  const int h1 = renderer.getLineHeight(UI_10_FONT_ID);
  int maxW = textX1 - textX0;
  if (maxLength) maxW -= renderer.getTextWidth(SMALL_FONT_ID, count) + 8;
  while (help1.size() > 4 && renderer.getTextWidth(UI_10_FONT_ID, help1.c_str()) > maxW) {
    // Drop the last word that does not fit.
    const size_t cut = help1.rfind("  ");
    if (cut == std::string::npos || cut < 10) break;
    help1.erase(cut);
  }
  renderer.drawText(UI_10_FONT_ID, textX0, textY1 + 4, help1.c_str());
  renderer.drawText(SMALL_FONT_ID, textX0, textY1 + 4 + h1, help2);
  if (maxLength) {
    const int cw = renderer.getTextWidth(SMALL_FONT_ID, count);
    renderer.drawText(SMALL_FONT_ID, textX1 - cw, textY1 + 4, count);
  }

  renderer.displayBuffer();
  renderer.setOrientation(orig);
}

#endif  // CROSSPOINT_MESH
