// Host test driver for src/mesh/MeshProto.cpp.
//   codec_cli decode <hex>          decode one FromRadio frame, print fields
//   codec_cli text <to> <ch> <id> <ack> <text> [replyId]   encode ToRadio text, print hex
//   codec_cli want <nonce>          encode ToRadio want_config_id, print hex
//   codec_cli disconnect            encode ToRadio disconnect, print hex
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "MeshProto.h"

using namespace mesh;

static void printHex(const uint8_t* b, size_t n) {
  for (size_t i = 0; i < n; ++i) printf("%02x", b[i]);
  printf("\n");
}

static size_t fromHex(const char* hex, uint8_t* out, size_t cap) {
  size_t n = 0;
  while (hex[0] && hex[1] && n < cap) {
    char tmp[3] = {hex[0], hex[1], 0};
    out[n++] = static_cast<uint8_t>(strtoul(tmp, nullptr, 16));
    hex += 2;
  }
  return n;
}

static const char* kindName(FromKind k) {
  switch (k) {
    case FromKind::Empty: return "Empty";
    case FromKind::Text: return "Text";
    case FromKind::Routing: return "Routing";
    case FromKind::NodeInfoPacket: return "NodeInfoPacket";
    case FromKind::OtherPacket: return "OtherPacket";
    case FromKind::MyInfo: return "MyInfo";
    case FromKind::NodeInfo: return "NodeInfo";
    case FromKind::Channel: return "Channel";
    case FromKind::ConfigComplete: return "ConfigComplete";
    case FromKind::QueueStatus: return "QueueStatus";
    case FromKind::Rebooted: return "Rebooted";
    case FromKind::Other: return "Other";
    case FromKind::Malformed: return "Malformed";
  }
  return "?";
}

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  static uint8_t buf[2048];
  const std::string cmd = argv[1];
  if (cmd == "decode") {
    const size_t n = fromHex(argc > 2 ? argv[2] : "", buf, sizeof buf);
    FromRadio m;
    decodeFromRadio(buf, n, m);
    printf("kind=%s id=%u\n", kindName(m.kind), m.id);
    printf("my=%u complete=%u qfree=%u qmax=%u port=%u\n", m.myNodeNum, m.configCompleteId, m.queueFree, m.queueMax,
           m.portnum);
    printf("text from=%u to=%u id=%u rx=%u ch=%u snr=%.2f rssi=%d hl=%u hs=%u len=%u text=[%s]\n", m.text.from,
           m.text.to, m.text.id, m.text.rxTime, m.text.channel, m.text.rxSnr, m.text.rxRssi, m.text.hopLimit,
           m.text.hopStart, m.text.len, m.text.text);
    printf("reply id=%u emoji=%d\n", m.text.replyId, m.text.emoji ? 1 : 0);
    printf("node num=%u heard=%u snr=%.2f hops=%u/%d id=[%s] long=[%s] short=[%s]\n", m.node.num, m.node.lastHeard,
           m.node.snr, m.node.hopsAway, m.node.hasHops, m.node.userId, m.node.longName, m.node.shortName);
    printf("channel idx=%u role=%u name=[%s]\n", m.channel.index, m.channel.role, m.channel.name);
    printf("routing req=%u from=%u err=%u\n", m.routing.requestId, m.routing.from, m.routing.error);
    return 0;
  }
  size_t n = 0;
  if (cmd == "text" && argc >= 7) {
    n = encodeText(buf, sizeof buf, static_cast<uint32_t>(strtoul(argv[2], nullptr, 0)),
                   static_cast<uint8_t>(atoi(argv[3])), static_cast<uint32_t>(strtoul(argv[4], nullptr, 0)), argv[6],
                   strlen(argv[6]), atoi(argv[5]) != 0,
                   argc >= 8 ? static_cast<uint32_t>(strtoul(argv[7], nullptr, 0)) : 0);
  } else if (cmd == "want" && argc >= 3) {
    n = encodeWantConfig(buf, sizeof buf, static_cast<uint32_t>(strtoul(argv[2], nullptr, 0)));
  } else if (cmd == "disconnect") {
    n = encodeDisconnect(buf, sizeof buf);
  } else {
    return 2;
  }
  printHex(buf, n);
  return n ? 0 : 1;
}
