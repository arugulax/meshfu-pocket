#pragma once

#include <string>
#include <vector>

#include "activities/UiListActivity.h"
#include "mesh/MeshLink.h"
#include "mesh/MeshStore.h"

// Node list from the last sync, most recently heard first. Tap a node to open
// a direct chat with it.
class MeshNodesActivity final : public UiListActivity {
 public:
  MeshNodesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;

 private:
  int listCount() const override { return static_cast<int>(items.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override { return "Nodes"; }

  std::vector<uint32_t> nums;
  std::vector<std::string> names;
  std::vector<std::string> labels;
  std::vector<std::string> subtitles;
  std::vector<std::string> values;
  std::vector<freeink::ui::ListItem> items;
};

// Quick replies, shown before the keyboard on readers without touch: the first
// row opens the keyboard, then the user's list (quick_replies.txt on the card),
// then texts sent recently. Picking a text returns it at once as a
// KeyboardResult; the first row returns an empty text (= open the keyboard).
// Back returns no result.
class MeshQuickReplyActivity final : public UiListActivity {
 public:
  MeshQuickReplyActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string title);
  void onEnter() override;

 private:
  int listCount() const override { return static_cast<int>(items.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override { return title.c_str(); }

  std::string title;
  std::vector<std::string> texts;  // per row; row 0 is "" (keyboard)
  std::vector<std::string> labels;
  std::vector<std::string> subtitles;
  std::vector<freeink::ui::ListItem> items;
};

// Scan for Meshtastic nodes, pick one, enter its PIN, then sync to pair.
class MeshPairActivity final : public UiListActivity {
 public:
  MeshPairActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, mesh::MeshLink& link);
  void onEnter() override;
  void loop() override;
  bool preventAutoSleep() override { return link.status().busy; }

 private:
  int listCount() const override { return static_cast<int>(items.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override { return "Pair node"; }
  void onBackButton() override;

  void rebuild();
  void askPin(const mesh::ScanHit& hit);

  mesh::MeshLink& link;
  mesh::Phase lastPhase = mesh::Phase::Idle;
  bool lastBusy = false;
  std::string statusText;
  std::vector<mesh::ScanHit> hits;
  std::vector<std::string> labels;
  std::vector<std::string> values;
  std::vector<freeink::ui::ListItem> items;
};
