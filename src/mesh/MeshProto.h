#pragma once

// Minimal Meshtastic client protocol codec (protobuf wire format), written from
// the published field numbers. Only the messages the Mesh screen uses are
// decoded; everything else is skipped by wire type. No heap use.

#include <cstddef>
#include <cstdint>

namespace mesh {

constexpr uint32_t kBroadcast = 0xFFFFFFFFu;
constexpr uint32_t kPortText = 1;     // PortNum.TEXT_MESSAGE_APP
constexpr uint32_t kPortNodeInfo = 4;  // PortNum.NODEINFO_APP
constexpr uint32_t kPortRouting = 5;  // PortNum.ROUTING_APP
constexpr size_t kMaxPayload = 233;   // Data.payload limit (mesh.options)
constexpr size_t kMaxFrame = 512;     // MAX_TO_FROM_RADIO_SIZE

// --- wire primitives ---------------------------------------------------------
class PbReader {
 public:
  PbReader(const uint8_t* data, size_t len) : p_(data), end_(data + len) {}
  bool atEnd() const { return p_ >= end_ || failed_; }
  bool failed() const { return failed_; }
  // Reads the next key. False at end or on a malformed key.
  bool next(uint32_t& field, uint8_t& wireType);
  bool varint(uint64_t& out);
  bool fixed32(uint32_t& out);
  // Length-delimited field: returns a view into the buffer.
  bool bytes(const uint8_t*& data, size_t& len);
  bool skip(uint8_t wireType);

 private:
  const uint8_t* p_;
  const uint8_t* end_;
  bool failed_ = false;
};

class PbWriter {
 public:
  PbWriter(uint8_t* buf, size_t cap) : buf_(buf), cap_(cap) {}
  size_t size() const { return len_; }
  bool ok() const { return !overflow_; }
  void varintField(uint32_t field, uint64_t value);
  void fixed32Field(uint32_t field, uint32_t value);
  void bytesField(uint32_t field, const uint8_t* data, size_t len);
  void boolField(uint32_t field, bool value) { varintField(field, value ? 1 : 0); }

 private:
  void putVarint(uint64_t v);
  void putByte(uint8_t b);
  uint8_t* buf_;
  size_t cap_;
  size_t len_ = 0;
  bool overflow_ = false;
};

// --- decoded records ---------------------------------------------------------
struct TextMessage {
  uint32_t from = 0;
  uint32_t to = 0;
  uint32_t id = 0;
  uint32_t rxTime = 0;  // unix seconds from the node; 0 when unknown
  uint8_t channel = 0;
  float rxSnr = 0;
  int32_t rxRssi = 0;
  uint8_t hopLimit = 0;
  uint8_t hopStart = 0;
  uint32_t replyId = 0;  // Data.reply_id: the message this answers, 0 = none
  bool emoji = false;    // Data.emoji: a reaction to replyId, not a message
  uint16_t len = 0;
  char text[kMaxPayload + 1] = {};
};

struct NodeRecord {
  uint32_t num = 0;
  uint32_t lastHeard = 0;
  float snr = 0;
  uint8_t hopsAway = 0;
  bool hasHops = false;
  char userId[17] = {};
  char longName[41] = {};
  char shortName[6] = {};
};

struct ChannelRecord {
  uint8_t index = 0;
  uint8_t role = 0;  // 0 disabled, 1 primary, 2 secondary
  char name[13] = {};
};

struct RoutingResult {
  uint32_t requestId = 0;  // id of the packet this reports on
  uint32_t from = 0;
  uint32_t error = 0;  // Routing.Error, 0 = delivered/accepted
};

enum class FromKind : uint8_t {
  Empty,           // zero-length read: queue drained
  Text,            // MeshPacket with TEXT_MESSAGE_APP
  Routing,         // MeshPacket with ROUTING_APP (ack / nak)
  NodeInfoPacket,  // MeshPacket with NODEINFO_APP (a User update)
  OtherPacket,     // any other decoded or encrypted MeshPacket
  MyInfo,
  NodeInfo,
  Channel,
  ConfigComplete,
  QueueStatus,
  Rebooted,
  Other,     // config, module config, metadata, ... (not used yet)
  Malformed,
};

struct FromRadio {
  FromKind kind = FromKind::Empty;
  uint32_t id = 0;
  uint32_t myNodeNum = 0;       // MyInfo
  uint32_t configCompleteId = 0;  // ConfigComplete
  uint32_t queueFree = 0;       // QueueStatus
  uint32_t queueMax = 0;
  uint32_t portnum = 0;  // packet kinds
  TextMessage text;      // Text
  NodeRecord node;       // NodeInfo / NodeInfoPacket
  ChannelRecord channel; // Channel
  RoutingResult routing; // Routing
};

// Decodes one FromRadio frame. `out` is reset first.
void decodeFromRadio(const uint8_t* data, size_t len, FromRadio& out);

// --- ToRadio encoders (return encoded length, 0 on overflow) ------------------
size_t encodeWantConfig(uint8_t* buf, size_t cap, uint32_t nonce);
size_t encodeDisconnect(uint8_t* buf, size_t cap);
size_t encodeHeartbeat(uint8_t* buf, size_t cap, uint32_t nonce);
// Text message. to = kBroadcast for the channel. id must be non-zero and unique.
// replyId: the message this answers (Data.reply_id), 0 = none.
size_t encodeText(uint8_t* buf, size_t cap, uint32_t to, uint8_t channel, uint32_t id, const char* text,
                  size_t textLen, bool wantAck, uint32_t replyId = 0);

}  // namespace mesh
