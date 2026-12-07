#pragma once

#include <string>
#include <vector>

#include "activities/Activity.h"
#include "mesh/MeshLink.h"
#include "mesh/MeshStore.h"

// One conversation (a channel, or a direct chat with one node), drawn the way
// the Meshtastic app does: speech bubbles with the newest at the bottom, ours
// on the right, and a message bar along the bottom. Tap a message to reply to
// it. New messages appear while the live session is up.
//
// Readers without touch (X3, X4): Up/Down select a message, Confirm replies to
// the selected message (or writes a new one), Left/Right page through older
// and newer messages, Back clears the selection and then leaves.
class MeshChatActivity final : public Activity {
 public:
  MeshChatActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, mesh::ConversationKey key,
                   std::string title);

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return mesh::sharedLink().status().busy; }

 private:
  struct Bubble {
    int x = 0, y = 0, w = 0, h = 0;
    size_t index = 0;  // into messages
  };

  void reload();
  void compose();
  void openKeyboard(const std::string& prompt, uint32_t answering);
  void sendText(const std::string& text, uint32_t answering);
  std::string nameOf(uint32_t num) const;
  const mesh::StoredMessage* findById(uint32_t id) const;
  std::string reactionsFor(uint32_t id) const;
  int drawBubble(const mesh::StoredMessage& m, size_t index, int bottom, int bodyTop);
  void layoutRegions();
  bool handleButtonSelection();  // readers without touch; true = redraw
  void collectDrawable(std::vector<size_t>& out) const;  // message indexes, newest first

  mesh::ConversationKey key;
  std::string title;

  // Read on the main loop, drawn on the render task: guarded by RenderLock.
  std::vector<mesh::StoredMessage> messages;  // this conversation, oldest first
  std::vector<mesh::StoredNode> nodes;
  std::vector<Bubble> bubbles;  // drawn this frame, for taps
  uint32_t selfNum = 0;
  size_t scroll = 0;            // messages hidden below the view
  size_t lastShownCount = 0;    // how many messages the view drew
  uint32_t replyId = 0;         // message being answered, 0 = none
  uint32_t selectedId = 0;      // button selection (no-touch readers), 0 = none
  std::string statusText;
  // Fonts, from the Chat text setting (set in onEnter).
  int textFont = 0;
  int metaFont = 0;

  uint32_t seenVersion = 0;
  mesh::Phase seenPhase = mesh::Phase::Idle;
  bool seenBusy = false;
  uint32_t markedTime = 0;

  // Screen regions (logical pixels), set in layoutRegions().
  int bodyTop = 0;
  int bodyBottom = 0;
  int bannerTop = 0;   // reply banner, when replying
  int barTop = 0;      // message bar
  int barBottom = 0;
};
