#pragma once

// SD-card storage for the Mesh screen. Plain text, one record per line, so the
// files stay readable and a torn write loses at most one line.
//
//   /.crosspoint/mesh/peer.txt      paired node: address, address type, name
//   /.crosspoint/mesh/state.txt     own node number, last sync time
//   /.crosspoint/mesh/messages.log  every text message, oldest first (append-only)
//   /.crosspoint/mesh/outbox.log    messages typed but not yet handed to the node
//   /.crosspoint/mesh/nodes.tsv     node list from the last sync (rewritten)
//   /.crosspoint/mesh/quick_replies.txt  quick replies, one per line (user-editable)

#include <cstdint>
#include <string>
#include <vector>

#include "MeshProto.h"

namespace mesh {

struct Peer {
  char addr[18] = {};
  uint8_t addrType = 0;
  char name[33] = {};
  bool valid() const { return addr[0] != '\0'; }
};

struct LinkState {
  uint32_t myNodeNum = 0;
  uint32_t lastSyncTime = 0;  // unix seconds, 0 = never
  uint32_t lastNodesTime = 0;  // unix seconds of the last full node list, 0 = never
  uint16_t unreadDirect = 0;  // direct messages to us not yet seen on the Messages screen
  uint8_t checkMinutes = 5;   // background check interval; 0 = off
  bool sleepCheck = false;    // also wake from sleep at that interval to check
  uint8_t keyboard = 0;       // button-only typing: 0 = QWERTY grid, 1 = quick keyboard
  uint8_t chatText = 0;       // chat text size: 0 = device default, 1 = normal, 2 = large
};

// Message lines are In/Out. Status lines (Sent/Delivered/NotDelivered) carry
// only the id of an earlier Out message and update it when the log is read.
enum class Direction : char {
  In = 'I',
  Out = 'O',
  Failed = 'F',
  Sent = 'S',          // handed to the node
  Delivered = 'A',     // the mesh acknowledged it
  NotDelivered = 'X',  // the mesh reported an error
};

enum class SendState : uint8_t { None, Queued, Sent, Delivered, NotDelivered };

struct StoredMessage {
  uint32_t time = 0;
  uint32_t from = 0;
  uint32_t to = 0;
  uint32_t id = 0;
  uint8_t channel = 0;
  Direction dir = Direction::In;
  uint32_t replyId = 0;  // message this answers; with emoji, the message reacted to
  bool emoji = false;    // a reaction, not a message
  SendState state = SendState::None;  // Out messages only, from status lines
  std::string text;
};

// One message waiting to be handed to the node.
struct OutboxItem {
  uint32_t id = 0;  // packet id, chosen when queued; 0 = legacy line
  uint32_t to = 0xFFFFFFFFu;
  uint8_t channel = 0;
  uint32_t replyId = 0;
  std::string text;
};

struct StoredChannel {
  uint8_t index = 0;
  uint8_t role = 0;  // 1 primary, 2 secondary
  std::string name;
};

// A conversation: a channel (broadcast) or a direct chat with one node.
struct ConversationKey {
  bool direct = false;
  uint32_t value = 0;  // channel index, or the other node's number
  bool operator==(const ConversationKey& o) const { return direct == o.direct && value == o.value; }
};

struct StoredNode {
  uint32_t num = 0;
  uint32_t lastHeard = 0;
  float snr = 0;
  int8_t hopsAway = -1;  // -1 unknown
  std::string shortName;
  std::string longName;
};

namespace store {

bool loadPeer(Peer& out);
bool savePeer(const Peer& peer);
bool clearPeer();

bool loadState(LinkState& out);
bool saveState(const LinkState& state);

bool appendMessage(const StoredMessage& msg);
// A status line for an earlier Out message (dir: Sent, Delivered, NotDelivered).
bool appendStatus(uint32_t id, Direction dir);
// The newest `max` messages, oldest first, status lines applied. Reads only the
// end of the log (48 KB).
bool loadRecentMessages(std::vector<StoredMessage>& out, size_t max);

// Which conversation a message belongs to, seen from our node `self`.
ConversationKey conversationOf(const StoredMessage& m, uint32_t self);

// Outbox. All three are atomic against each other (one lock), so the UI can
// queue while the link worker takes the queue.
bool appendOutbox(const OutboxItem& item);
// Reads and empties the outbox.
bool takeOutbox(std::vector<OutboxItem>& out);
// Puts items back at the front of the queue (not sent this time).
bool returnOutbox(const std::vector<OutboxItem>& items);
bool clearOutbox();

bool saveChannels(const std::vector<StoredChannel>& channels);
bool loadChannels(std::vector<StoredChannel>& out);

// Read marks: time of the newest message seen, per conversation.
uint32_t readMark(const ConversationKey& key);
bool setReadMark(const ConversationKey& key, uint32_t time);

bool saveNodes(const std::vector<StoredNode>& nodes);
bool loadNodes(std::vector<StoredNode>& out);

// Quick replies from quick_replies.txt, in file order (blank lines and lines
// starting with # skipped, at most kMaxQuickReplies). Writes the default list
// when the file does not exist yet.
constexpr size_t kMaxQuickReplies = 20;
bool loadQuickReplies(std::vector<std::string>& out);
// Our own recently sent texts, newest first, no repeats, at most `max`.
bool recentSentTexts(std::vector<std::string>& out, size_t max);

// Display name for a node number: short name, else !hex id.
std::string nodeLabel(const std::vector<StoredNode>& nodes, uint32_t num);

}  // namespace store
}  // namespace mesh
