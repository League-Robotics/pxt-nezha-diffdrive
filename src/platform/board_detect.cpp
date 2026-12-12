// board_detect.cpp -- see board_detect.h.
#include "board_detect.h"

#include "board.h"

#ifndef DIFFDRIVE_HOST_BUILD
#include "pxt.h"
#endif

namespace diffDrive {

namespace {

constexpr uint16_t kAddress = 0x10 << 1;
constexpr int kVersionLen = 3;
constexpr int kMaxQueryLen = 8;

const uint8_t kNezhaVersion[] = {0xFF, 0xF9, 0x00, 0x00,
                                 0x88, 0x00, 0x00, 0x00};
const uint8_t kCutebotVersion[] = {0xFF, 0xF9, 0xA0, 0x01, 0x00};

// All-zero is the other board's answer; all-FF is a bus nobody drives.
bool isVersion(const uint8_t* v) {
  const bool zero = v[0] == 0x00 && v[1] == 0x00 && v[2] == 0x00;
  const bool floating = v[0] == 0xFF && v[1] == 0xFF && v[2] == 0xFF;
  return !zero && !floating;
}

// False when the board did not ACK. `answered` is whether it gave a version.
bool ask(I2CBus& bus, const uint8_t* query, int len, void (*settle)(),
         bool* answered) {
  *answered = false;
  // The queries are constants in flash; the bus can only send from RAM
  // (i2c_bus.h).
  uint8_t frame[kMaxQueryLen];
  for (int i = 0; i < len; ++i) frame[i] = query[i];
  if (bus.write(kAddress, frame, len) != 0) return false;
  settle();
  uint8_t version[kVersionLen] = {0, 0, 0};
  if (bus.read(kAddress, version, kVersionLen) != 0) return false;
  *answered = isVersion(version);
  return true;
}

}  // namespace

int detectMotorBoard(I2CBus& bus, void (*settle)()) {
  bool answered = false;
  // Stop at the first failure: on a stuck bus each call can take ~11 s.
  // Twice, because the Cutebot query below spoils a Nezha's next reply
  // (board_detect.h): one earlier sweep would otherwise hide it for good.
  for (int i = 0; i < 2; ++i) {
    if (!ask(bus, kNezhaVersion, sizeof(kNezhaVersion), settle, &answered))
      return kMotorBoardAbsent;
    if (answered) return DIFFDRIVE_BOARD_NEZHA;
    settle();
  }
  if (!ask(bus, kCutebotVersion, sizeof(kCutebotVersion), settle, &answered))
    return kMotorBoardAbsent;
  return answered ? DIFFDRIVE_BOARD_CUTEBOT_PRO : kMotorBoardUnknown;
}

#ifndef DIFFDRIVE_HOST_BUILD

namespace {

constexpr uint32_t kSettle = 4000;       // [us]
constexpr uint32_t kRetryGap = 20000;    // [us]
constexpr uint64_t kStalled = 200000;    // [us] a healthy sweep takes ~25 ms
constexpr uint64_t kFirstBackOff = 1000000;   // [us]
constexpr uint64_t kLongestBackOff = 60000000;  // [us]

uint64_t quietUntil = 0;           // [us]
uint64_t backOff = kFirstBackOff;  // [us] doubles on each stall in a row

// Busy-waits: a fiber_sleep here would let another fiber in mid-probe.
void settleWait() { target_wait_us(kSettle); }

int sweep() {
  const uint64_t start = system_timer_current_time_us();
  if (start < quietUntil || !defaultI2CBusFree()) return kMotorBoardAbsent;
  const int found = detectMotorBoard(defaultI2CBus(), &settleWait);
  const uint64_t end = system_timer_current_time_us();
  if (end - start > kStalled) {
    quietUntil = end + backOff;
    backOff = backOff * 2 < kLongestBackOff ? backOff * 2 : kLongestBackOff;
  } else {
    backOff = kFirstBackOff;
  }
  return found;
}

}  // namespace

int probeMotorBoard(int attempts) {
  int found = kMotorBoardAbsent;
  for (int i = 0; i < attempts; ++i) {
    if (i > 0) target_wait_us(kRetryGap);
    found = sweep();
    if (found > kMotorBoardUnknown) break;
  }
  return found;
}

bool motorBoardAppeared() {
  static int previous = kMotorBoardAbsent;
  const int found = sweep();
  const bool steady = found > kMotorBoardUnknown && found == previous;
  previous = found;
  return steady;
}

#endif  // DIFFDRIVE_HOST_BUILD

}  // namespace diffDrive
