// board_select_shim.cpp -- host harness for platform/board_select.cpp:
// two stub boards that answer distinct values, so a test can see which
// one the runtime selection dispatched to.
#include "platform/board_impl.h"

namespace diffDrive {

namespace {
class StubMotor : public DiffDrive::Motor {
 public:
  explicit StubMotor(bool on) : on_(on) {}
  void begin() override {}
  void requestSample() override {}
  void setDuty(float) override {}
  void emergencyStop() override {}
  void tick(uint64_t) override {}
  float position() const override { return 0.0f; }
  float velocity() const override { return 0.0f; }
  float appliedDuty() const override { return 0.0f; }
  bool connected() const override { return on_; }
  uint64_t sampleTime() const override { return 0; }
  void rebaseline() override {}
  bool wedged() const override { return false; }
  bool wedgeSuspect() const override { return false; }

 private:
  bool on_;
};
StubMotor gMotor{true};
}  // namespace

#define STUB_BOARD(ns, diag)                                               \
  namespace ns {                                                           \
  BoardMotors boardMotors() { return BoardMotors{gMotor, gMotor}; }        \
  DiffDrive::PositionMotor* boardPositionMotor(int) { return nullptr; }    \
  MotorWiring boardWiring(int) { return MotorWiring{1, 1}; }               \
  void boardConfigureWiring(int, uint8_t, int8_t) {}                       \
  int boardDiagValue(int) { return diag; }                                 \
  WheelCommandTap* boardWheelCommandTap() { return nullptr; }              \
  GyroSource* boardGyro() { return nullptr; }                              \
  int boardLineBits() { return 0; }                                        \
  int boardLineGrey(int) { return 0; }                                     \
  int boardSpeedPath() { return 0; }                                       \
  bool boardSetSpeedPath(int) { return true; }                             \
  int boardOnboardMode() { return 0; }                                     \
  bool boardSetOnboardMode(int) { return true; }                           \
  float boardOnboardFloor() { return 0.0f; }                               \
  bool boardSetOnboardFloor(float) { return true; }                        \
  void emergencyMotorStop() {}                                             \
  }

STUB_BOARD(nezha, 111)
STUB_BOARD(cutebot, 222)

}  // namespace diffDrive

extern "C" {
int bsSelect(int kind) { return diffDrive::selectBoard(kind) ? 1 : 0; }
int bsActive() { return diffDrive::activeBoard(); }
int bsHasWifi() { return diffDrive::boardHasWifi() ? 1 : 0; }
int bsSelected() { return diffDrive::boardSelected() ? 1 : 0; }
int bsDiag() { return diffDrive::boardDiagValue(0); }
int bsMotorsConnected() {
  return diffDrive::boardMotors().left.connected() ? 1 : 0;
}
const char* bsRole() { return diffDrive::boardRoleName(); }
}
