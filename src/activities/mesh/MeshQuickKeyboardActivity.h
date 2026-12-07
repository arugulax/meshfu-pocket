#pragma once
#if CROSSPOINT_MESH

#include <GfxRenderer.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "activities/Activity.h"

// Quick keyboard for button-only readers (option in Mesh settings; the QWERTY
// grid stays the default). Two presses per letter: the first press picks a
// letter group, the second picks the letter, with the same five buttons
// (Confirm, Up, Right, Down, Left). Common letters sit in the groups, rare
// ones (j q x z) take a third press. Each group is drawn next to the button
// that picks it.
//
// Choosing a group:  Back = delete (on empty text: leave), hold Back = leave,
//                    hold Confirm = done (send), hold Left = word suggestions
//                    (the five boxes show the top words; one press picks).
// Choosing a letter: hold the button = other case, Back = back to the groups.
//
// Returns KeyboardResult{text}, or a cancelled result.
// Cost: no heap besides the text (at most maxLength bytes), tables in flash.
class MeshQuickKeyboardActivity : public Activity {
 public:
  MeshQuickKeyboardActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string title,
                            size_t maxLength);

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return true; }

  // Button slots, in the order the group and letter tables use.
  enum Slot : uint8_t { SlotConfirm, SlotUp, SlotRight, SlotDown, SlotLeft, SlotCount };
  enum class Layer : uint8_t { Letters, More, Punct, Symbols };

 private:
  std::string title;
  std::string text;
  size_t maxLength;

  Layer layer = Layer::Letters;
  int group = -1;  // -1: choosing a group; 0..4: choosing within that group
  bool wordsMode = false;  // choosing a suggested word (group is 0)

  std::vector<std::string> personal;     // words from recent chats
  std::vector<std::string> suggestions;  // for the current partial word, at most 5

  // Press tracking per button (Back, Confirm, Up, Right, Down, Left).
  unsigned long pressedAt[6] = {};
  bool down[6] = {};
  bool longDone[6] = {};

  void pick(int slot, bool longPress);
  void refreshSuggestions();
  void deleteLast();
  bool autoCapital() const;
  void done();
  void cancel();
};

#endif  // CROSSPOINT_MESH
