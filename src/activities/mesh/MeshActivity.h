#pragma once

#include <string>
#include <vector>

#include "activities/UiListActivity.h"
#include "mesh/MeshLink.h"
#include "mesh/MeshStore.h"

// Mesh home: the conversations (channels first, then direct chats, newest
// first), then Nodes and Settings. Opening it starts the live session with the
// paired node; the session closes after a few idle minutes or on leaving.
class MeshActivity final : public UiListActivity {
 public:
  MeshActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool preventAutoSleep() override { return link.status().busy; }

 private:
  struct Row {
    enum Kind : uint8_t { Status, Conversation, Nodes, Settings } kind = Status;
    mesh::ConversationKey key;
    std::string label;
    std::string subtitle;
    std::string value;
  };

  int listCount() const override { return static_cast<int>(items.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override { return "Mesh"; }
  void onBackButton() override;

  void rebuild();
  void openChat(const Row& row);
  void openNodes();
  void openSettings();
  void connect();

  mesh::MeshLink& link = mesh::sharedLink();
  uint32_t seenVersion = 0;
  mesh::Phase seenPhase = mesh::Phase::Idle;
  bool seenBusy = false;
  bool dirty = true;

  // Written under the render lock, read by buildScreen.
  std::vector<Row> rows;
  std::vector<freeink::ui::ListItem> items;
};

// Mesh settings: refresh the node list, message checks, pairing.
class MeshSettingsActivity final : public UiListActivity {
 public:
  MeshSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;
  void loop() override;
  bool preventAutoSleep() override { return mesh::sharedLink().status().busy; }

 private:
  enum RowId : int { RowNodes, RowCheck, RowSleepCheck, RowChatText, RowKeyboard, RowPair, RowCount };
  int listCount() const override { return RowCount; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override { return "Mesh settings"; }

  void refreshText();

  mesh::Phase seenPhase = mesh::Phase::Idle;
  bool seenBusy = false;
  std::string nodesSubtitle;
  std::string checkValue;
  std::string pairSubtitle;
  freeink::ui::ListItem rows[RowCount]{};
};
