#if CROSSPOINT_MESH
// Mesh feature: built only for boards that set CROSSPOINT_MESH (x4pro).

#include "MeshLink.h"

#include <BlePageTurner.h>
#include <HalGPIO.h>
#include <HalMemory.h>
#include <HalPowerManager.h>

#include "CrossPointSettings.h"
#include <Logging.h>
#include <NimBLEDevice.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_sleep.h>

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <vector>

namespace mesh {
namespace {

constexpr const char* kServiceUuid = "6ba1b218-15a8-461f-9fa8-5dcae273eafd";
constexpr const char* kToRadioUuid = "f75c76d2-129e-4dad-a1dd-7866124401e7";
constexpr const char* kFromRadioUuid = "2c55e69e-4993-11ed-b878-0242ac120002";
constexpr const char* kFromNumUuid = "ed9da18c-a800-4f66-a670-aa7547e34453";

constexpr uint32_t kTaskStack = 8192;
constexpr uint32_t kScanMs = 7000;
constexpr uint32_t kConnectTimeoutMs = 10000;
constexpr uint32_t kDownloadBudgetMs = 90000;
constexpr uint32_t kConfigEmptyWaitMs = 15000;  // node may still be preparing config
constexpr uint32_t kAckDrainMs = 4000;
constexpr uint32_t kSendGapMs = 2500;  // node rate-limits text from the phone API to one per 2 s
constexpr int kMaxReads = 4000;
// Meshtastic's own reserved want_config_id values change what the node sends.
constexpr uint32_t kReservedNonceA = 69420;
constexpr uint32_t kReservedNonceB = 69421;

constexpr uint32_t kFirstCheckDelayMs = 60UL * 1000UL;   // leave boot and wake alone
constexpr uint32_t kRetryDelayMs = 60UL * 1000UL;        // RAM short or radio in use
constexpr size_t kMinInternalBlock = 48 * 1024;           // NimBLE needs about 40 KB while linked

uint32_t g_pin = 0;
std::atomic<uint16_t> g_unreadDirect{0};
std::atomic<bool> g_meshScreenOpen{false};
std::atomic<uint8_t> g_checkMinutes{5};
std::atomic<bool> g_sleepCheck{false};
// 0xFF until the saved state is read (then 0, 1 or 2; see chatTextSize()).
std::atomic<uint8_t> g_chatText{0xFF};
// 0xFF until the saved state is read (then 0 grid or 1 quick).
std::atomic<uint8_t> g_keyboard{0xFF};
constexpr uint32_t kSleepCheckTimeoutMs = 120UL * 1000UL;
constexpr uint16_t kSleepCheckMinBattery = 20;

uint32_t checkIntervalMs() { return static_cast<uint32_t>(g_checkMinutes.load()) * 60UL * 1000UL; }
std::atomic<bool> g_linkLost{false};
std::atomic<uint32_t> g_msgVersion{1};
std::atomic<bool> g_fromNumPending{false};
std::atomic<bool> g_outboxKick{false};
constexpr uint32_t kDisconnectWaitMs = 5000;
constexpr uint32_t kSessionIdleMs = 3UL * 60UL * 1000UL;
constexpr uint32_t kSessionPollMs = 4000;          // read FromRadio at least this often while live
constexpr uint32_t kNodesMaxAgeS = 24UL * 3600UL;  // full node list once a day

void logHeap(const char* where) {
  const auto in = HalMemory::getInternalHeap();
  const auto ps = HalMemory::getPsramHeap();
  LOG_INF("MESH", "heap @%s: internal free=%u largest=%u min=%u | psram free=%u", where,
          static_cast<unsigned>(in.freeBytes), static_cast<unsigned>(in.largestBlockBytes),
          static_cast<unsigned>(in.minFreeBytes), static_cast<unsigned>(ps.freeBytes));
}

class ClientCallbacks : public NimBLEClientCallbacks {
  void onDisconnect(NimBLEClient*, int reason) override {
    g_linkLost.store(true);
    LOG_INF("MESH", "link down, reason=%d", reason);
  }
  void onPassKeyEntry(NimBLEConnInfo& info) override {
    LOG_INF("MESH", "node asks for PIN (have one: %s)", g_pin ? "yes" : "no");
    NimBLEDevice::injectPassKey(info, g_pin);
  }
  void onConfirmPasskey(NimBLEConnInfo& info, uint32_t) override { NimBLEDevice::injectConfirmPasskey(info, true); }
  void onAuthenticationComplete(NimBLEConnInfo& info) override {
    LOG_INF("MESH", "security: encrypted=%d authenticated=%d bonded=%d", info.isEncrypted(), info.isAuthenticated(),
            info.isBonded());
  }
};

ClientCallbacks g_clientCallbacks;

void scanTask(void* arg) {
  static_cast<MeshLink*>(arg)->runScan();
  vTaskDelete(nullptr);
}

void syncTask(void* arg) {
  static_cast<MeshLink*>(arg)->runSync();
  vTaskDelete(nullptr);
}

uint32_t nowSeconds() {
  const time_t t = time(nullptr);
  return t > 1600000000 ? static_cast<uint32_t>(t) : 0;  // RTC not set: unknown
}

uint32_t newNonce() {
  uint32_t n;
  do {
    n = esp_random();
  } while (n == 0 || n == kReservedNonceA || n == kReservedNonceB);
  return n;
}

void upsertNode(std::vector<StoredNode>& nodes, const NodeRecord& rec, bool fullRecord) {
  StoredNode* target = nullptr;
  for (auto& n : nodes) {
    if (n.num == rec.num) {
      target = &n;
      break;
    }
  }
  if (!target) {
    nodes.emplace_back();
    target = &nodes.back();
    target->num = rec.num;
  }
  if (rec.shortName[0]) target->shortName = rec.shortName;
  if (rec.longName[0]) target->longName = rec.longName;
  if (fullRecord) {
    target->lastHeard = rec.lastHeard;
    target->snr = rec.snr;
    target->hopsAway = rec.hasHops ? static_cast<int8_t>(rec.hopsAway) : -1;
  }
}

}  // namespace

const char* phaseLabel(Phase phase) {
  switch (phase) {
    case Phase::Idle:
      return "Idle";
    case Phase::Starting:
      return "Starting Bluetooth";
    case Phase::Scanning:
      return "Scanning";
    case Phase::Connecting:
      return "Connecting";
    case Phase::Pairing:
      return "Securing link";
    case Phase::Downloading:
      return "Downloading";
    case Phase::Sending:
      return "Sending";
    case Phase::Live:
      return "Connected";
    case Phase::Closing:
      return "Closing";
    case Phase::Done:
      return "Done";
    case Phase::Failed:
      return "Failed";
  }
  return "";
}

// --- main-loop API ---------------------------------------------------------------

bool MeshLink::startJob(void (*fn)(void*), const char* name, const UBaseType_t priority) {
  if (busy_.exchange(true)) return false;
  // Full CPU clock before the radio starts; linkHoldsCpu() keeps it there.
  powerManager.setPowerSaving(false);
  cancel_.store(false);
  portENTER_CRITICAL(&mux_);
  status_ = LinkStatus{};
  status_.busy = true;
  status_.phase = Phase::Starting;
  portEXIT_CRITICAL(&mux_);
  if (xTaskCreate(fn, name, kTaskStack, this, priority, nullptr) != pdPASS) {
    LOG_ERR("MESH", "worker task create failed");
    setPhase(Phase::Failed, "Out of memory");
    busy_.store(false);
    return false;
  }
  return true;
}

bool MeshLink::startScan() { return startJob(scanTask, "mesh-scan", 3); }

bool MeshLink::startSync(uint32_t pin, bool freshPair) {
  if (busy_.load()) return false;
  pin_.store(pin);
  freshPair_.store(freshPair);
  quick_.store(false);
  session_.store(false);
  return startJob(syncTask, "mesh-sync", 3);
}

bool MeshLink::startSession() {
  if (busy_.load()) return false;
  pin_.store(0);
  freshPair_.store(false);
  quick_.store(false);
  session_.store(true);
  touch();
  return startJob(syncTask, "mesh-live", 3);
}

void MeshLink::touch() { lastTouch_.store(millis()); }

void MeshLink::kickOutbox() { g_outboxKick.store(true); }

bool MeshLink::startCheck() {
  if (busy_.load()) return false;
  pin_.store(0);
  freshPair_.store(false);
  quick_.store(true);
  session_.store(false);
  // Same priority as the UI loop, not above it like a user-started sync.
  return startJob(syncTask, "mesh-check", 1);
}

void MeshLink::cancel() { cancel_.store(true); }

bool MeshLink::shutdown(uint32_t timeoutMs) {
  if (!busy_.load()) return true;
  cancel();
  const uint32_t start = millis();
  while (busy_.load()) {
    if (millis() - start >= timeoutMs) return false;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  return true;
}

LinkStatus MeshLink::status() const {
  portENTER_CRITICAL(&mux_);
  LinkStatus copy = status_;
  portEXIT_CRITICAL(&mux_);
  return copy;
}

bool MeshLink::scanHit(int i, ScanHit& out) const {
  if (busy_.load() || i < 0 || i >= hitCount_) return false;
  out = hits_[i];
  return true;
}

// --- worker side -------------------------------------------------------------------

void MeshLink::setPhase(Phase phase, const char* fmt, ...) {
  char detail[sizeof(status_.detail)] = {};
  if (fmt) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(detail, sizeof detail, fmt, args);
    va_end(args);
  }
  portENTER_CRITICAL(&mux_);
  status_.phase = phase;
  memcpy(status_.detail, detail, sizeof detail);
  if (phase == Phase::Done || phase == Phase::Failed) status_.busy = false;
  portEXIT_CRITICAL(&mux_);
  LOG_INF("MESH", "%s%s%s", phaseLabel(phase), fmt ? ": " : "", detail);
}

bool MeshLink::bringUp() {
  logHeap("before-init");
  if (NimBLEDevice::isInitialized()) {
    // Another owner left the stack up; start from a clean host.
    NimBLEDevice::deinit(true);
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  if (!NimBLEDevice::init("MeshFu Pocket")) return false;
  // Meshtastic frames are up to 512 bytes; a large MTU avoids long reads per frame.
  NimBLEDevice::setMTU(512);
  // The node shows (or has fixed) a PIN and requires MITM: we enter it.
  NimBLEDevice::setSecurityAuth(/*bonding=*/true, /*mitm=*/true, /*sc=*/true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_KEYBOARD_ONLY);
  NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
  NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
  logHeap("after-init");
  return true;
}

void MeshLink::tearDown() {
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (scan && scan->isScanning()) scan->stop();
  // deinit(true) frees the host and controller; bonds stay in NVS.
  NimBLEDevice::deinit(true);
  logHeap("after-deinit");
}

void MeshLink::runScan() {
  setPhase(Phase::Starting);
  if (!bringUp()) {
    setPhase(Phase::Failed, "Bluetooth did not start");
    busy_.store(false);
    return;
  }
  setPhase(Phase::Scanning);
  hitCount_ = 0;
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(nullptr, false);
  scan->setActiveScan(true);
  scan->setInterval(100);
  scan->setWindow(100);
  NimBLEScanResults results = scan->getResults(kScanMs, false);
  const NimBLEUUID service(kServiceUuid);
  for (int i = 0; i < results.getCount() && hitCount_ < kMaxScanHits; ++i) {
    const NimBLEAdvertisedDevice* dev = results.getDevice(i);
    if (!dev) continue;
    const bool meshService = dev->isAdvertisingService(service);
    const std::string name = dev->haveName() ? dev->getName() : std::string();
    LOG_DBG("MESH", "adv %s name='%s' rssi=%d mesh=%d", dev->getAddress().toString().c_str(), name.c_str(),
            dev->getRSSI(), meshService);
    if (!meshService) continue;
    ScanHit& hit = hits_[hitCount_++];
    snprintf(hit.addr, sizeof hit.addr, "%s", dev->getAddress().toString().c_str());
    hit.addrType = dev->getAddress().getType();
    hit.rssi = static_cast<int8_t>(dev->getRSSI());
    snprintf(hit.name, sizeof hit.name, "%s", name.empty() ? hit.addr : name.c_str());
  }
  // Strongest signal first.
  for (int i = 1; i < hitCount_; ++i) {
    for (int j = i; j > 0 && hits_[j].rssi > hits_[j - 1].rssi; --j) {
      const ScanHit t = hits_[j];
      hits_[j] = hits_[j - 1];
      hits_[j - 1] = t;
    }
  }
  scan->clearResults();
  setPhase(Phase::Closing);
  tearDown();
  portENTER_CRITICAL(&mux_);
  status_.scanHits = static_cast<uint16_t>(hitCount_);
  portEXIT_CRITICAL(&mux_);
  setPhase(Phase::Done, "%d node(s) found", hitCount_);
  busy_.store(false);
}

void MeshLink::runSync() {
  Peer peer;
  if (!store::loadPeer(peer)) {
    setPhase(Phase::Failed, "No node paired");
    busy_.store(false);
    return;
  }
  g_pin = pin_.load();
  g_linkLost.store(false);

  setPhase(Phase::Starting);
  if (!bringUp()) {
    setPhase(Phase::Failed, "Bluetooth did not start");
    busy_.store(false);
    return;
  }

  NimBLEAddress addr(std::string(peer.addr), peer.addrType);
  if (freshPair_.load() && NimBLEDevice::isBonded(addr)) {
    NimBLEDevice::deleteBond(addr);
    LOG_INF("MESH", "old bond removed");
  }
  if (!NimBLEDevice::isBonded(addr) && g_pin == 0) {
    tearDown();
    setPhase(Phase::Failed, "Not paired: use Pair node");
    busy_.store(false);
    return;
  }

  NimBLEClient* client = NimBLEDevice::createClient();
  if (!client) {
    tearDown();
    setPhase(Phase::Failed, "No Bluetooth client");
    busy_.store(false);
    return;
  }
  client->setClientCallbacks(&g_clientCallbacks, false);
  client->setConnectTimeout(kConnectTimeoutMs);

  bool connected = false;  // a link came up: closing must wait for it to go down
  // Everything below exits through `finish`, which closes the link and the stack.
  const char* failure = nullptr;
  uint16_t newMessages = 0;
  uint16_t sentCount = 0;
  std::vector<StoredNode> nodes;
  bool configDone = false;
  LinkState state;
  store::loadState(state);

  NimBLERemoteCharacteristic* toRadio = nullptr;
  NimBLERemoteCharacteristic* fromRadio = nullptr;
  uint8_t frame[kMaxFrame];
  FromRadio* msg = new (std::nothrow) FromRadio();  // ~400 B: keep off the task stack
  std::vector<OutboxItem> outbox;
  std::vector<StoredChannel> channels;
  const bool session = session_.load();
  // A session asks for the full node list only when the saved one is old.
  const uint32_t now0 = nowSeconds();
  const bool wantNodes =
      !quick_.load() && (!session || now0 == 0 || state.lastNodesTime == 0 || now0 - state.lastNodesTime > kNodesMaxAgeS);

  auto handle = [&](const FromRadio& m) {
    switch (m.kind) {
      case FromKind::MyInfo:
        state.myNodeNum = m.myNodeNum;
        break;
      case FromKind::NodeInfo:
        upsertNode(nodes, m.node, true);
        break;
      case FromKind::NodeInfoPacket:
        upsertNode(nodes, m.node, false);
        break;
      case FromKind::Channel:
        LOG_INF("MESH", "channel %u role=%u name='%s'", m.channel.index, m.channel.role, m.channel.name);
        if (m.channel.role != 0) {
          StoredChannel c;
          c.index = m.channel.index;
          c.role = m.channel.role;
          c.name = m.channel.name;
          channels.push_back(std::move(c));
        }
        break;
      case FromKind::ConfigComplete:
        configDone = true;
        break;
      case FromKind::Text: {
        StoredMessage s;
        s.time = m.text.rxTime ? m.text.rxTime : nowSeconds();
        s.from = m.text.from;
        s.to = m.text.to;
        s.id = m.text.id;
        s.channel = m.text.channel;
        s.dir = Direction::In;
        s.replyId = m.text.replyId;
        s.emoji = m.text.emoji;
        s.text.assign(m.text.text, m.text.len);
        if (store::appendMessage(s)) {
          ++newMessages;
          g_msgVersion.fetch_add(1);
          if (state.myNodeNum != 0 && s.to == state.myNodeNum && !s.emoji) g_unreadDirect.fetch_add(1);
        }
        break;
      }
      case FromKind::Routing:
        LOG_INF("MESH", "routing for %08lx from %08lx: error=%lu", static_cast<unsigned long>(m.routing.requestId),
                static_cast<unsigned long>(m.routing.from), static_cast<unsigned long>(m.routing.error));
        if (m.routing.requestId) {
          store::appendStatus(m.routing.requestId,
                              m.routing.error == 0 ? Direction::Delivered : Direction::NotDelivered);
          g_msgVersion.fetch_add(1);
        }
        break;
      case FromKind::QueueStatus:
        LOG_INF("MESH", "queue free=%lu max=%lu", static_cast<unsigned long>(m.queueFree),
                static_cast<unsigned long>(m.queueMax));
        break;
      case FromKind::Malformed:
        LOG_ERR("MESH", "malformed FromRadio frame");
        break;
      default:
        break;
    }
  };

  // Reads FromRadio until it is empty. Returns false if the link failed.
  auto drain = [&](uint32_t budgetMs, bool untilConfigDone) -> bool {
    const uint32_t start = millis();
    uint32_t emptySince = 0;
    for (int reads = 0; reads < kMaxReads; ++reads) {
      if (cancel_.load() || g_linkLost.load() || !client->isConnected()) return false;
      if (millis() - start > budgetMs) return true;
      NimBLEAttValue value = fromRadio->readValue();
      if (value.length() == 0) {
        if (!untilConfigDone || configDone) return true;
        if (!emptySince) emptySince = millis();
        if (millis() - emptySince > kConfigEmptyWaitMs) return true;
        vTaskDelay(pdMS_TO_TICKS(100));
        continue;
      }
      emptySince = 0;
      decodeFromRadio(value.data(), value.length(), *msg);
      handle(*msg);
      if ((reads & 15) == 15) {
        portENTER_CRITICAL(&mux_);
        status_.newMessages = newMessages;
        status_.nodes = static_cast<uint16_t>(nodes.size());
        portEXIT_CRITICAL(&mux_);
      }
    }
    return true;
  };

  do {
    if (!msg) {
      failure = "Out of memory";
      break;
    }
    nodes.reserve(64);

    setPhase(Phase::Connecting, "%s", peer.name);
    if (!client->connect(addr)) {
      // Some nodes change between public and random address types.
      NimBLEAddress alt(std::string(peer.addr), peer.addrType == 0 ? 1 : 0);
      if (cancel_.load() || !client->connect(alt)) {
        failure = client->getLastError() == BLE_HS_ETIMEOUT ? "Node not found (timeout)" : "Connect failed";
        break;
      }
    }
    connected = true;
    logHeap("connected");
    LOG_INF("MESH", "connected, MTU=%u", client->getMTU());

    setPhase(Phase::Pairing);
    if (!client->secureConnection()) {
      failure = g_pin ? "Pairing failed: check PIN" : "Pairing failed: pair node again";
      break;
    }

    NimBLERemoteService* svc = client->getService(kServiceUuid);
    if (!svc) {
      failure = "Not a Meshtastic node";
      break;
    }
    toRadio = svc->getCharacteristic(kToRadioUuid);
    fromRadio = svc->getCharacteristic(kFromRadioUuid);
    if (!toRadio || !fromRadio) {
      failure = "Meshtastic service incomplete";
      break;
    }
    if (!svc->getCharacteristic(kFromNumUuid)) LOG_INF("MESH", "no FromNum characteristic");

    setPhase(Phase::Downloading);
    // A check asks for config only: the node then skips its node list but
    // still sends the messages it queued for us after config_complete.
    const uint32_t nonce = wantNodes ? newNonce() : kReservedNonceA;
    size_t n = encodeWantConfig(frame, sizeof frame, nonce);
    if (!n || !toRadio->writeValue(frame, n, true)) {
      failure = "Request to node failed";
      break;
    }
    if (!drain(kDownloadBudgetMs, true)) {
      failure = cancel_.load() ? "Cancelled" : "Link lost while downloading";
      break;
    }
    if (!configDone) LOG_ERR("MESH", "config_complete_id not seen");
    logHeap("downloaded");

    // Hands the queued messages to the node, 2.5 s apart (its rate limit).
    // What is not handed over goes back to the queue.
    auto sendOutbox = [&]() -> bool {
      outbox.clear();
      store::takeOutbox(outbox);
      if (outbox.empty()) return true;
      setPhase(Phase::Sending, "%u message(s)", static_cast<unsigned>(outbox.size()));
      size_t i = 0;
      for (; i < outbox.size(); ++i) {
        if (cancel_.load() || !client->isConnected()) break;
        if (sentCount) vTaskDelay(pdMS_TO_TICKS(kSendGapMs));
        OutboxItem& item = outbox[i];
        const bool legacy = item.id == 0;
        if (legacy) item.id = newNonce();
        const size_t len = encodeText(frame, sizeof frame, item.to, item.channel, item.id, item.text.data(),
                                      item.text.size(), true, item.replyId);
        if (!len || !toRadio->writeValue(frame, len, true)) {
          LOG_ERR("MESH", "send failed for outbox item %u", static_cast<unsigned>(i));
          break;
        }
        if (legacy) {  // queued by an older build: not in the log yet
          StoredMessage s;
          s.time = nowSeconds();
          s.from = state.myNodeNum;
          s.to = item.to;
          s.id = item.id;
          s.channel = item.channel;
          s.dir = Direction::Out;
          s.text = item.text;
          store::appendMessage(s);
        }
        store::appendStatus(item.id, Direction::Sent);
        g_msgVersion.fetch_add(1);
        ++sentCount;
      }
      if (i < outbox.size()) {
        store::returnOutbox(std::vector<OutboxItem>(outbox.begin() + static_cast<long>(i), outbox.end()));
        return false;
      }
      return true;
    };

    sendOutbox();
    if (!session) {
      if (sentCount) drain(kAckDrainMs, false);  // routing replies and anything that arrived meanwhile
      break;
    }

    // Live: FromNum notifies when the node has something for us; poll too, in
    // case a notification is missed.
    NimBLERemoteCharacteristic* fromNum = svc->getCharacteristic(kFromNumUuid);
    if (fromNum && fromNum->canNotify()) {
      if (!fromNum->subscribe(true, [](NimBLERemoteCharacteristic*, uint8_t*, size_t, bool) {
            g_fromNumPending.store(true);
          })) {
        LOG_ERR("MESH", "FromNum subscribe failed: polling only");
      }
    }
    setPhase(Phase::Live, "%u new", newMessages);
    logHeap("live");
    uint32_t lastPoll = millis();
    while (!cancel_.load() && !g_linkLost.load() && client->isConnected()) {
      if (millis() - lastTouch_.load() > kSessionIdleMs) {
        LOG_INF("MESH", "session idle: disconnecting");
        break;
      }
      if (g_outboxKick.exchange(false)) {
        sendOutbox();
        setPhase(Phase::Live, "%u new", newMessages);
      }
      if (g_fromNumPending.exchange(false) || millis() - lastPoll > kSessionPollMs) {
        const uint16_t before = newMessages;
        if (!drain(5000, false)) break;
        lastPoll = millis();
        if (newMessages != before) setPhase(Phase::Live, "%u new", newMessages);
      }
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  } while (false);

  setPhase(Phase::Closing);
  // Wait for the link-down event itself, not isConnected(): that turns false as
  // soon as a disconnect starts. Stopping the stack mid-disconnect leaves the
  // one client slot (MAX_CONNECTIONS=1) stuck, and every later connect fails.
  if (connected && !g_linkLost.load()) {
    if (toRadio && client->isConnected()) {
      const size_t n = encodeDisconnect(frame, sizeof frame);
      if (n) toRadio->writeValue(frame, n, false);
    }
    client->disconnect();
    const uint32_t start = millis();
    while (!g_linkLost.load() && millis() - start < kDisconnectWaitMs) vTaskDelay(pdMS_TO_TICKS(20));
    if (!g_linkLost.load()) LOG_ERR("MESH", "no link-down event after %u ms", static_cast<unsigned>(kDisconnectWaitMs));
    vTaskDelay(pdMS_TO_TICKS(100));  // let NimBLE finish its own disconnect bookkeeping
  }
  if (!NimBLEDevice::deleteClient(client)) LOG_ERR("MESH", "client not deleted");
  tearDown();
  delete msg;
  g_pin = 0;

  // A check gets no node list, only live updates: keep the saved list.
  if (configDone && wantNodes && !nodes.empty()) {
    store::saveNodes(nodes);
    state.lastNodesTime = nowSeconds();
  }
  if (configDone && !channels.empty()) store::saveChannels(channels);
  if (!failure) state.lastSyncTime = nowSeconds();
  state.unreadDirect = g_unreadDirect.load();
  state.checkMinutes = g_checkMinutes.load();
  state.sleepCheck = g_sleepCheck.load();
  if (g_chatText.load() != 0xFF) state.chatText = g_chatText.load();  // changed during the session
  if (g_keyboard.load() != 0xFF) state.keyboard = g_keyboard.load();
  store::saveState(state);

  portENTER_CRITICAL(&mux_);
  status_.newMessages = newMessages;
  status_.nodes = static_cast<uint16_t>(nodes.size());
  status_.sent = sentCount;
  portEXIT_CRITICAL(&mux_);
  if (failure) {
    setPhase(Phase::Failed, "%s", failure);
  } else {
    setPhase(Phase::Done, "%u new, %u nodes, %u sent", newMessages, static_cast<unsigned>(nodes.size()), sentCount);
  }
  busy_.store(false);
}

MeshLink& sharedLink() {
  static MeshLink link;
  return link;
}

uint16_t unreadDirect() { return g_unreadDirect.load(); }

uint32_t messagesVersion() { return g_msgVersion.load(); }
void bumpMessagesVersion() { g_msgVersion.fetch_add(1); }

bool queueText(const uint32_t to, const uint8_t channel, const uint32_t replyId, const std::string& text) {
  LinkState state;
  store::loadState(state);
  OutboxItem item;
  item.id = newNonce();
  item.to = to;
  item.channel = channel;
  item.replyId = replyId;
  item.text = text.size() > kMaxPayload ? text.substr(0, kMaxPayload) : text;
  StoredMessage s;
  s.time = nowSeconds();
  s.from = state.myNodeNum;
  s.to = to;
  s.id = item.id;
  s.channel = channel;
  s.dir = Direction::Out;
  s.replyId = replyId;
  s.text = item.text;
  if (!store::appendMessage(s)) return false;
  if (!store::appendOutbox(item)) return false;
  g_msgVersion.fetch_add(1);
  sharedLink().kickOutbox();
  return true;
}

void clearUnreadDirect() {
  if (g_unreadDirect.exchange(0) == 0) return;
  LinkState state;
  store::loadState(state);
  state.unreadDirect = 0;
  store::saveState(state);
}

void setMeshScreenOpen(const bool open) { g_meshScreenOpen.store(open); }

namespace {
bool g_tickStarted = false;
bool g_checkRunning = false;
uint32_t g_nextCheckMs = 0;
uint16_t g_shownUnread = 0;
}  // namespace

uint8_t checkMinutes() { return g_checkMinutes.load(); }

void setCheckMinutes(const uint8_t minutes) {
  g_checkMinutes.store(minutes);
  g_nextCheckMs = millis() + checkIntervalMs();
  LinkState state;
  store::loadState(state);
  state.checkMinutes = minutes;
  state.unreadDirect = g_unreadDirect.load();
  store::saveState(state);
}

bool sleepCheck() { return g_sleepCheck.load(); }

uint8_t chatTextSize() {
  if (g_chatText.load() == 0xFF) {
    LinkState state;
    store::loadState(state);
    g_chatText.store(state.chatText <= 2 ? state.chatText : 0);
  }
  return g_chatText.load();
}

void setChatTextSize(const uint8_t size) {
  g_chatText.store(size <= 2 ? size : 0);
  LinkState state;
  store::loadState(state);
  state.chatText = g_chatText.load();
  state.unreadDirect = g_unreadDirect.load();
  store::saveState(state);
}

bool quickKeyboard() {
  if (g_keyboard.load() == 0xFF) {
    LinkState state;
    store::loadState(state);
    g_keyboard.store(state.keyboard == 1 ? 1 : 0);
  }
  return g_keyboard.load() == 1;
}

void setQuickKeyboard(const bool on) {
  g_keyboard.store(on ? 1 : 0);
  LinkState state;
  store::loadState(state);
  state.keyboard = g_keyboard.load();
  state.unreadDirect = g_unreadDirect.load();
  store::saveState(state);
}

bool chatTextLarge() {
  const uint8_t size = chatTextSize();
  // Default: one step up on the X3 only when the whole UI is not already Large.
  if (size == 0) return gpio.deviceIsX3() && SETTINGS.uiTextSize != CrossPointSettings::UI_TEXT_LARGE;
  return size == 2;
}

void setSleepCheck(const bool on) {
  g_sleepCheck.store(on);
  LinkState state;
  store::loadState(state);
  state.sleepCheck = on;
  state.unreadDirect = g_unreadDirect.load();
  store::saveState(state);
}

void armSleepWake(const uint16_t batteryPercent) {
  LinkState state;
  store::loadState(state);  // the SD copy: this may run before the first main-loop tick
  Peer peer;
  if (!state.sleepCheck || state.checkMinutes == 0 || !store::loadPeer(peer)) return;
  if (batteryPercent < kSleepCheckMinBattery) {
    LOG_INF("MESH", "battery %u%%: no sleep checks", static_cast<unsigned>(batteryPercent));
    return;
  }
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(state.checkMinutes) * 60ULL * 1000000ULL);
  LOG_INF("MESH", "sleep check armed: %u min", static_cast<unsigned>(state.checkMinutes));
}

SleepCheckResult runSleepCheck(bool (*pressed)()) {
  LinkState state;
  store::loadState(state);
  Peer peer;
  if (!state.sleepCheck || !store::loadPeer(peer)) return SleepCheckResult::NotRun;
  g_unreadDirect.store(state.unreadDirect);
  g_checkMinutes.store(state.checkMinutes);
  g_sleepCheck.store(state.sleepCheck);
  const uint16_t before = state.unreadDirect;

  MeshLink& link = sharedLink();
  if (!link.startCheck()) return SleepCheckResult::NotRun;
  const uint32_t start = millis();
  while (link.status().busy) {
    if (pressed && pressed()) {
      LOG_INF("MESH", "sleep check interrupted by the power button");
      link.shutdown(5000);
      return SleepCheckResult::Interrupted;
    }
    if (millis() - start > kSleepCheckTimeoutMs) {
      LOG_ERR("MESH", "sleep check timed out");
      link.shutdown(5000);
      return SleepCheckResult::NoNews;
    }
    delay(50);
  }
  LOG_INF("MESH", "sleep check: %s", link.status().detail);
  return g_unreadDirect.load() > before ? SleepCheckResult::NewDirect : SleepCheckResult::NoNews;
}

bool backgroundBusy() { return g_checkRunning; }

bool linkHoldsCpu() { return sharedLink().working(); }

bool backgroundTick() {
  const uint32_t now = millis();
  if (!g_tickStarted) {
    g_tickStarted = true;
    LinkState state;
    if (store::loadState(state)) {
      g_unreadDirect.store(state.unreadDirect);
      g_checkMinutes.store(state.checkMinutes);
      g_sleepCheck.store(state.sleepCheck);
    }
    g_shownUnread = g_unreadDirect.load();
    g_nextCheckMs = now + kFirstCheckDelayMs;
    return g_shownUnread != 0;
  }

  MeshLink& link = sharedLink();
  if (g_checkRunning) {
    if (link.status().busy) return false;
    g_checkRunning = false;
    g_nextCheckMs = now + checkIntervalMs();
    LOG_INF("MESH", "background check: %s", link.status().detail);
  }

  bool changed = false;
  const uint16_t unread = g_unreadDirect.load();
  if (unread != g_shownUnread) {
    g_shownUnread = unread;
    changed = true;
  }

  if (g_meshScreenOpen.load() || g_checkMinutes.load() == 0) {
    // The Mesh screens sync on their own; count the interval from leaving them.
    g_nextCheckMs = now + checkIntervalMs();
    return changed;
  }
  if (static_cast<int32_t>(now - g_nextCheckMs) < 0 || link.status().busy) return changed;

  Peer peer;
  if (!store::loadPeer(peer)) {
    g_nextCheckMs = now + checkIntervalMs();
    return changed;
  }
  const bleturner::Status turner = bleturner::status();
  if (bleturner::holdsHeap() || turner.running || turner.starting || turner.connecting) {
    g_nextCheckMs = now + kRetryDelayMs;
    return changed;
  }
  if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < kMinInternalBlock) {
    LOG_INF("MESH", "background check postponed: internal RAM short");
    g_nextCheckMs = now + kRetryDelayMs;
    return changed;
  }
  if (link.startCheck()) {
    g_checkRunning = true;
    logHeap("check start");
  } else {
    g_nextCheckMs = now + kRetryDelayMs;
  }
  return changed;
}

}  // namespace mesh

#endif  // CROSSPOINT_MESH
