#if CROSSPOINT_MESH
// Mesh feature: built only for boards that set CROSSPOINT_MESH (x4pro).

#include "MeshStore.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace mesh {
namespace store {
namespace {

constexpr const char* kDir = "/.crosspoint/mesh";
constexpr const char* kPeerPath = "/.crosspoint/mesh/peer.txt";
constexpr const char* kStatePath = "/.crosspoint/mesh/state.txt";
constexpr const char* kMessagesPath = "/.crosspoint/mesh/messages.log";
constexpr const char* kOutboxPath = "/.crosspoint/mesh/outbox.log";
constexpr const char* kNodesPath = "/.crosspoint/mesh/nodes.tsv";
constexpr const char* kNodesTmpPath = "/.crosspoint/mesh/nodes.tmp";
constexpr const char* kChannelsPath = "/.crosspoint/mesh/channels.tsv";
constexpr const char* kReadPath = "/.crosspoint/mesh/read.tsv";
constexpr const char* kQuickPath = "/.crosspoint/mesh/quick_replies.txt";

// Written the first time quick replies are opened; the user can edit the file.
constexpr const char* kDefaultQuickReplies =
    "# MeshFu Pocket quick replies: one per line, shown in this order.\n"
    "# Lines starting with # are ignored.\n"
    "OK\n"
    "Yes\n"
    "No\n"
    "Copy that\n"
    "On my way\n"
    "Running late\n"
    "Where are you?\n"
    "I'm here\n"
    "All good\n"
    "Need help\n"
    "Call me when you can\n"
    "Thanks!\n";

std::mutex g_outboxMutex;
// Tail of the message log read for display: plenty for a few hundred messages.
#ifdef BOARD_HAS_PSRAM
constexpr size_t kTailBytes = 48 * 1024;
#else
// No PSRAM (X3/X4 on ESP32-C3): the tail is one contiguous internal-RAM block,
// read while Bluetooth holds its share. Keep it small.
constexpr size_t kTailBytes = 16 * 1024;
#endif
constexpr size_t kSmallFileCap = 4096;
constexpr size_t kNodesFileCap = 256 * 1024;

bool ensureDir() { return Storage.ensureDirectoryExists(kDir); }

std::string escape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (const char c : s) {
    if (c == '\\') {
      out += "\\\\";
    } else if (c == '\t') {
      out += "\\t";
    } else if (c == '\n') {
      out += "\\n";
    } else if (c == '\r') {
      out += "\\r";
    } else {
      out += c;
    }
  }
  return out;
}

std::string unescape(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\\' && i + 1 < s.size()) {
      const char n = s[++i];
      out += n == 't' ? '\t' : n == 'n' ? '\n' : n == 'r' ? '\r' : n;
    } else {
      out += s[i];
    }
  }
  return out;
}

// Splits one line at tabs into at most maxFields fields.
size_t splitTabs(const std::string& line, std::string* fields, size_t maxFields) {
  size_t count = 0;
  size_t start = 0;
  while (count < maxFields) {
    const size_t tab = (count + 1 == maxFields) ? std::string::npos : line.find('\t', start);
    fields[count++] = line.substr(start, tab == std::string::npos ? std::string::npos : tab - start);
    if (tab == std::string::npos) break;
    start = tab + 1;
  }
  return count;
}

uint32_t parseU32(const std::string& s, int base) { return static_cast<uint32_t>(strtoul(s.c_str(), nullptr, base)); }

// Calls fn(line) for each complete line in text.
template <typename Fn>
void forEachLine(const std::string& text, Fn fn) {
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) break;  // torn last line: ignore
    if (end > start) fn(text.substr(start, end - start));
    start = end + 1;
  }
}

bool appendLine(const char* path, const std::string& line) {
  if (!ensureDir()) return false;
  HalFile file = Storage.open(path, O_WRONLY | O_CREAT | O_APPEND);
  if (!file || !file.isOpen()) {
    LOG_ERR("MESH", "open for append failed: %s", path);
    return false;
  }
  const uint64_t before = file.fileSize64();
  if (file.write(reinterpret_cast<const uint8_t*>(line.data()), line.size()) != line.size()) {
    LOG_ERR("MESH", "short append: %s", path);
    file.truncate(before);
    file.flush();
    return false;
  }
  file.flush();
  return true;
}

}  // namespace

bool loadPeer(Peer& out) {
  out = Peer{};
  std::string text;
  if (!Storage.exists(kPeerPath) || !Storage.readFileToString("MESH", kPeerPath, kSmallFileCap, text)) return false;
  std::string f[3];
  std::string first;
  forEachLine(text, [&](const std::string& line) {
    if (first.empty()) first = line;
  });
  if (splitTabs(first, f, 3) < 2) return false;
  snprintf(out.addr, sizeof out.addr, "%s", f[0].c_str());
  out.addrType = static_cast<uint8_t>(parseU32(f[1], 10));
  snprintf(out.name, sizeof out.name, "%s", f[2].c_str());
  return out.valid();
}

bool savePeer(const Peer& peer) {
  if (!ensureDir()) return false;
  char line[96];
  snprintf(line, sizeof line, "%s\t%u\t%s\n", peer.addr, peer.addrType, peer.name);
  return Storage.writeFile(kPeerPath, String(line));
}

bool clearPeer() { return !Storage.exists(kPeerPath) || Storage.remove(kPeerPath); }

bool loadState(LinkState& out) {
  out = LinkState{};
  std::string text;
  if (!Storage.exists(kStatePath) || !Storage.readFileToString("MESH", kStatePath, kSmallFileCap, text)) return false;
  forEachLine(text, [&](const std::string& line) {
    std::string f[2];
    if (splitTabs(line, f, 2) != 2) return;
    if (f[0] == "my_node") out.myNodeNum = parseU32(f[1], 16);
    if (f[0] == "last_sync") out.lastSyncTime = parseU32(f[1], 10);
    if (f[0] == "last_nodes") out.lastNodesTime = parseU32(f[1], 10);
    if (f[0] == "unread_dm") out.unreadDirect = static_cast<uint16_t>(parseU32(f[1], 10));
    if (f[0] == "check_min") out.checkMinutes = static_cast<uint8_t>(parseU32(f[1], 10));
    if (f[0] == "sleep_check") out.sleepCheck = parseU32(f[1], 10) != 0;
    if (f[0] == "chat_text") out.chatText = static_cast<uint8_t>(parseU32(f[1], 10));
    if (f[0] == "keyboard") out.keyboard = static_cast<uint8_t>(parseU32(f[1], 10));
  });
  return true;
}

bool saveState(const LinkState& state) {
  if (!ensureDir()) return false;
  char text[240];
  snprintf(text, sizeof text,
           "my_node\t%08lx\nlast_sync\t%lu\nlast_nodes\t%lu\nunread_dm\t%u\ncheck_min\t%u\nsleep_check\t%u\n"
           "chat_text\t%u\nkeyboard\t%u\n",
           static_cast<unsigned long>(state.myNodeNum), static_cast<unsigned long>(state.lastSyncTime),
           static_cast<unsigned long>(state.lastNodesTime), static_cast<unsigned>(state.unreadDirect),
           static_cast<unsigned>(state.checkMinutes), state.sleepCheck ? 1U : 0U,
           static_cast<unsigned>(state.chatText), static_cast<unsigned>(state.keyboard));
  return Storage.writeFile(kStatePath, String(text));
}

bool loadQuickReplies(std::vector<std::string>& out) {
  out.clear();
  std::string text;
  if (!Storage.exists(kQuickPath)) {
    text = kDefaultQuickReplies;
    if (!ensureDir() || !Storage.writeFile(kQuickPath, String(kDefaultQuickReplies))) {
      LOG_ERR("MESH", "could not write default quick replies");
    }
  } else if (!Storage.readFileToString("MESH", kQuickPath, kSmallFileCap, text)) {
    return false;
  }
  if (!text.empty() && text.back() != '\n') text += '\n';  // hand-edited file without a final newline
  forEachLine(text, [&](const std::string& raw) {
    if (out.size() >= kMaxQuickReplies) return;
    size_t a = 0;
    size_t b = raw.size();
    while (a < b && (raw[a] == ' ' || raw[a] == '\t' || raw[a] == '\r')) ++a;
    while (b > a && (raw[b - 1] == ' ' || raw[b - 1] == '\t' || raw[b - 1] == '\r')) --b;
    if (a == b || raw[a] == '#') return;
    std::string line = raw.substr(a, b - a);
    if (line.size() > kMaxPayload) line.resize(kMaxPayload);
    out.push_back(std::move(line));
  });
  return true;
}

bool recentSentTexts(std::vector<std::string>& out, const size_t max) {
  out.clear();
  std::vector<StoredMessage> recent;
  if (!loadRecentMessages(recent, 60)) return false;
  for (auto it = recent.rbegin(); it != recent.rend() && out.size() < max; ++it) {
    if (it->dir == Direction::In || it->emoji || it->text.empty()) continue;
    if (std::find(out.begin(), out.end(), it->text) != out.end()) continue;
    out.push_back(it->text);
  }
  return true;
}

// Line: time \t from \t to \t channel \t dir \t id \t text
bool appendMessage(const StoredMessage& msg) {
  char head[80];
  snprintf(head, sizeof head, "%lu\t%08lx\t%08lx\t%u\t%c\t%08lx\t", static_cast<unsigned long>(msg.time),
           static_cast<unsigned long>(msg.from), static_cast<unsigned long>(msg.to), msg.channel,
           static_cast<char>(msg.dir), static_cast<unsigned long>(msg.id));
  std::string line(head);
  line += escape(msg.text);
  // Extra fields after the (escaped, tab-free) text; older lines have none.
  if (msg.replyId || msg.emoji) {
    char extra[24];
    snprintf(extra, sizeof extra, "\t%08lx\t%u", static_cast<unsigned long>(msg.replyId), msg.emoji ? 1U : 0U);
    line += extra;
  }
  line += '\n';
  return appendLine(kMessagesPath, line);
}

bool appendStatus(const uint32_t id, const Direction dir) {
  char line[48];
  snprintf(line, sizeof line, "0\t0\t0\t0\t%c\t%08lx\t\n", static_cast<char>(dir), static_cast<unsigned long>(id));
  return appendLine(kMessagesPath, line);
}

ConversationKey conversationOf(const StoredMessage& m, const uint32_t self) {
  ConversationKey key;
  if (m.to == 0xFFFFFFFFu) {
    key.value = m.channel;  // channel broadcast
    return key;
  }
  key.direct = true;
  // The other party: the sender of what we received, the addressee of what we sent.
  key.value = (m.dir == Direction::In && m.from != self) ? m.from : m.to;
  return key;
}

bool loadRecentMessages(std::vector<StoredMessage>& out, size_t max) {
  out.clear();
  if (!Storage.exists(kMessagesPath)) return true;
  HalFile file;
  if (!Storage.openFileForRead("MESH", kMessagesPath, file)) return false;
  const uint64_t size = file.fileSize64();
  const uint64_t start = size > kTailBytes ? size - kTailBytes : 0;
  if (start && !file.seek64(start)) return false;
  std::string text;
  text.resize(static_cast<size_t>(size - start));
  const int got = file.read(&text[0], text.size());
  if (got < 0) return false;
  text.resize(static_cast<size_t>(got));
  if (start) {
    // Drop the partial first line.
    const size_t nl = text.find('\n');
    text.erase(0, nl == std::string::npos ? text.size() : nl + 1);
  }
  forEachLine(text, [&](const std::string& line) {
    std::string f[7];
    if (splitTabs(line, f, 7) != 7) return;
    StoredMessage m;
    m.time = parseU32(f[0], 10);
    m.from = parseU32(f[1], 16);
    m.to = parseU32(f[2], 16);
    m.channel = static_cast<uint8_t>(parseU32(f[3], 10));
    m.dir = f[4].empty() ? Direction::In : static_cast<Direction>(f[4][0]);
    m.id = parseU32(f[5], 16);
    if (m.dir == Direction::Sent || m.dir == Direction::Delivered || m.dir == Direction::NotDelivered) {
      // Status line: newest wins, but never go back from Delivered to Sent.
      for (auto it = out.rbegin(); it != out.rend(); ++it) {
        if (it->id != m.id || it->dir != Direction::Out) continue;
        if (m.dir == Direction::Sent) {
          if (it->state == SendState::Queued || it->state == SendState::None) it->state = SendState::Sent;
        } else {
          it->state = m.dir == Direction::Delivered ? SendState::Delivered : SendState::NotDelivered;
        }
        break;
      }
      return;
    }
    const size_t tab = f[6].find('\t');
    m.text = unescape(f[6].substr(0, tab));
    if (tab != std::string::npos) {
      std::string x[2];
      splitTabs(f[6].substr(tab + 1), x, 2);
      m.replyId = parseU32(x[0], 16);
      m.emoji = x[1] == "1";
    }
    if (m.dir == Direction::Out) m.state = SendState::Queued;
    out.push_back(std::move(m));
  });
  if (out.size() > max) out.erase(out.begin(), out.begin() + static_cast<long>(out.size() - max));
  return true;
}

namespace {
// Line: id \t to \t channel \t reply \t text. A line with no tab is the old
// format (text only, primary channel broadcast).
std::string outboxLine(const OutboxItem& item) {
  char head[48];
  snprintf(head, sizeof head, "%08lx\t%08lx\t%u\t%08lx\t", static_cast<unsigned long>(item.id),
           static_cast<unsigned long>(item.to), static_cast<unsigned>(item.channel),
           static_cast<unsigned long>(item.replyId));
  return std::string(head) + escape(item.text) + "\n";
}

bool readOutbox(std::vector<OutboxItem>& out) {
  out.clear();
  std::string text;
  if (!Storage.exists(kOutboxPath)) return true;
  if (!Storage.readFileToString("MESH", kOutboxPath, kSmallFileCap * 4, text)) return false;
  forEachLine(text, [&](const std::string& line) {
    OutboxItem item;
    if (line.find('\t') == std::string::npos) {
      item.text = unescape(line);
    } else {
      std::string f[5];
      if (splitTabs(line, f, 5) != 5) return;
      item.id = parseU32(f[0], 16);
      item.to = parseU32(f[1], 16);
      item.channel = static_cast<uint8_t>(parseU32(f[2], 10));
      item.replyId = parseU32(f[3], 16);
      item.text = unescape(f[4]);
    }
    if (!item.text.empty()) out.push_back(std::move(item));
  });
  return true;
}
}  // namespace

bool appendOutbox(const OutboxItem& item) {
  std::lock_guard<std::mutex> lock(g_outboxMutex);
  return appendLine(kOutboxPath, outboxLine(item));
}

bool takeOutbox(std::vector<OutboxItem>& out) {
  std::lock_guard<std::mutex> lock(g_outboxMutex);
  if (!readOutbox(out)) return false;
  return !Storage.exists(kOutboxPath) || Storage.remove(kOutboxPath);
}

bool returnOutbox(const std::vector<OutboxItem>& items) {
  if (items.empty()) return true;
  std::lock_guard<std::mutex> lock(g_outboxMutex);
  std::vector<OutboxItem> newer;
  readOutbox(newer);  // queued since the take: keep them after the returned ones
  std::string text;
  for (const auto& item : items) text += outboxLine(item);
  for (const auto& item : newer) text += outboxLine(item);
  if (!ensureDir()) return false;
  return Storage.writeFile(kOutboxPath, String(text.c_str()));
}

bool clearOutbox() {
  std::lock_guard<std::mutex> lock(g_outboxMutex);
  return !Storage.exists(kOutboxPath) || Storage.remove(kOutboxPath);
}

// Line: index \t role \t name
bool saveChannels(const std::vector<StoredChannel>& channels) {
  if (!ensureDir()) return false;
  std::string text;
  for (const auto& c : channels) {
    text += std::to_string(c.index) + "\t" + std::to_string(c.role) + "\t" + escape(c.name) + "\n";
  }
  return Storage.writeFile(kChannelsPath, String(text.c_str()));
}

bool loadChannels(std::vector<StoredChannel>& out) {
  out.clear();
  std::string text;
  if (!Storage.exists(kChannelsPath)) return true;
  if (!Storage.readFileToString("MESH", kChannelsPath, kSmallFileCap, text)) return false;
  forEachLine(text, [&](const std::string& line) {
    std::string f[3];
    if (splitTabs(line, f, 3) != 3) return;
    StoredChannel c;
    c.index = static_cast<uint8_t>(parseU32(f[0], 10));
    c.role = static_cast<uint8_t>(parseU32(f[1], 10));
    c.name = unescape(f[2]);
    out.push_back(std::move(c));
  });
  return true;
}

namespace {
// Line: kind \t value(hex) \t time. kind c = channel, d = direct.
std::string readKey(const ConversationKey& key) {
  char buf[16];
  snprintf(buf, sizeof buf, "%c\t%08lx", key.direct ? 'd' : 'c', static_cast<unsigned long>(key.value));
  return buf;
}
}  // namespace

uint32_t readMark(const ConversationKey& key) {
  std::string text;
  if (!Storage.exists(kReadPath) || !Storage.readFileToString("MESH", kReadPath, kSmallFileCap * 4, text)) return 0;
  const std::string want = readKey(key);
  uint32_t mark = 0;
  forEachLine(text, [&](const std::string& line) {
    if (line.compare(0, want.size(), want) == 0 && line.size() > want.size() + 1) {
      mark = parseU32(line.substr(want.size() + 1), 10);
    }
  });
  return mark;
}

bool setReadMark(const ConversationKey& key, const uint32_t time) {
  std::string text;
  if (Storage.exists(kReadPath)) Storage.readFileToString("MESH", kReadPath, kSmallFileCap * 4, text);
  const std::string want = readKey(key);
  std::string out;
  forEachLine(text, [&](const std::string& line) {
    if (line.compare(0, want.size(), want) != 0) out += line + "\n";
  });
  out += want + "\t" + std::to_string(time) + "\n";
  if (!ensureDir()) return false;
  return Storage.writeFile(kReadPath, String(out.c_str()));
}

// Line: num \t lastHeard \t snr*100 \t hops \t short \t long
bool saveNodes(const std::vector<StoredNode>& nodes) {
  if (!ensureDir()) return false;
  {
    HalFile file = Storage.open(kNodesTmpPath, O_WRONLY | O_CREAT | O_TRUNC);
    if (!file || !file.isOpen()) return false;
    for (const auto& n : nodes) {
      char head[64];
      snprintf(head, sizeof head, "%08lx\t%lu\t%ld\t%d\t", static_cast<unsigned long>(n.num),
               static_cast<unsigned long>(n.lastHeard), static_cast<long>(n.snr * 100.0f), n.hopsAway);
      std::string line(head);
      line += escape(n.shortName);
      line += '\t';
      line += escape(n.longName);
      line += '\n';
      if (file.write(reinterpret_cast<const uint8_t*>(line.data()), line.size()) != line.size()) return false;
    }
    file.flush();
  }
  return Storage.replaceFile(kNodesTmpPath, kNodesPath);
}

bool loadNodes(std::vector<StoredNode>& out) {
  out.clear();
  std::string text;
  if (!Storage.exists(kNodesPath)) return true;
  if (!Storage.readFileToString("MESH", kNodesPath, kNodesFileCap, text)) return false;
  forEachLine(text, [&](const std::string& line) {
    std::string f[6];
    if (splitTabs(line, f, 6) != 6) return;
    StoredNode n;
    n.num = parseU32(f[0], 16);
    n.lastHeard = parseU32(f[1], 10);
    n.snr = static_cast<float>(strtol(f[2].c_str(), nullptr, 10)) / 100.0f;
    n.hopsAway = static_cast<int8_t>(strtol(f[3].c_str(), nullptr, 10));
    n.shortName = unescape(f[4]);
    n.longName = unescape(f[5]);
    out.push_back(std::move(n));
  });
  return true;
}

std::string nodeLabel(const std::vector<StoredNode>& nodes, uint32_t num) {
  for (const auto& n : nodes) {
    if (n.num == num && !n.shortName.empty()) return n.shortName;
  }
  char buf[12];
  snprintf(buf, sizeof buf, "!%08lx", static_cast<unsigned long>(num));
  return buf;
}

}  // namespace store
}  // namespace mesh

#endif  // CROSSPOINT_MESH
