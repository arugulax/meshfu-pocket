#if CROSSPOINT_MESH
// Mesh feature: built only for boards that set CROSSPOINT_MESH (x4pro).

#include "MeshListActivities.h"

#include <GfxRenderer.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#include "MappedInputManager.h"
#include "MeshChatActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {

void setListMargins(GfxRenderer& renderer, UiAppHost::UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  screen.setContentMarginFromScreen(fui::Insets{
      static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
      static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
      static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), static_cast<int16_t>(safe.x)});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
}

std::string formatAgo(uint32_t then) {
  const time_t now = time(nullptr);
  if (!then || now < static_cast<time_t>(then)) return "heard: unknown";
  const long s = static_cast<long>(now - then);
  char buf[32];
  if (s < 3600) {
    snprintf(buf, sizeof buf, "heard %ld min ago", s / 60);
  } else if (s < 86400) {
    snprintf(buf, sizeof buf, "heard %ld h ago", s / 3600);
  } else {
    snprintf(buf, sizeof buf, "heard %ld days ago", s / 86400);
  }
  return buf;
}

}  // namespace

// --- Quick replies ---------------------------------------------------------------

MeshQuickReplyActivity::MeshQuickReplyActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                               std::string title)
    : UiListActivity("MeshQuickReply", renderer, mappedInput), title(std::move(title)) {}

void MeshQuickReplyActivity::onEnter() {
  UiListActivity::onEnter();
  constexpr size_t kRecent = 5;
  std::vector<std::string> quick;
  if (!mesh::store::loadQuickReplies(quick)) LOG_ERR("MESH", "could not read quick replies");
  std::vector<std::string> recent;
  mesh::store::recentSentTexts(recent, kRecent + quick.size());

  RenderLock lock(*this);
  texts.clear();
  labels.clear();
  subtitles.clear();
  items.clear();
  const size_t n = 1 + quick.size() + kRecent;
  texts.reserve(n);
  labels.reserve(n);
  subtitles.reserve(n);
  items.reserve(n);

  texts.push_back("");
  labels.push_back("Type a message...");
  subtitles.push_back("Open the keyboard");
  for (auto& q : quick) {
    labels.push_back(q);
    subtitles.push_back("");
    texts.push_back(std::move(q));
  }
  size_t added = 0;
  for (auto& r : recent) {
    if (added >= kRecent) break;
    if (std::find(texts.begin(), texts.end(), r) != texts.end()) continue;  // already a quick reply
    labels.push_back(r);
    subtitles.push_back("Sent recently");
    texts.push_back(std::move(r));
    ++added;
  }
  // Pointers into the vectors above: filled only after they stop growing.
  for (size_t i = 0; i < texts.size(); ++i) {
    fui::ListItem item;
    item.label = labels[i].c_str();
    if (!subtitles[i].empty()) item.subtitle = subtitles[i].c_str();
    item.actionValue = static_cast<int16_t>(i);
    items.push_back(item);
  }
}

void MeshQuickReplyActivity::activateIndex(const int index) {
  app.clearTapFlash();
  nav.selected = index;
  mesh::sharedLink().touch();
  std::string text;
  {
    RenderLock lock(*this);
    if (index < 0 || static_cast<size_t>(index) >= texts.size()) return;
    text = texts[static_cast<size_t>(index)];
  }
  setResult(KeyboardResult{std::move(text)});
  finish();
}

void MeshQuickReplyActivity::buildScreen(UiScreen& screen) {
  setListMargins(renderer, screen);
  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  syncListViewport(screen, props);
  screen.list(props);
}

// --- Nodes -----------------------------------------------------------------------

MeshNodesActivity::MeshNodesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("MeshNodes", renderer, mappedInput) {}

void MeshNodesActivity::onEnter() {
  UiListActivity::onEnter();
  std::vector<mesh::StoredNode> nodes;
  mesh::store::loadNodes(nodes);
  std::sort(nodes.begin(), nodes.end(),
            [](const mesh::StoredNode& a, const mesh::StoredNode& b) { return a.lastHeard > b.lastHeard; });

  RenderLock lock(*this);
  nums.clear();
  names.clear();
  labels.clear();
  subtitles.clear();
  values.clear();
  items.clear();
  const size_t n = nodes.empty() ? 1 : nodes.size();
  nums.reserve(n);
  names.reserve(n);
  labels.reserve(n);
  subtitles.reserve(n);
  values.reserve(n);
  items.reserve(n);
  if (nodes.empty()) {
    nums.push_back(0);
    names.push_back("");
    labels.push_back("No nodes yet");
    subtitles.push_back("Open Mesh settings, then Refresh node list.");
    values.push_back("");
  }
  for (const auto& node : nodes) {
    char id[12];
    snprintf(id, sizeof id, "!%08lx", static_cast<unsigned long>(node.num));
    const std::string name = node.longName.empty() ? std::string(id) : node.longName;
    nums.push_back(node.num);
    names.push_back(name);
    labels.push_back(node.shortName.empty() ? name : name + " (" + node.shortName + ")");
    std::string sub = formatAgo(node.lastHeard);
    if (node.hopsAway >= 0) sub += node.hopsAway == 0 ? ", direct" : ", " + std::to_string(node.hopsAway) + " hops";
    subtitles.push_back(sub);
    char snr[16] = "";
    if (node.hopsAway == 0 && node.snr != 0) snprintf(snr, sizeof snr, "%.1f dB", static_cast<double>(node.snr));
    values.push_back(snr);
  }
  for (size_t i = 0; i < labels.size(); ++i) {
    fui::ListItem item;
    item.label = labels[i].c_str();
    item.subtitle = subtitles[i].c_str();
    if (!values[i].empty()) item.value = values[i].c_str();
    item.actionValue = static_cast<int16_t>(i);
    items.push_back(item);
  }
}

void MeshNodesActivity::activateIndex(const int index) {
  app.clearTapFlash();
  nav.selected = index;
  mesh::sharedLink().touch();
  uint32_t num = 0;
  std::string name;
  {
    RenderLock lock(*this);
    if (index < 0 || static_cast<size_t>(index) >= nums.size()) return;
    num = nums[static_cast<size_t>(index)];
    name = names[static_cast<size_t>(index)];
  }
  if (!num) return;
  mesh::ConversationKey key;
  key.direct = true;
  key.value = num;
  auto activity = makeUniqueNoThrow<MeshChatActivity>(renderer, mappedInput, key, name);
  if (activity) startActivityForResult(std::move(activity), [](const ActivityResult&) {});
}

void MeshNodesActivity::buildScreen(UiScreen& screen) {
  setListMargins(renderer, screen);
  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  syncListViewport(screen, props);
  screen.list(props);
}

// --- Pair ------------------------------------------------------------------------

MeshPairActivity::MeshPairActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, mesh::MeshLink& link)
    : UiListActivity("MeshPair", renderer, mappedInput), link(link) {}

void MeshPairActivity::onEnter() {
  UiListActivity::onEnter();
  link.startScan();
  rebuild();
}

void MeshPairActivity::onBackButton() {
  if (link.status().busy) {
    link.cancel();
    return;
  }
  finish();
}

void MeshPairActivity::rebuild() {
  const mesh::LinkStatus st = link.status();
  std::vector<mesh::ScanHit> found;
  if (!st.busy) {
    mesh::ScanHit hit;
    for (int i = 0; link.scanHit(i, hit); ++i) found.push_back(hit);
  }

  RenderLock lock(*this);
  hits = std::move(found);
  if (st.busy) {
    statusText = std::string(mesh::phaseLabel(st.phase)) + "...";
  } else if (st.phase == mesh::Phase::Failed) {
    statusText = std::string("Scan failed: ") + st.detail;
  } else {
    statusText = hits.empty() ? "No Meshtastic node found. Is Bluetooth on at the node?" : "Tap your node, then enter its PIN";
  }
  labels.clear();
  values.clear();
  items.clear();
  labels.reserve(hits.size() + 1);
  values.reserve(hits.size() + 1);
  items.reserve(hits.size() + 1);
  labels.push_back(st.busy ? "Scanning" : "Scan again");
  values.push_back("");
  for (const auto& h : hits) {
    labels.push_back(h.name);
    values.push_back(std::to_string(h.rssi) + " dBm");
  }
  for (size_t i = 0; i < labels.size(); ++i) {
    fui::ListItem item;
    item.label = labels[i].c_str();
    if (i == 0) item.subtitle = statusText.c_str();
    if (!values[i].empty()) item.value = values[i].c_str();
    item.actionValue = static_cast<int16_t>(i);
    items.push_back(item);
  }
}

void MeshPairActivity::loop() {
  const mesh::LinkStatus st = link.status();
  if (st.phase != lastPhase || st.busy != lastBusy) {
    lastPhase = st.phase;
    lastBusy = st.busy;
    rebuild();
    requestUpdate();
  }
  UiListActivity::loop();
}

void MeshPairActivity::activateIndex(const int index) {
  app.clearTapFlash();
  if (link.status().busy) return;
  if (index == 0) {
    link.startScan();
    return;
  }
  const size_t hitIndex = static_cast<size_t>(index - 1);
  if (hitIndex >= hits.size()) return;
  askPin(hits[hitIndex]);
}

void MeshPairActivity::buildScreen(UiScreen& screen) {
  setListMargins(renderer, screen);
  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  syncListViewport(screen, props);
  screen.list(props);
}

void MeshPairActivity::askPin(const mesh::ScanHit& hit) {
  const mesh::ScanHit chosen = hit;
  auto activity = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, "Node PIN (6 digits)", "", 6,
                                                           InputType::Text);
  if (!activity) return;
  startActivityForResult(std::move(activity), [this, chosen](const ActivityResult& result) {
    if (result.isCancelled) return;
    const auto& text = std::get<KeyboardResult>(result.data).text;
    bool digits = text.size() == 6;
    for (const char c : text) digits = digits && c >= '0' && c <= '9';
    if (!digits) {
      RenderLock lock(*this);
      statusText = "PIN must be 6 digits";
      if (!items.empty()) items[0].subtitle = statusText.c_str();
      return;
    }
    mesh::Peer peer;
    snprintf(peer.addr, sizeof peer.addr, "%s", chosen.addr);
    peer.addrType = chosen.addrType;
    snprintf(peer.name, sizeof peer.name, "%s", chosen.name);
    if (!mesh::store::savePeer(peer)) {
      RenderLock lock(*this);
      statusText = "Could not save to SD card";
      if (!items.empty()) items[0].subtitle = statusText.c_str();
      return;
    }
    const uint32_t pin = static_cast<uint32_t>(strtoul(text.c_str(), nullptr, 10));
    // The Mesh screen shows the pairing sync's progress.
    link.shutdown(5000);
    if (link.startSync(pin, true)) finish();
  });
}

#endif  // CROSSPOINT_MESH
