#pragma once

#include <string>

#include "activities/UiListActivity.h"

// Read tile menu: continue the last book, Library, Browse files, and the OPDS
// browser when servers are configured.
class ReadMenuActivity final : public UiListActivity {
 public:
  ReadMenuActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;

 private:
  enum class Entry : uint8_t { Continue, Library, Files, Opds };
  static constexpr int kMaxRows = 4;

  int listCount() const override { return rowCount; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override { return "Read"; }

  Entry entries[kMaxRows]{};
  freeink::ui::ListItem rows[kMaxRows]{};
  int rowCount = 0;
  std::string continuePath;
  std::string continueTitle;
};
