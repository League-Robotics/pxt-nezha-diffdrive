// board_select.cpp -- runtime board selection (board.h).
//
// The first time anything asks which board is active, this asks the
// motor board itself (board_detect.h), latches the answer for the rest
// of the boot, and forwards every board.h hook to the
// selected board's namespace (board_impl.h). With no board selected
// (DIFFDRIVE_BOARD_NONE) the hooks answer from NoBoard below: two inert
// motors that never touch the bus, so an unconfigured robot cannot push
// a Nezha frame into a Cutebot Pro or the reverse.
//
// Host-compilable: the dispatch and NoBoard need nothing from pxt.h.
// Only the extern "C" fault-context stop below is target-only, like the
// board files' own emergency-stop frames.
#include "board_impl.h"

#include "board_detect.h"

namespace diffDrive {

namespace {

// Used only when a motor board is there but does not say which it is.
int requestedBoard = DIFFDRIVE_BOARD;
int active = DIFFDRIVE_BOARD_NONE;
bool latched = false;
bool detected = false;

// Covers a motor board that boots a little slower than the micro:bit.
constexpr int kBootAttempts = 8;

bool knownBoard(int kind) {
  return kind == DIFFDRIVE_BOARD_NEZHA || kind == DIFFDRIVE_BOARD_CUTEBOT_PRO;
}

// A motor that is not there: no bus traffic, never connected, never
// moves. The kernel sees connL=0/connR=0; motion is refused at the wire
// before it gets this far.
class NoMotor : public DiffDrive::Motor {
 public:
  void begin() override {}
  void requestSample() override {}
  void setDuty(float) override {}
  void emergencyStop() override {}
  void tick(uint64_t) override {}
  float position() const override { return 0.0f; }
  float velocity() const override { return 0.0f; }
  float appliedDuty() const override { return 0.0f; }
  bool connected() const override { return false; }
  uint64_t sampleTime() const override { return 0; }
  void rebaseline() override {}
  bool wedged() const override { return false; }
  bool wedgeSuspect() const override { return false; }
};

struct NoBoard {
  NoMotor left;
  NoMotor right;
};

NoBoard& noBoard() {
  static NoBoard instance;
  return instance;
}

}  // namespace

bool selectBoard(int kind) {
  if (latched || !knownBoard(kind)) return false;
  requestedBoard = kind;
  return true;
}

int activeBoard() {
  if (latched) return active;
  // probeMotorBoard() never yields, so no other fiber can get here while
  // the answer is still being worked out.
  latched = true;
  const int found = probeMotorBoard(kBootAttempts);
  detected = knownBoard(found);
  if (detected) {
    active = found;
  } else if (found == kMotorBoardUnknown) {
    active = requestedBoard;
  }
  return active;
}

bool boardDetected() {
  activeBoard();
  return detected;
}

bool boardSelected() { return knownBoard(activeBoard()); }

bool boardHasWifi() { return activeBoard() != DIFFDRIVE_BOARD_CUTEBOT_PRO; }

int bakedBoard() { return DIFFDRIVE_BOARD; }

const char* boardRoleName() {
  switch (activeBoard()) {
    case DIFFDRIVE_BOARD_NEZHA: return "NEZHA2";
    case DIFFDRIVE_BOARD_CUTEBOT_PRO: return "CUTEBOTPRO";
  }
  return "NOBOT";
}

// Each hook: the Nezha board, the Cutebot Pro, or NoBoard's answer.
#define DIFFDRIVE_BOARD_DISPATCH(call, none)                 \
  switch (activeBoard()) {                                   \
    case DIFFDRIVE_BOARD_NEZHA: return nezha::call;          \
    case DIFFDRIVE_BOARD_CUTEBOT_PRO: return cutebot::call;  \
  }                                                          \
  return none;

BoardMotors boardMotors() {
  NoBoard& n = noBoard();
  DIFFDRIVE_BOARD_DISPATCH(boardMotors(), (BoardMotors{n.left, n.right}))
}

DiffDrive::PositionMotor* boardPositionMotor(int side) {
  DIFFDRIVE_BOARD_DISPATCH(boardPositionMotor(side), nullptr)
}

MotorWiring boardWiring(int side) {
  DIFFDRIVE_BOARD_DISPATCH(boardWiring(side), (MotorWiring{0, 0}))
}

void boardConfigureWiring(int side, uint8_t port, int8_t sign) {
  DIFFDRIVE_BOARD_DISPATCH(boardConfigureWiring(side, port, sign), )
}

int boardDiagValue(int ordinal) {
  DIFFDRIVE_BOARD_DISPATCH(boardDiagValue(ordinal), 0)
}

WheelCommandTap* boardWheelCommandTap() {
  DIFFDRIVE_BOARD_DISPATCH(boardWheelCommandTap(), nullptr)
}

GyroSource* boardGyro() { DIFFDRIVE_BOARD_DISPATCH(boardGyro(), nullptr) }

int boardSpeedPath() { DIFFDRIVE_BOARD_DISPATCH(boardSpeedPath(), 0) }

bool boardSetSpeedPath(int path) {
  DIFFDRIVE_BOARD_DISPATCH(boardSetSpeedPath(path), false)
}

int boardOnboardMode() { DIFFDRIVE_BOARD_DISPATCH(boardOnboardMode(), 0) }

bool boardSetOnboardMode(int mode) {
  DIFFDRIVE_BOARD_DISPATCH(boardSetOnboardMode(mode), false)
}

float boardOnboardFloor() {
  DIFFDRIVE_BOARD_DISPATCH(boardOnboardFloor(), 0.0f)
}

bool boardSetOnboardFloor(float floor) {
  DIFFDRIVE_BOARD_DISPATCH(boardSetOnboardFloor(floor), false)
}

#ifndef DIFFDRIVE_HOST_BUILD

int boardLineBits() { DIFFDRIVE_BOARD_DISPATCH(boardLineBits(), -1) }

int boardLineGrey(int channel) {
  DIFFDRIVE_BOARD_DISPATCH(boardLineGrey(channel), -1)
}

#endif  // DIFFDRIVE_HOST_BUILD

#undef DIFFDRIVE_BOARD_DISPATCH

}  // namespace diffDrive

#ifndef DIFFDRIVE_HOST_BUILD

// The fault handlers' stop (nezha_port.cpp). Reads only the latched
// integer -- no probe, no object -- and sends nothing when no board is
// selected: with no driver constructed, no motor was ever started.
extern "C" void diffdrive_emergency_motor_stop() {
  switch (diffDrive::active) {
    case DIFFDRIVE_BOARD_NEZHA: diffDrive::nezha::emergencyMotorStop(); break;
    case DIFFDRIVE_BOARD_CUTEBOT_PRO:
      diffDrive::cutebot::emergencyMotorStop();
      break;
  }
}

#endif  // DIFFDRIVE_HOST_BUILD
