#if CROSSPOINT_MESH
// Mesh feature: built only for boards that set CROSSPOINT_MESH (x4pro).

#include "MeshActivity.h"

#include <BlePageTurner.h>
#include <GfxRenderer.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "MappedInputManager.h"
#include "MeshChatActivity.h"
#include "MeshListActivities.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {
constexpr uint32_t kRadioStopTimeoutMs = 3000;
constexpr uint32_t kShutdownTimeoutMs = 15000;
#ifdef BOARD_HAS_PSRAM
constexpr size_t kMaxLoaded = 200;
#else
constexpr size_t kMaxLoaded = 60;  // ESP32-C3: no PSRAM
#endif
constexpr int kPreviewWidth = 300;

std::string formatAgo(uint32_t then) {
  const time_t now = time(nullptr);
  if (!then || now < static_cast<time_t>(then)) return "never";
  const long s = static_cast<long>(now - then);
  char buf[32];
  if (s < 60) {
    snprintf(buf, sizeof buf, "just now");
  } else if (s < 3600) {
    snprintf(buf, sizeof buf, "%ld min ago", s / 60);
  } else if (s < 86400) {
    snprintf(buf, sizeof buf, "%ld h ago", s / 3600);
  } else {
    snprintf(buf, sizeof buf, "%ld days ago", s / 86400);
  }
  return buf;
}

std::string shortTime(uint32_t t) {
  if (!t) return "";
  const time_t when = static_cast<time_t>(t);
  const time_t now = time(nullptr);
  struct tm tw;
  struct tm tn;
  localtime_r(&when, &tw);
  localtime_r(&now, &tn);
  char buf[16];
  strftime(buf, sizeof buf, (tw.tm_year == tn.tm_year && tw.tm_yday == tn.tm_yday) ? "%H:%M" : "%b %d", &tw);
  return buf;
}

std::string nodeName(const std::vector<mesh::StoredNode>& nodes, uint32_t num, bool preferLong) {
  for (const auto& n : nodes) {
    if (n.num != num) continue;
    if (preferLong && !n.longName.empty()) return n.longName;
    if (!n.shortName.empty()) return n.shortName;
    if (!n.longName.empty()) return n.longName;
  }
  char buf[12];
  snprintf(buf, sizeof buf, "!%08lx", static_cast<unsigned long>(num));
  return buf;
}

void setListMargins(GfxRenderer& renderer, UiAppHost::UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  screen.setContentMarginFromScreen(fui::Insets{
      static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
      static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
      static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), static_cast<int16_t>(safe.x)});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
}
}  // namespace

// --- Conversations ---------------------------------------------------------------

MeshActivity::MeshActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("Mesh", renderer, mappedInput) {}

void MeshActivity::onEnter() {
  UiListActivity::onEnter();
  // The page-turner radio and this screen cannot share the NimBLE stack.
  if (!bleturner::stopNow(kRadioStopTimeoutMs)) LOG_ERR("MESH", "page turner radio did not stop");
  mesh::setMeshScreenOpen(true);
  mesh::clearUnreadDirect();  // the list shows what is unread
  connect();
  rebuild();
}

void MeshActivity::onExit() {
  if (!link.shutdown(kShutdownTimeoutMs)) LOG_ERR("MESH", "mesh job still running at exit");
  mesh::setMeshScreenOpen(false);
  UiListActivity::onExit();
}

void MeshActivity::onBackButton() { finish(); }

void MeshActivity::connect() {
  mesh::Peer peer;
  if (!mesh::store::loadPeer(peer)) return;
  link.touch();
  if (!link.status().busy) link.startSession();
}

void MeshActivity::rebuild() {
  mesh::Peer peer;
  const bool paired = mesh::store::loadPeer(peer);
  mesh::LinkState state;
  mesh::store::loadState(state);
  std::vector<mesh::StoredMessage> msgs;
  mesh::store::loadRecentMessages(msgs, kMaxLoaded);
  std::vector<mesh::StoredNode> nodes;
  mesh::store::loadNodes(nodes);
  std::vector<mesh::StoredChannel> channels;
  mesh::store::loadChannels(channels);
  const mesh::LinkStatus st = link.status();

  std::vector<Row> built;
  built.reserve(16);

  // Connection row.
  Row status;
  status.kind = Row::Status;
  status.label = paired ? std::string(peer.name) : "No node paired";
  if (!paired) {
    status.subtitle = "Tap to pair a Meshtastic node";
  } else if (st.phase == mesh::Phase::Live) {
    status.subtitle = "Connected: messages arrive as they come";
  } else if (st.busy) {
    status.subtitle = std::string(mesh::phaseLabel(st.phase)) + "...";
  } else if (st.phase == mesh::Phase::Failed) {
    status.subtitle = std::string("Not connected: ") + st.detail + ". Tap to retry";
  } else {
    status.subtitle = "Offline. Tap to connect (last sync " + formatAgo(state.lastSyncTime) + ")";
  }
  built.push_back(std::move(status));

  // Conversations: every channel, then direct chats that have messages.
  struct Conv {
    mesh::ConversationKey key;
    const mesh::StoredMessage* last = nullptr;
    int unread = 0;
  };
  std::vector<Conv> convs;
  convs.reserve(16);
  auto find = [&](const mesh::ConversationKey& k) -> Conv& {
    for (auto& c : convs) {
      if (c.key == k) return c;
    }
    Conv c;
    c.key = k;
    convs.push_back(c);
    return convs.back();
  };
  if (channels.empty()) {
    find(mesh::ConversationKey{false, 0});
  } else {
    for (const auto& c : channels) find(mesh::ConversationKey{false, c.index});
  }
  for (const auto& m : msgs) {
    if (m.emoji) continue;
    Conv& c = find(mesh::store::conversationOf(m, state.myNodeNum));
    c.last = &m;
  }
  for (auto& c : convs) {
    const uint32_t mark = mesh::store::readMark(c.key);
    for (const auto& m : msgs) {
      if (!m.emoji && m.dir == mesh::Direction::In && m.time > mark &&
          mesh::store::conversationOf(m, state.myNodeNum) == c.key) {
        ++c.unread;
      }
    }
  }
  // Channels in index order first, then direct chats newest first.
  std::stable_sort(convs.begin(), convs.end(), [](const Conv& a, const Conv& b) {
    if (a.key.direct != b.key.direct) return !a.key.direct;
    if (!a.key.direct) return a.key.value < b.key.value;
    const uint32_t ta = a.last ? a.last->time : 0;
    const uint32_t tb = b.last ? b.last->time : 0;
    return ta > tb;
  });

  for (const auto& c : convs) {
    Row r;
    r.kind = Row::Conversation;
    r.key = c.key;
    if (c.key.direct) {
      r.label = nodeName(nodes, c.key.value, true);
    } else {
      std::string name;
      for (const auto& ch : channels) {
        if (ch.index == c.key.value) name = ch.name;
      }
      if (name.empty()) name = c.key.value == 0 ? "Primary channel" : "Channel " + std::to_string(c.key.value);
      r.label = "# " + name;
    }
    if (c.last) {
      const std::string who =
          c.last->dir == mesh::Direction::In ? nodeName(nodes, c.last->from, false) : std::string("You");
      r.subtitle = renderer.truncatedText(SMALL_FONT_ID, (who + ": " + c.last->text).c_str(), kPreviewWidth);
    } else {
      r.subtitle = "No messages yet";
    }
    if (c.unread > 0) {
      r.value = std::to_string(c.unread) + " new";
    } else if (c.last) {
      r.value = shortTime(c.last->time);
    }
    built.push_back(std::move(r));
  }

  Row nodesRow;
  nodesRow.kind = Row::Nodes;
  nodesRow.label = "Nodes";
  nodesRow.subtitle = "Start a direct chat";
  nodesRow.value = std::to_string(nodes.size());
  built.push_back(std::move(nodesRow));
  Row settingsRow;
  settingsRow.kind = Row::Settings;
  settingsRow.label = "Mesh settings";
  settingsRow.subtitle = "Node list, message checks, pairing";
  built.push_back(std::move(settingsRow));

  RenderLock lock(*this);
  rows = std::move(built);
  items.assign(rows.size(), fui::ListItem{});
  for (size_t i = 0; i < rows.size(); ++i) {
    items[i].label = rows[i].label.c_str();
    if (!rows[i].subtitle.empty()) items[i].subtitle = rows[i].subtitle.c_str();
    if (!rows[i].value.empty()) items[i].value = rows[i].value.c_str();
    items[i].actionValue = static_cast<int16_t>(i);
  }
}

void MeshActivity::loop() {
  const mesh::LinkStatus st = link.status();
  const uint32_t version = mesh::messagesVersion();
  if (dirty || version != seenVersion || st.phase != seenPhase || st.busy != seenBusy) {
    dirty = false;
    seenVersion = version;
    seenPhase = st.phase;
    seenBusy = st.busy;
    rebuild();
    requestUpdate();
  }
  UiListActivity::loop();
}

void MeshActivity::activateIndex(const int index) {
  app.clearTapFlash();
  nav.selected = index;
  link.touch();
  Row row;
  {
    RenderLock lock(*this);
    if (index < 0 || static_cast<size_t>(index) >= rows.size()) return;
    row = rows[static_cast<size_t>(index)];
  }
  switch (row.kind) {
    case Row::Status: {
      mesh::Peer peer;
      if (!mesh::store::loadPeer(peer)) {
        openSettings();
      } else if (!link.status().busy) {
        link.startSession();
      }
      break;
    }
    case Row::Conversation:
      openChat(row);
      break;
    case Row::Nodes:
      openNodes();
      break;
    case Row::Settings:
      openSettings();
      break;
  }
}

void MeshActivity::openChat(const Row& row) {
  std::string title = row.label;
  if (title.size() > 2 && title[0] == '#') title = title.substr(2);
  auto activity = makeUniqueNoThrow<MeshChatActivity>(renderer, mappedInput, row.key, title);
  if (activity) startActivityForResult(std::move(activity), [this](const ActivityResult&) { dirty = true; });
}

void MeshActivity::openNodes() {
  auto activity = makeUniqueNoThrow<MeshNodesActivity>(renderer, mappedInput);
  if (activity) startActivityForResult(std::move(activity), [this](const ActivityResult&) { dirty = true; });
}

void MeshActivity::openSettings() {
  auto activity = makeUniqueNoThrow<MeshSettingsActivity>(renderer, mappedInput);
  if (activity) {
    startActivityForResult(std::move(activity), [this](const ActivityResult&) {
      dirty = true;
      connect();  // pairing or a node-list refresh may have ended the session
    });
  }
}

void MeshActivity::buildScreen(UiScreen& screen) {
  setListMargins(renderer, screen);
  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  syncListViewport(screen, props);
  screen.list(props);
}

// --- Settings --------------------------------------------------------------------

MeshSettingsActivity::MeshSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("MeshSettings", renderer, mappedInput) {}

void MeshSettingsActivity::onEnter() {
  UiListActivity::onEnter();
  refreshText();
}

void MeshSettingsActivity::refreshText() {
  mesh::Peer peer;
  const bool paired = mesh::store::loadPeer(peer);
  mesh::LinkState state;
  mesh::store::loadState(state);
  std::vector<mesh::StoredNode> nodes;
  mesh::store::loadNodes(nodes);
  const mesh::LinkStatus st = mesh::sharedLink().status();
  const uint8_t minutes = mesh::checkMinutes();

  RenderLock lock(*this);
  if (st.busy && st.phase != mesh::Phase::Live) {
    nodesSubtitle = std::string(mesh::phaseLabel(st.phase)) + (st.detail[0] ? std::string(": ") + st.detail : "");
  } else {
    nodesSubtitle = std::to_string(nodes.size()) + " nodes, fetched " + formatAgo(state.lastNodesTime);
  }
  checkValue = minutes ? "Every " + std::to_string(minutes) + " min" : std::string("Off");
  pairSubtitle = paired ? std::string("Paired: ") + peer.name : "No node paired";

  rows[RowNodes] = fui::ListItem{};
  rows[RowNodes].label = "Refresh node list";
  rows[RowNodes].subtitle = nodesSubtitle.c_str();
  rows[RowCheck] = fui::ListItem{};
  rows[RowCheck].label = "Check for messages";
  rows[RowCheck].subtitle = "While awake, outside Mesh";
  rows[RowCheck].value = checkValue.c_str();
  rows[RowSleepCheck] = fui::ListItem{};
  rows[RowSleepCheck].label = "Check while asleep";
  rows[RowSleepCheck].subtitle = minutes ? "Wakes the reader; uses more battery" : "Needs a check interval";
  rows[RowSleepCheck].value = mesh::sleepCheck() ? "On" : "Off";
  rows[RowChatText] = fui::ListItem{};
  rows[RowChatText].label = "Chat text";
  rows[RowChatText].subtitle = "Size of messages in conversations";
  rows[RowChatText].value = mesh::chatTextLarge() ? "Large" : "Normal";
  rows[RowKeyboard] = fui::ListItem{};
  rows[RowKeyboard].label = "Keyboard";
  rows[RowKeyboard].subtitle = mesh::quickKeyboard() ? "Two presses per letter" : "Letter grid, move with arrows";
  rows[RowKeyboard].value = mesh::quickKeyboard() ? "Quick" : "Grid";
  rows[RowPair] = fui::ListItem{};
  rows[RowPair].label = "Pair node";
  rows[RowPair].subtitle = pairSubtitle.c_str();
  for (int i = 0; i < RowCount; ++i) rows[i].actionValue = static_cast<int16_t>(i);
}

void MeshSettingsActivity::loop() {
  const mesh::LinkStatus st = mesh::sharedLink().status();
  if (st.phase != seenPhase || st.busy != seenBusy) {
    seenPhase = st.phase;
    seenBusy = st.busy;
    refreshText();
    requestUpdate();
  }
  UiListActivity::loop();
}

void MeshSettingsActivity::activateIndex(const int index) {
  app.clearTapFlash();
  nav.selected = index;
  mesh::MeshLink& link = mesh::sharedLink();
  switch (index) {
    case RowNodes: {
      // The next session start fetches the full list.
      mesh::LinkState state;
      mesh::store::loadState(state);
      state.lastNodesTime = 0;
      mesh::store::saveState(state);
      link.shutdown(kShutdownTimeoutMs);
      link.startSession();
      break;
    }
    case RowCheck: {
      const uint8_t current = mesh::checkMinutes();
      constexpr size_t n = sizeof(mesh::kCheckChoices) / sizeof(mesh::kCheckChoices[0]);
      size_t i = 0;
      while (i < n && mesh::kCheckChoices[i] != current) ++i;
      mesh::setCheckMinutes(mesh::kCheckChoices[(i + 1) % n]);
      break;
    }
    case RowSleepCheck:
      mesh::setSleepCheck(!mesh::sleepCheck());
      break;
    case RowChatText:
      mesh::setChatTextSize(mesh::chatTextLarge() ? 1 : 2);
      break;
    case RowKeyboard:
      mesh::setQuickKeyboard(!mesh::quickKeyboard());
      break;
    case RowPair: {
      link.shutdown(kShutdownTimeoutMs);  // pairing needs the radio
      auto activity = makeUniqueNoThrow<MeshPairActivity>(renderer, mappedInput, link);
      if (activity) startActivityForResult(std::move(activity), [this](const ActivityResult&) { refreshText(); });
      return;
    }
    default:
      break;
  }
  refreshText();
  requestUpdate();
}

void MeshSettingsActivity::buildScreen(UiScreen& screen) {
  setListMargins(renderer, screen);
  fui::ListProps props;
  props.items = rows;
  props.count = static_cast<uint16_t>(RowCount);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  syncListViewport(screen, props);
  screen.list(props);
}

#endif  // CROSSPOINT_MESH
