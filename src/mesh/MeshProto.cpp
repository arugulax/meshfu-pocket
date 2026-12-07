#if CROSSPOINT_MESH
// Mesh feature: built only for boards that set CROSSPOINT_MESH (x4pro).

#include "MeshProto.h"

#include <cstring>

namespace mesh {
namespace {

constexpr uint8_t kVarint = 0;
constexpr uint8_t kFixed64 = 1;
constexpr uint8_t kLen = 2;
constexpr uint8_t kFixed32 = 5;

float asFloat(uint32_t bits) {
  float f;
  std::memcpy(&f, &bits, sizeof f);
  return f;
}

void copyString(char* dst, size_t cap, const uint8_t* src, size_t len) {
  const size_t n = len < cap - 1 ? len : cap - 1;
  std::memcpy(dst, src, n);
  dst[n] = '\0';
}

// User { id=1, long_name=2, short_name=3 }
void decodeUser(const uint8_t* data, size_t len, NodeRecord& node) {
  PbReader r(data, len);
  uint32_t f;
  uint8_t wt;
  while (r.next(f, wt)) {
    const uint8_t* b;
    size_t n;
    if (wt == kLen && (f == 1 || f == 2 || f == 3)) {
      if (!r.bytes(b, n)) return;
      if (f == 1) copyString(node.userId, sizeof node.userId, b, n);
      if (f == 2) copyString(node.longName, sizeof node.longName, b, n);
      if (f == 3) copyString(node.shortName, sizeof node.shortName, b, n);
    } else if (!r.skip(wt)) {
      return;
    }
  }
}

// NodeInfo { num=1, user=2, snr=4 (float), last_heard=5 (fixed32), hops_away=9 }
void decodeNodeInfo(const uint8_t* data, size_t len, NodeRecord& node) {
  PbReader r(data, len);
  uint32_t f;
  uint8_t wt;
  while (r.next(f, wt)) {
    uint64_t v;
    uint32_t x;
    const uint8_t* b;
    size_t n;
    if (f == 1 && wt == kVarint) {
      if (!r.varint(v)) return;
      node.num = static_cast<uint32_t>(v);
    } else if (f == 2 && wt == kLen) {
      if (!r.bytes(b, n)) return;
      decodeUser(b, n, node);
    } else if (f == 4 && wt == kFixed32) {
      if (!r.fixed32(x)) return;
      node.snr = asFloat(x);
    } else if (f == 5 && wt == kFixed32) {
      if (!r.fixed32(node.lastHeard)) return;
    } else if (f == 9 && wt == kVarint) {
      if (!r.varint(v)) return;
      node.hopsAway = static_cast<uint8_t>(v);
      node.hasHops = true;
    } else if (!r.skip(wt)) {
      return;
    }
  }
}

// Channel { index=1, settings=2 { name=3 }, role=3 }
void decodeChannel(const uint8_t* data, size_t len, ChannelRecord& ch) {
  PbReader r(data, len);
  uint32_t f;
  uint8_t wt;
  while (r.next(f, wt)) {
    uint64_t v;
    const uint8_t* b;
    size_t n;
    if (f == 1 && wt == kVarint) {
      if (!r.varint(v)) return;
      ch.index = static_cast<uint8_t>(v);
    } else if (f == 3 && wt == kVarint) {
      if (!r.varint(v)) return;
      ch.role = static_cast<uint8_t>(v);
    } else if (f == 2 && wt == kLen) {
      if (!r.bytes(b, n)) return;
      PbReader s(b, n);
      uint32_t sf;
      uint8_t swt;
      while (s.next(sf, swt)) {
        if (sf == 3 && swt == kLen) {
          const uint8_t* nb;
          size_t nn;
          if (!s.bytes(nb, nn)) break;
          copyString(ch.name, sizeof ch.name, nb, nn);
        } else if (!s.skip(swt)) {
          break;
        }
      }
    } else if (!r.skip(wt)) {
      return;
    }
  }
}

// Routing { error_reason=3 }
uint32_t decodeRoutingError(const uint8_t* data, size_t len) {
  PbReader r(data, len);
  uint32_t f;
  uint8_t wt;
  while (r.next(f, wt)) {
    uint64_t v;
    if (f == 3 && wt == kVarint) {
      if (!r.varint(v)) return 0;
      return static_cast<uint32_t>(v);
    }
    if (!r.skip(wt)) return 0;
  }
  return 0;
}

// MeshPacket { from=1, to=2, channel=3, decoded=4 Data, encrypted=5, id=6,
//   rx_time=7, rx_snr=8, hop_limit=9, rx_rssi=12, hop_start=15 }
// Data { portnum=1, payload=2, request_id=6, reply_id=7, emoji=8 }
void decodePacket(const uint8_t* data, size_t len, FromRadio& out) {
  PbReader r(data, len);
  uint32_t f;
  uint8_t wt;
  TextMessage& t = out.text;
  const uint8_t* payload = nullptr;
  size_t payloadLen = 0;
  uint32_t requestId = 0;
  bool decoded = false;
  while (r.next(f, wt)) {
    uint64_t v;
    uint32_t x;
    const uint8_t* b;
    size_t n;
    if (f == 1 && wt == kFixed32) {
      if (!r.fixed32(t.from)) break;
    } else if (f == 2 && wt == kFixed32) {
      if (!r.fixed32(t.to)) break;
    } else if (f == 3 && wt == kVarint) {
      if (!r.varint(v)) break;
      t.channel = static_cast<uint8_t>(v);
    } else if (f == 4 && wt == kLen) {
      if (!r.bytes(b, n)) break;
      decoded = true;
      PbReader d(b, n);
      uint32_t df;
      uint8_t dwt;
      while (d.next(df, dwt)) {
        if (df == 1 && dwt == kVarint) {
          if (!d.varint(v)) break;
          out.portnum = static_cast<uint32_t>(v);
        } else if (df == 2 && dwt == kLen) {
          if (!d.bytes(payload, payloadLen)) break;
        } else if (df == 6 && dwt == kFixed32) {
          if (!d.fixed32(requestId)) break;
        } else if (df == 7 && dwt == kFixed32) {
          if (!d.fixed32(t.replyId)) break;
        } else if (df == 8 && dwt == kFixed32) {
          if (!d.fixed32(x)) break;
          t.emoji = x != 0;
        } else if (!d.skip(dwt)) {
          break;
        }
      }
    } else if (f == 6 && wt == kFixed32) {
      if (!r.fixed32(t.id)) break;
    } else if (f == 7 && wt == kFixed32) {
      if (!r.fixed32(t.rxTime)) break;
    } else if (f == 8 && wt == kFixed32) {
      if (!r.fixed32(x)) break;
      t.rxSnr = asFloat(x);
    } else if (f == 9 && wt == kVarint) {
      if (!r.varint(v)) break;
      t.hopLimit = static_cast<uint8_t>(v);
    } else if (f == 12 && wt == kVarint) {
      if (!r.varint(v)) break;
      t.rxRssi = static_cast<int32_t>(static_cast<uint32_t>(v));
    } else if (f == 15 && wt == kVarint) {
      if (!r.varint(v)) break;
      t.hopStart = static_cast<uint8_t>(v);
    } else if (!r.skip(wt)) {
      break;
    }
  }
  if (r.failed()) {
    out.kind = FromKind::Malformed;
    return;
  }
  if (!decoded) {
    out.kind = FromKind::OtherPacket;  // encrypted for someone else
    return;
  }
  if (out.portnum == kPortText) {
    out.kind = FromKind::Text;
    const size_t n = payloadLen < kMaxPayload ? payloadLen : kMaxPayload;
    if (payload && n) std::memcpy(t.text, payload, n);
    t.text[n] = '\0';
    t.len = static_cast<uint16_t>(n);
  } else if (out.portnum == kPortRouting) {
    out.kind = FromKind::Routing;
    out.routing.requestId = requestId;
    out.routing.from = t.from;
    out.routing.error = payload ? decodeRoutingError(payload, payloadLen) : 0;
  } else if (out.portnum == kPortNodeInfo && payload) {
    out.kind = FromKind::NodeInfoPacket;
    out.node.num = t.from;
    decodeUser(payload, payloadLen, out.node);
  } else {
    out.kind = FromKind::OtherPacket;
  }
}

}  // namespace

// --- PbReader ------------------------------------------------------------------
bool PbReader::varint(uint64_t& out) {
  out = 0;
  for (int shift = 0; shift < 64; shift += 7) {
    if (p_ >= end_) {
      failed_ = true;
      return false;
    }
    const uint8_t b = *p_++;
    out |= static_cast<uint64_t>(b & 0x7F) << shift;
    if (!(b & 0x80)) return true;
  }
  failed_ = true;
  return false;
}

bool PbReader::next(uint32_t& field, uint8_t& wireType) {
  if (atEnd()) return false;
  uint64_t key;
  if (!varint(key)) return false;
  field = static_cast<uint32_t>(key >> 3);
  wireType = static_cast<uint8_t>(key & 7);
  if (field == 0) {
    failed_ = true;
    return false;
  }
  return true;
}

bool PbReader::fixed32(uint32_t& out) {
  if (end_ - p_ < 4) {
    failed_ = true;
    return false;
  }
  out = static_cast<uint32_t>(p_[0]) | (static_cast<uint32_t>(p_[1]) << 8) | (static_cast<uint32_t>(p_[2]) << 16) |
        (static_cast<uint32_t>(p_[3]) << 24);
  p_ += 4;
  return true;
}

bool PbReader::bytes(const uint8_t*& data, size_t& len) {
  uint64_t n;
  if (!varint(n)) return false;
  if (n > static_cast<uint64_t>(end_ - p_)) {
    failed_ = true;
    return false;
  }
  data = p_;
  len = static_cast<size_t>(n);
  p_ += len;
  return true;
}

bool PbReader::skip(uint8_t wireType) {
  uint64_t v;
  uint32_t x;
  const uint8_t* b;
  size_t n;
  switch (wireType) {
    case kVarint:
      return varint(v);
    case kFixed64:
      if (end_ - p_ < 8) {
        failed_ = true;
        return false;
      }
      p_ += 8;
      return true;
    case kLen:
      return bytes(b, n);
    case kFixed32:
      return fixed32(x);
    default:
      failed_ = true;  // groups (3/4) are not used by Meshtastic
      return false;
  }
}

// --- PbWriter ------------------------------------------------------------------
void PbWriter::putByte(uint8_t b) {
  if (len_ >= cap_) {
    overflow_ = true;
    return;
  }
  buf_[len_++] = b;
}

void PbWriter::putVarint(uint64_t v) {
  while (v >= 0x80) {
    putByte(static_cast<uint8_t>(v) | 0x80);
    v >>= 7;
  }
  putByte(static_cast<uint8_t>(v));
}

void PbWriter::varintField(uint32_t field, uint64_t value) {
  putVarint((static_cast<uint64_t>(field) << 3) | kVarint);
  putVarint(value);
}

void PbWriter::fixed32Field(uint32_t field, uint32_t value) {
  putVarint((static_cast<uint64_t>(field) << 3) | kFixed32);
  for (int i = 0; i < 4; ++i) putByte(static_cast<uint8_t>(value >> (8 * i)));
}

void PbWriter::bytesField(uint32_t field, const uint8_t* data, size_t len) {
  putVarint((static_cast<uint64_t>(field) << 3) | kLen);
  putVarint(len);
  for (size_t i = 0; i < len; ++i) putByte(data[i]);
}

// --- FromRadio -----------------------------------------------------------------
// FromRadio { id=1, packet=2, my_info=3, node_info=4, channel=10,
//   config_complete_id=7, rebooted=8, queueStatus=11 }
void decodeFromRadio(const uint8_t* data, size_t len, FromRadio& out) {
  out = FromRadio{};
  if (len == 0) {
    out.kind = FromKind::Empty;
    return;
  }
  out.kind = FromKind::Other;
  PbReader r(data, len);
  uint32_t f;
  uint8_t wt;
  while (r.next(f, wt)) {
    uint64_t v;
    const uint8_t* b;
    size_t n;
    if (f == 1 && wt == kVarint) {
      if (!r.varint(v)) break;
      out.id = static_cast<uint32_t>(v);
    } else if (f == 2 && wt == kLen) {
      if (!r.bytes(b, n)) break;
      decodePacket(b, n, out);
    } else if (f == 3 && wt == kLen) {
      if (!r.bytes(b, n)) break;
      out.kind = FromKind::MyInfo;
      PbReader m(b, n);
      uint32_t mf;
      uint8_t mwt;
      while (m.next(mf, mwt)) {
        if (mf == 1 && mwt == kVarint) {
          if (!m.varint(v)) break;
          out.myNodeNum = static_cast<uint32_t>(v);
        } else if (!m.skip(mwt)) {
          break;
        }
      }
    } else if (f == 4 && wt == kLen) {
      if (!r.bytes(b, n)) break;
      out.kind = FromKind::NodeInfo;
      decodeNodeInfo(b, n, out.node);
    } else if (f == 7 && wt == kVarint) {
      if (!r.varint(v)) break;
      out.kind = FromKind::ConfigComplete;
      out.configCompleteId = static_cast<uint32_t>(v);
    } else if (f == 8 && wt == kVarint) {
      if (!r.varint(v)) break;
      out.kind = FromKind::Rebooted;
    } else if (f == 10 && wt == kLen) {
      if (!r.bytes(b, n)) break;
      out.kind = FromKind::Channel;
      decodeChannel(b, n, out.channel);
    } else if (f == 11 && wt == kLen) {
      if (!r.bytes(b, n)) break;
      out.kind = FromKind::QueueStatus;
      PbReader q(b, n);
      uint32_t qf;
      uint8_t qwt;
      while (q.next(qf, qwt)) {
        if (qf == 2 && qwt == kVarint) {
          if (!q.varint(v)) break;
          out.queueFree = static_cast<uint32_t>(v);
        } else if (qf == 3 && qwt == kVarint) {
          if (!q.varint(v)) break;
          out.queueMax = static_cast<uint32_t>(v);
        } else if (!q.skip(qwt)) {
          break;
        }
      }
    } else if (!r.skip(wt)) {
      break;
    }
  }
  if (r.failed()) out.kind = FromKind::Malformed;
}

// --- ToRadio -------------------------------------------------------------------
// ToRadio { packet=1, want_config_id=3, disconnect=4, heartbeat=7 { nonce=1 } }
size_t encodeWantConfig(uint8_t* buf, size_t cap, uint32_t nonce) {
  PbWriter w(buf, cap);
  w.varintField(3, nonce);
  return w.ok() ? w.size() : 0;
}

size_t encodeDisconnect(uint8_t* buf, size_t cap) {
  PbWriter w(buf, cap);
  w.boolField(4, true);
  return w.ok() ? w.size() : 0;
}

size_t encodeHeartbeat(uint8_t* buf, size_t cap, uint32_t nonce) {
  uint8_t inner[8];
  PbWriter h(inner, sizeof inner);
  if (nonce) h.varintField(1, nonce);
  PbWriter w(buf, cap);
  w.bytesField(7, inner, h.size());
  return w.ok() && h.ok() ? w.size() : 0;
}

size_t encodeText(uint8_t* buf, size_t cap, uint32_t to, uint8_t channel, uint32_t id, const char* text,
                  size_t textLen, bool wantAck, uint32_t replyId) {
  if (textLen > kMaxPayload) textLen = kMaxPayload;
  uint8_t data[kMaxPayload + 8];
  PbWriter d(data, sizeof data);
  d.varintField(1, kPortText);
  d.bytesField(2, reinterpret_cast<const uint8_t*>(text), textLen);
  if (replyId) d.fixed32Field(7, replyId);

  uint8_t packet[kMaxPayload + 40];
  PbWriter p(packet, sizeof packet);
  p.fixed32Field(2, to);
  if (channel) p.varintField(3, channel);
  p.bytesField(4, data, d.size());
  p.fixed32Field(6, id);
  if (wantAck) p.boolField(10, true);

  PbWriter w(buf, cap);
  w.bytesField(1, packet, p.size());
  return d.ok() && p.ok() && w.ok() ? w.size() : 0;
}

}  // namespace mesh

#endif  // CROSSPOINT_MESH
