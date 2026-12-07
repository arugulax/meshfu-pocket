#pragma once

// On-demand Bluetooth link to a Meshtastic node. Each job brings the NimBLE
// stack up on its own worker task, does its work, and tears the stack down
// again, so no radio memory is held between syncs.
//
// Jobs:
//   scan  - list nearby Meshtastic nodes (advertising the Meshtastic service)
//   sync  - connect to the saved peer (pairing with a PIN on first use), download
//           node list, channels and queued messages, send the outbox, disconnect
//
// All public methods run on the main loop. The worker reports through the
// status snapshot; it writes to the SD card only through MeshStore.

#include <freertos/FreeRTOS.h>

#include <atomic>
#include <cstdint>

#include <string>

#include "MeshStore.h"

namespace mesh {

enum class Phase : uint8_t {
  Idle,
  Starting,
  Scanning,
  Connecting,
  Pairing,
  Downloading,
  Sending,
  Live,  // session: connected, messages arrive as they come
  Closing,
  Done,
  Failed,
};

const char* phaseLabel(Phase phase);

struct ScanHit {
  char addr[18];
  uint8_t addrType;
  int8_t rssi;
  char name[33];
};

struct LinkStatus {
  Phase phase = Phase::Idle;
  bool busy = false;
  char detail[72] = {};
  uint16_t newMessages = 0;
  uint16_t nodes = 0;
  uint16_t sent = 0;
  uint16_t scanHits = 0;
};

class MeshLink {
 public:
  static constexpr int kMaxScanHits = 8;

  // Start a scan job. False if a job is running or the task could not start.
  bool startScan();
  // Start a sync with the saved peer. pin: the node's 6-digit Bluetooth PIN,
  // only needed the first time (before a bond exists); 0 = none.
  // freshPair: drop any old bond with the peer first (pairing a node again).
  bool startSync(uint32_t pin = 0, bool freshPair = false);
  // Background check: like a sync, but the node skips its node list (seconds,
  // not tens of seconds) and the worker runs at low priority. Bonded peer only.
  bool startCheck();
  // Live session for the Mesh screens: connect, catch up (full node list when
  // the saved one is over a day old), then stay connected, sending queued
  // messages at once and reading new ones as the node announces them. Ends on
  // cancel(), link loss, or kSessionIdleMs without touch().
  bool startSession();
  // The user did something on a Mesh screen: keeps a session open.
  void touch();
  // A message was queued: send it now if a session is up.
  void kickOutbox();
  // Ask the running job to stop early. It still tears the stack down.
  void cancel();
  // Wait until no job runs (cancelling it). False on timeout.
  bool shutdown(uint32_t timeoutMs);

  LinkStatus status() const;
  // True from job start until Bluetooth is shut down again.
  bool working() const { return busy_.load(); }
  // Copy of scan hit i (valid after a scan job finished).
  bool scanHit(int i, ScanHit& out) const;

  // --- worker side (public for the task trampolines) ---
  void runScan();
  void runSync();

 private:
  bool startJob(void (*fn)(void*), const char* name, UBaseType_t priority);
  void setPhase(Phase phase, const char* fmt = nullptr, ...);
  bool bringUp();
  void tearDown();

  std::atomic<bool> busy_{false};
  std::atomic<bool> cancel_{false};
  std::atomic<uint32_t> pin_{0};
  std::atomic<bool> freshPair_{false};
  std::atomic<bool> quick_{false};
  std::atomic<bool> session_{false};
  std::atomic<uint32_t> lastTouch_{0};
  mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  LinkStatus status_{};
  ScanHit hits_[kMaxScanHits]{};
  int hitCount_ = 0;
};

// The one link used by the Mesh screens and the background check.
MeshLink& sharedLink();

// Changes whenever the message log gains a line (new message, send status).
// Screens poll it and reload when it moves.
uint32_t messagesVersion();
void bumpMessagesVersion();

// Queue a text for sending and record it in the log at once (shown as queued).
// to = kBroadcast for a channel. Returns false if the card write failed.
bool queueText(uint32_t to, uint8_t channel, uint32_t replyId, const std::string& text);

// Unread direct messages, for the envelope in the screen header. Cheap: no SD
// access, safe to call while drawing.
uint16_t unreadDirect();
// The Messages screen was opened: clear the count and save it.
void clearUnreadDirect();

// Mesh screens open: they sync themselves, so the background timer waits.
void setMeshScreenOpen(bool open);

// Background check interval, the user's choice: one of kCheckChoices (0 = off).
constexpr uint8_t kCheckChoices[] = {0, 5, 15, 30, 60};
uint8_t checkMinutes();
// Save a new interval; the next check is counted from now.
void setCheckMinutes(uint8_t minutes);

// Also wake from sleep at the check interval to check (user choice, off by default).
bool sleepCheck();
void setSleepCheck(bool on);

// Chat text size (Mesh settings). 0 = device default (large on the X3, whose
// panel is small for its pixel count), 1 = normal, 2 = large.
uint8_t chatTextSize();
void setChatTextSize(uint8_t size);
// The size the chat screen should use now, the device default resolved.
bool chatTextLarge();
// Button-only typing in chats: true = quick keyboard (two presses per letter),
// false = the QWERTY grid.
bool quickKeyboard();
void setQuickKeyboard(bool on);

// Called just before deep sleep: arms a timer wake at the check interval when
// sleep checks are on, a node is paired and the battery is at least 20%.
void armSleepWake(uint16_t batteryPercent);

enum class SleepCheckResult : uint8_t { NotRun, NoNews, NewDirect, Interrupted };
// Called at boot after a timer wake: runs one check and waits for it (up to
// two minutes). Interrupted when pressed() reports the power button.
SleepCheckResult runSleepCheck(bool (*pressed)());

// Main-loop hook. At the user's interval while a node is paired and the device is awake it starts a
// background check, unless a Mesh screen is open, the page-turner remote holds
// Bluetooth, or internal RAM is short. Returns true when the unread count
// changed and the screen should be redrawn.
bool backgroundTick();
// True while a background check runs (keeps the device from sleeping mid-link).
bool backgroundBusy();
// True while Bluetooth is up. The main loop must then not drop the CPU to its
// idle clock: on the X3 that is 10 MHz, and the ESP32-C3 radio needs 80 MHz
// or more (starting it while idle hung the reader).
bool linkHoldsCpu();

}  // namespace mesh
