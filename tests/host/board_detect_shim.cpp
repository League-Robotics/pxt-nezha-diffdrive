// board_detect_shim.cpp -- a scripted 0x10 slave for board_detect.cpp.
// Each of the two version queries has its own canned reply; any other
// frame is counted, because detection must never send one. As on the real
// Nezha, a Cutebot query makes the next Nezha query read back zeros.
#include <cstring>

#include "platform/board_detect.h"

namespace {

class ScriptedBus : public diffDrive::I2CBus {
 public:
  uint8_t nezha[3] = {0, 0, 0};
  uint8_t cutebot[3] = {0, 0, 0};
  bool ack = true;
  bool readable = true;
  int calls = 0;
  int strays = 0;
  int cutebotAsked = 0;
  bool spoiled = false;

  int write(uint16_t address, const uint8_t* data, int len) override {
    ++calls;
    if (!ack) return -1;
    static const uint8_t n[] = {0xFF, 0xF9, 0, 0, 0x88, 0, 0, 0};
    static const uint8_t c[] = {0xFF, 0xF9, 0xA0, 0x01, 0x00};
    selected_ = nullptr;
    if (address == 0x20 && len == 8 && !std::memcmp(data, n, 8)) {
      if (!spoiled) selected_ = nezha;
      spoiled = false;
    } else if (address == 0x20 && len == 5 && !std::memcmp(data, c, 5)) {
      selected_ = cutebot;
      spoiled = true;
      ++cutebotAsked;
    } else {
      ++strays;
    }
    return 0;
  }
  int read(uint16_t, uint8_t* data, int len) override {
    ++calls;
    if (!readable) return -1;
    for (int i = 0; i < len; ++i)
      data[i] = selected_ != nullptr && i < 3 ? selected_[i] : 0;
    return 0;
  }

 private:
  const uint8_t* selected_ = nullptr;
};

ScriptedBus gBus;
void noSettle() {}

}  // namespace

extern "C" {
void bdReset(const uint8_t* nezha, const uint8_t* cutebot, int ack,
             int readable) {
  gBus = ScriptedBus();
  std::memcpy(gBus.nezha, nezha, 3);
  std::memcpy(gBus.cutebot, cutebot, 3);
  gBus.ack = ack != 0;
  gBus.readable = readable != 0;
}
int bdDetect() { return diffDrive::detectMotorBoard(gBus, &noSettle); }
int bdCalls() { return gBus.calls; }
void bdSpoil() { gBus.spoiled = true; }
int bdCutebotAsked() { return gBus.cutebotAsked; }
int bdStrays() { return gBus.strays; }
}
