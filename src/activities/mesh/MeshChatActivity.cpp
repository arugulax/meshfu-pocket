#if CROSSPOINT_MESH
// Mesh feature: built only for boards that set CROSSPOINT_MESH (x4pro).

#include "MeshChatActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <esp_heap_caps.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <utility>

#include "MappedInputManager.h"
#include "MeshListActivities.h"
#include "MeshQuickKeyboardActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
// Newest messages read from the log tail (small strings live in internal RAM).
#ifdef BOARD_HAS_PSRAM
constexpr size_t kMaxLoaded = 200;
#else
constexpr size_t kMaxLoaded = 60;  // ESP32-C3: no PSRAM
#endif
constexpr int kPad = 10;              // inside a bubble
constexpr int kGap = 12;              // between bubbles
constexpr int kRadius = 12;
constexpr int kMaxLines = 14;         // a longer message is cut with an ellipsis
constexpr int kBarHeight = 56;
constexpr int kBannerHeight = 46;
constexpr int kQuoteBar = 4;

std::string clockText(uint32_t t) {
  if (!t) return "";
  const time_t when = static_cast<time_t>(t);
  const time_t now = time(nullptr);
  struct tm tw;
  struct tm tn;
  localtime_r(&when, &tw);
  localtime_r(&now, &tn);
  char buf[24];
  if (tw.tm_year == tn.tm_year && tw.tm_yday == tn.tm_yday) {
    strftime(buf, sizeof buf, "%H:%M", &tw);
  } else {
    strftime(buf, sizeof buf, "%b %d %H:%M", &tw);
  }
  return buf;
}

const char* stateText(mesh::SendState s) {
  switch (s) {
    case mesh::SendState::Queued:
      return "queued";
    case mesh::SendState::Sent:
      return "sent";
    case mesh::SendState::Delivered:
      return "delivered";
    case mesh::SendState::NotDelivered:
      return "not delivered";
    default:
      return "";
  }
}

bool inside(const int x, const int y, const int rx, const int ry, const int rw, const int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}
}  // namespace

MeshChatActivity::MeshChatActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                   const mesh::ConversationKey key, std::string title)
    : Activity("MeshChat", renderer, mappedInput), key(key), title(std::move(title)) {}

void MeshChatActivity::onEnter() {
  Activity::onEnter();
  {
    const bool large = mesh::chatTextLarge();
    RenderLock lock(*this);
    textFont = large ? UI_12_FONT_ID : UI_10_FONT_ID;
    metaFont = large ? UI_10_FONT_ID : SMALL_FONT_ID;
  }
  std::vector<mesh::StoredNode> loadedNodes;
  mesh::store::loadNodes(loadedNodes);
  {
    RenderLock lock(*this);
    nodes = std::move(loadedNodes);
  }
  reload();
  mesh::sharedLink().touch();
  requestUpdate();
}

void MeshChatActivity::reload() {
  mesh::LinkState state;
  mesh::store::loadState(state);
  std::vector<mesh::StoredMessage> all;
  mesh::store::loadRecentMessages(all, kMaxLoaded);
  std::vector<mesh::StoredMessage> mine;
  for (auto& m : all) {
    if (mesh::store::conversationOf(m, state.myNodeNum) == key) mine.push_back(std::move(m));
  }
  uint32_t newest = 0;
  for (const auto& m : mine) newest = std::max(newest, m.time);

  const mesh::LinkStatus st = mesh::sharedLink().status();
  std::string status;
  if (st.phase == mesh::Phase::Live) {
    status = "Connected";
  } else if (st.busy) {
    status = mesh::phaseLabel(st.phase);
  } else {
    status = "Offline";
  }

  {
    RenderLock lock(*this);
    // Keep the view still when messages arrive while scrolled up.
    if (scroll > 0 && mine.size() > messages.size()) scroll += mine.size() - messages.size();
    messages = std::move(mine);
    if (scroll >= messages.size()) scroll = messages.empty() ? 0 : messages.size() - 1;
    selfNum = state.myNodeNum;
    statusText = std::move(status);
    if (replyId && !findById(replyId)) replyId = 0;
  }
  LOG_DBG("MESH", "chat reload: %u msgs, internal free %u largest %u, psram free %u",
          static_cast<unsigned>(messages.size()), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
          static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
          static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
  if (newest > markedTime) {
    markedTime = newest;
    mesh::store::setReadMark(key, newest);
  }
}

std::string MeshChatActivity::nameOf(const uint32_t num) const {
  for (const auto& n : nodes) {
    if (n.num != num) continue;
    if (!n.longName.empty()) return n.longName;
    if (!n.shortName.empty()) return n.shortName;
  }
  char buf[12];
  snprintf(buf, sizeof buf, "!%08lx", static_cast<unsigned long>(num));
  return buf;
}

const mesh::StoredMessage* MeshChatActivity::findById(const uint32_t id) const {
  if (!id) return nullptr;
  for (auto it = messages.rbegin(); it != messages.rend(); ++it) {
    if (it->id == id && !it->emoji) return &*it;
  }
  return nullptr;
}

std::string MeshChatActivity::reactionsFor(const uint32_t id) const {
  if (!id) return "";
  std::string out;
  int count = 0;
  for (const auto& m : messages) {
    if (!m.emoji || m.replyId != id) continue;
    if (count++ < 3) {
      if (!out.empty()) out += ", ";
      out += m.dir == mesh::Direction::In ? nameOf(m.from) : "you";
    }
  }
  if (!count) return "";
  if (count > 3) out += " +" + std::to_string(count - 3);
  return "Reacted: " + out;
}

void MeshChatActivity::layoutRegions() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  bodyTop = metrics.topPadding + metrics.headerHeight + 4;
  barBottom = safe.y + safe.height - 4;
  barTop = barBottom - kBarHeight;
  bannerTop = barTop - (replyId ? kBannerHeight : 0);
  bodyBottom = bannerTop - 8;
}

// Draws one message with its bottom edge at `bottom`; returns its top, or a
// value below bodyTop when it did not fit (nothing drawn then).
int MeshChatActivity::drawBubble(const mesh::StoredMessage& m, const size_t index, const int bottom,
                                 const int top) {
  const int screenW = renderer.getScreenWidth();
  const bool mineMsg = m.dir != mesh::Direction::In;
  const int maxW = screenW * 3 / 4;
  const int textW = maxW - 2 * kPad;
  const int lineH = renderer.getLineHeight(textFont);
  const int metaH = renderer.getLineHeight(metaFont);

  const std::vector<std::string> lines = renderer.wrappedText(textFont, m.text.c_str(), textW, kMaxLines);
  int contentW = 0;
  for (const auto& l : lines) contentW = std::max(contentW, renderer.getTextWidth(textFont, l.c_str()));

  // Sender (channels only, incoming), reply quote, meta line, reactions.
  std::string sender;
  if (!mineMsg && !key.direct) sender = nameOf(m.from);
  std::string quote;
  if (m.replyId) {
    const mesh::StoredMessage* q = findById(m.replyId);
    const std::string who = q ? (q->dir == mesh::Direction::In ? nameOf(q->from) : "You") : "Earlier message";
    quote = who + ": " + (q ? q->text : std::string("not loaded"));
    quote = renderer.truncatedText(metaFont, quote.c_str(), textW - kQuoteBar - 6);
  }
  std::string meta = clockText(m.time);
  if (mineMsg) {
    const char* s = stateText(m.state);
    if (*s) meta += meta.empty() ? s : std::string("  ") + s;
  }
  const std::string reactions = reactionsFor(m.id);

  if (!sender.empty()) contentW = std::max(contentW, renderer.getTextWidth(metaFont, sender.c_str(), EpdFontFamily::BOLD));
  if (!quote.empty()) contentW = std::max(contentW, renderer.getTextWidth(metaFont, quote.c_str()) + kQuoteBar + 6);
  contentW = std::max(contentW, renderer.getTextWidth(metaFont, meta.c_str()));
  if (!reactions.empty()) contentW = std::max(contentW, renderer.getTextWidth(metaFont, reactions.c_str()));
  contentW = std::min(contentW, textW);

  int h = kPad + static_cast<int>(lines.size()) * lineH + metaH + kPad;
  if (!sender.empty()) h += metaH + 2;
  if (!quote.empty()) h += metaH + 6;
  if (!reactions.empty()) h += metaH;
  const int w = contentW + 2 * kPad;
  const int y = bottom - h;
  if (y < top) return y;
  const int x = mineMsg ? screenW - kPad - 10 - w : kPad + 10;

  // Ours: dark bubble, white text. Theirs: outlined bubble.
  const bool white = mineMsg;
  if (mineMsg) {
    renderer.fillRoundedRect(x, y, w, h, kRadius, Color::Black);
  } else {
    renderer.drawRoundedRect(x, y, w, h, 2, kRadius, true);
  }
  int cy = y + kPad;
  const int cx = x + kPad;
  if (!sender.empty()) {
    renderer.drawText(metaFont, cx, cy, sender.c_str(), !white, EpdFontFamily::BOLD);
    cy += metaH + 2;
  }
  if (!quote.empty()) {
    renderer.fillRect(cx, cy + 1, kQuoteBar, metaH - 2, !white);
    renderer.drawText(metaFont, cx + kQuoteBar + 6, cy, quote.c_str(), !white);
    cy += metaH + 6;
  }
  for (const auto& l : lines) {
    renderer.drawText(textFont, cx, cy, l.c_str(), !white);
    cy += lineH;
  }
  if (!reactions.empty()) {
    renderer.drawText(metaFont, cx, cy, reactions.c_str(), !white);
    cy += metaH;
  }
  const int metaW = renderer.getTextWidth(metaFont, meta.c_str());
  renderer.drawText(metaFont, x + w - kPad - metaW, cy, meta.c_str(), !white);

  // The message being answered gets a second outline; the button selection a
  // heavier one.
  if (selectedId && m.id == selectedId) {
    renderer.drawRoundedRect(x - 5, y - 5, w + 10, h + 10, 3, kRadius + 5, true);
  } else if (replyId && m.id == replyId) {
    renderer.drawRoundedRect(x - 4, y - 4, w + 8, h + 8, 2, kRadius + 4, true);
  }

  Bubble b;
  b.x = x;
  b.y = y;
  b.w = w;
  b.h = h;
  b.index = index;
  bubbles.push_back(b);
  return y;
}

void MeshChatActivity::render(RenderLock&&) {
  renderer.clearScreen();
  layoutRegions();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int screenW = renderer.getScreenWidth();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, screenW, metrics.headerHeight}, title.c_str(),
                 statusText.c_str());

  // Messages, newest at the bottom, skipping `scroll` of the newest.
  bubbles.clear();
  int bottom = bodyBottom;
  size_t shown = 0;
  size_t drawable = 0;
  for (const auto& m : messages) drawable += m.emoji ? 0 : 1;
  if (drawable == 0) {
    renderer.drawCenteredText(metaFont, (bodyTop + bodyBottom) / 2,
                              key.direct ? "No messages yet. Say hello below." : "No messages on this channel yet.");
  }
  size_t skipped = 0;
  for (size_t i = messages.size(); i-- > 0;) {
    const auto& m = messages[i];
    if (m.emoji) continue;  // drawn under the message they react to
    if (skipped < scroll) {
      ++skipped;
      continue;
    }
    const int top = drawBubble(m, i, bottom, bodyTop);
    if (top < bodyTop) break;
    bottom = top - kGap;
    ++shown;
  }
  lastShownCount = shown;
  if (scroll > 0) {
    const char* more = mappedInput.hasTouch() ? "Newer messages below: swipe up" : "Newer messages below: press Newer";
    const int w = renderer.getTextWidth(metaFont, more) + 20;
    const int hh = renderer.getLineHeight(metaFont) + 8;
    const int x = (screenW - w) / 2;
    renderer.fillRoundedRect(x, bodyBottom - hh, w, hh, hh / 2, Color::White);
    renderer.drawRoundedRect(x, bodyBottom - hh, w, hh, 1, hh / 2, true);
    renderer.drawText(metaFont, x + 10, bodyBottom - hh + 4, more);
  }

  // Reply banner.
  if (replyId) {
    const mesh::StoredMessage* q = findById(replyId);
    std::string who = q ? (q->dir == mesh::Direction::In ? nameOf(q->from) : "yourself") : "message";
    std::string line = "Replying to " + who + ": " + (q ? q->text : std::string());
    renderer.drawLine(0, bannerTop, screenW - 1, bannerTop, 1, true);
    renderer.fillRect(kPad + 4, bannerTop + 8, kQuoteBar, kBannerHeight - 16, true);
    line = renderer.truncatedText(metaFont, line.c_str(), screenW - 2 * kPad - 70);
    renderer.drawText(metaFont, kPad + 16, bannerTop + (kBannerHeight - renderer.getLineHeight(metaFont)) / 2,
                      line.c_str());
    // Cancel button.
    const int bx = screenW - kPad - 44;
    renderer.drawRoundedRect(bx, bannerTop + 5, 40, kBannerHeight - 10, 1, 8, true);
    renderer.drawLine(bx + 13, bannerTop + 14, bx + 27, bannerTop + kBannerHeight - 14, 2, true);
    renderer.drawLine(bx + 27, bannerTop + 14, bx + 13, bannerTop + kBannerHeight - 14, 2, true);
  }

  // Message bar.
  renderer.drawLine(0, barTop, screenW - 1, barTop, 1, true);
  const int fieldX = kPad;
  const int fieldW = screenW - 2 * kPad - 90;
  renderer.drawRoundedRect(fieldX, barTop + 8, fieldW, kBarHeight - 16, 2, (kBarHeight - 16) / 2, true);
  const char* hint = replyId ? "Write a reply..." : "Write a message...";
  renderer.drawText(textFont, fieldX + 16, barTop + (kBarHeight - renderer.getLineHeight(textFont)) / 2, hint);
  const int sendX = fieldX + fieldW + 10;
  renderer.fillRoundedRect(sendX, barTop + 8, 80, kBarHeight - 16, (kBarHeight - 16) / 2, Color::Black);
  const int sendW = renderer.getTextWidth(textFont, "Send", EpdFontFamily::BOLD);
  renderer.drawText(textFont, sendX + (80 - sendW) / 2, barTop + (kBarHeight - renderer.getLineHeight(textFont)) / 2,
                    "Send", false, EpdFontFamily::BOLD);

  const bool buttonsOnly = !mappedInput.hasTouch();
  const char* backLabel = buttonsOnly && (selectedId || replyId) ? "Clear" : tr(STR_BACK);
  const char* confirmLabel = buttonsOnly && selectedId ? "Reply" : "Write";
  const auto labels = mappedInput.mapLabels(backLabel, confirmLabel, "Older", "Newer");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}

void MeshChatActivity::compose() {
  std::string prompt;
  uint32_t answering = 0;
  {
    RenderLock lock(*this);
    if (selectedId) {
      replyId = selectedId;  // Confirm on a selected message answers it
      selectedId = 0;
    }
    answering = replyId;
    const mesh::StoredMessage* q = findById(replyId);
    prompt = q ? "Reply to " + (q->dir == mesh::Direction::In ? nameOf(q->from) : std::string("yourself"))
               : "Message " + title;
  }
  // Readers without touch: quick replies first, the keyboard one row away.
  if (!mappedInput.hasTouch()) {
    auto quick = makeUniqueNoThrow<MeshQuickReplyActivity>(renderer, mappedInput, prompt);
    if (quick) {
      startActivityForResult(std::move(quick), [this, prompt, answering](const ActivityResult& result) {
        mesh::sharedLink().touch();
        if (result.isCancelled || !std::holds_alternative<KeyboardResult>(result.data)) return;  // Back
        const std::string& text = std::get<KeyboardResult>(result.data).text;
        if (text.empty()) {
          openKeyboard(prompt, answering);
        } else {
          sendText(text, answering);
        }
      });
      return;
    }
  }
  openKeyboard(prompt, answering);
}

void MeshChatActivity::openKeyboard(const std::string& prompt, const uint32_t answering) {
  std::unique_ptr<Activity> activity;
  if (!mappedInput.hasTouch() && mesh::quickKeyboard()) {
    activity = makeUniqueNoThrow<MeshQuickKeyboardActivity>(renderer, mappedInput, prompt, mesh::kMaxPayload);
  } else {
    activity = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, prompt, "", mesh::kMaxPayload,
                                                        InputType::Text);
  }
  if (!activity) return;
  startActivityForResult(std::move(activity), [this, answering](const ActivityResult& result) {
    mesh::sharedLink().touch();
    if (result.isCancelled || !std::holds_alternative<KeyboardResult>(result.data)) return;
    const auto& text = std::get<KeyboardResult>(result.data).text;
    if (text.empty()) return;
    sendText(text, answering);
  });
}

void MeshChatActivity::sendText(const std::string& text, const uint32_t answering) {
  const uint32_t to = key.direct ? key.value : mesh::kBroadcast;
  const uint8_t channel = key.direct ? 0 : static_cast<uint8_t>(key.value);
  if (!mesh::queueText(to, channel, answering, text)) {
    LOG_ERR("MESH", "could not queue message");
    return;
  }
  {
    RenderLock lock(*this);
    replyId = 0;
    scroll = 0;
  }
  // Not connected: connect so it goes out now.
  if (!mesh::sharedLink().status().busy) mesh::sharedLink().startSession();
  reload();
  requestUpdate();
}

void MeshChatActivity::loop() {
  mesh::MeshLink& link = mesh::sharedLink();

  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    bool cleared = false;
    if (!mappedInput.hasTouch()) {
      RenderLock lock(*this);
      if (selectedId || replyId) {
        selectedId = 0;
        replyId = 0;
        cleared = true;
      }
    }
    if (cleared) {
      requestUpdate();
      return;
    }
    finish();
    return;
  }

  bool touched = false;
  bool redraw = false;
  int tx = 0;
  int ty = 0;
  if (mappedInput.wasScreenTapped(tx, ty)) {
    touched = true;
    bool openKeyboard = false;
    {
      RenderLock lock(*this);
      const int screenW = renderer.getScreenWidth();
      if (ty >= barTop && ty < barBottom) {
        openKeyboard = true;
      } else if (replyId && ty >= bannerTop && ty < barTop) {
        if (tx >= screenW - kPad - 60) {
          replyId = 0;  // cancel the reply
          redraw = true;
        }
      } else {
        for (const auto& b : bubbles) {
          if (!inside(tx, ty, b.x, b.y, b.w, b.h) || b.index >= messages.size()) continue;
          const uint32_t id = messages[b.index].id;
          if (id) {
            replyId = replyId == id ? 0 : id;  // tap again to cancel
            redraw = true;
          }
          break;
        }
      }
    }
    if (openKeyboard) {
      compose();
      return;
    }
  }

  // Readers without touch: Up/Down move the selection.
  const bool buttonsOnly = !mappedInput.hasTouch();
  if (buttonsOnly && handleButtonSelection()) {
    touched = true;
    redraw = true;
  }

  // Scrolling: swipe down or "Older" shows older messages. With touch, Up/Down
  // page too; without touch they select (above).
  const auto swipe = mappedInput.wasSwipe();
  const bool older = swipe == MappedInputManager::SwipeDir::Down ||
                     (!buttonsOnly && mappedInput.wasPressed(MappedInputManager::Button::Up)) ||
                     mappedInput.wasPressed(MappedInputManager::Button::Left);
  const bool newer = swipe == MappedInputManager::SwipeDir::Up ||
                     (!buttonsOnly && mappedInput.wasPressed(MappedInputManager::Button::Down)) ||
                     mappedInput.wasPressed(MappedInputManager::Button::Right);
  if (older || newer) {
    touched = true;
    RenderLock lock(*this);
    size_t drawable = 0;
    for (const auto& m : messages) drawable += m.emoji ? 0 : 1;
    const size_t step = std::max<size_t>(1, lastShownCount > 1 ? lastShownCount - 1 : 1);
    if (older && scroll + 1 < drawable) {
      scroll = std::min(drawable - 1, scroll + step);
      selectedId = 0;  // the selection may now be off screen
      redraw = true;
    } else if (newer && scroll > 0) {
      scroll = scroll > step ? scroll - step : 0;
      selectedId = 0;
      redraw = true;
    }
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    link.touch();
    compose();
    return;
  }

  if (touched) {
    link.touch();
    // The session closed while idle: any touch connects again.
    if (!link.status().busy) link.startSession();
  }

  const mesh::LinkStatus st = link.status();
  const uint32_t version = mesh::messagesVersion();
  if (version != seenVersion || st.phase != seenPhase || st.busy != seenBusy) {
    seenVersion = version;
    seenPhase = st.phase;
    seenBusy = st.busy;
    reload();
    redraw = true;
  }
  if (redraw) requestUpdate();
}

void MeshChatActivity::collectDrawable(std::vector<size_t>& out) const {
  out.clear();
  for (size_t i = messages.size(); i-- > 0;) {
    if (!messages[i].emoji) out.push_back(i);
  }
}

// Up selects the next older message, Down the next newer one; Down past the
// newest clears the selection. The view scrolls to keep the selection shown.
bool MeshChatActivity::handleButtonSelection() {
  const bool up = mappedInput.wasPressed(MappedInputManager::Button::Up);
  const bool down = mappedInput.wasPressed(MappedInputManager::Button::Down);
  if (!up && !down) return false;
  RenderLock lock(*this);
  std::vector<size_t> drawable;
  collectDrawable(drawable);
  if (drawable.empty()) return false;
  // Position of the current selection, counted from the newest (0).
  size_t pos = drawable.size();
  for (size_t p = 0; p < drawable.size(); ++p) {
    if (selectedId && messages[drawable[p]].id == selectedId) pos = p;
  }
  if (pos == drawable.size()) {
    // Nothing selected: Up starts at the newest message in view.
    if (!up) return false;
    pos = std::min(scroll, drawable.size() - 1);
  } else if (up) {
    if (pos + 1 >= drawable.size()) return false;  // already the oldest loaded
    ++pos;
  } else {
    if (pos == 0) {
      selectedId = 0;
      return true;
    }
    --pos;
  }
  selectedId = messages[drawable[pos]].id;  // legacy messages without an id cannot be selected
  // Keep it on screen: the view shows `lastShownCount` messages from `scroll`.
  const size_t shown = std::max<size_t>(1, lastShownCount);
  if (pos < scroll) {
    scroll = pos;
  } else if (pos >= scroll + shown) {
    scroll = pos + 1 - shown;
  }
  return true;
}

#endif  // CROSSPOINT_MESH
