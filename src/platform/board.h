// board.h -- the board-composition seam, selected at RUNTIME.
//
// One firmware image carries both board drivers (board_nezha.cpp,
// board_cutebot.cpp); which one drives the robot is decided once per
// boot, the first time anything asks for the board (shims.cpp's
// ensure() constructing Rig). Until then selectBoard() may change the
// request; after it, the selection is latched for the life of the
// process, because Rig binds to that board's motor pair by reference.
//
// How the board is decided, highest first:
//   1. the motor board's own answer (board_detect.h). It outranks any
//      setting because a setting travels with the micro:bit when it is
//      moved to another chassis, and then is wrong;
//   2. if a motor board is there but gives no version: the board stored
//      in flash (`#board`, blocks/boardstore.ts, set with `_boardset`),
//      else the build's bake (DIFFDRIVE_BOARD, rewritten by
//      tools/make_deploy.py from geometry.firmware_bake.board);
//   3. no motor board (chassis switched off, or none): NONE. No motor
//      driver is constructed and every wire motion verb is refused with
//      ERR_NOT_CONFIGURED (err 8). Protocol keeps looking and restarts
//      the micro:bit when one is switched on.
//
// Until 2026-12 this was a compile-time literal with an #if around
// each board file, and the fleet's generic hex was a Nezha build that
// silently stalled every move on a Cutebot Pro.
#pragma once

#include "../core/diffdrive.h"
#include "../core/motor_wiring.h"
#include "../core/position_motor.h"
#include "../motion/wheel_command_tap.h"

#define DIFFDRIVE_BOARD_NONE 0
#define DIFFDRIVE_BOARD_NEZHA 1
#define DIFFDRIVE_BOARD_CUTEBOT_PRO 2

// The build's default board; make_deploy.py rewrites this one line.
#ifndef DIFFDRIVE_BOARD
#define DIFFDRIVE_BOARD DIFFDRIVE_BOARD_NONE
#endif

namespace diffDrive {

// ---- runtime selection (board_select.cpp) -------------------------------

// Asks for `kind` (a DIFFDRIVE_BOARD_* value) as the board to assume when
// the motor board does not identify itself. False when `kind` is not a known board or the selection has already
// latched; the request then changes nothing.
bool selectBoard(int kind);

// This boot's board. The first call asks the motor board (~15 ms, up to
// ~200 ms when none answers) and latches the result.
int activeBoard();

// True when the motor board identified itself, rather than the board
// coming from a setting.
bool boardDetected();

// True once a real board (not NONE) is active. Wire motion verbs refuse
// with ERR_NOT_CONFIGURED while this is false.
bool boardSelected();

// False when the active board has nowhere to plug the WiFi module in
// (Cutebot Pro): Protocol then never brings the link up, whatever the
// program asked for. True with no board selected, so a Nezha whose board
// has not been stored yet keeps its WiFi.
bool boardHasWifi();

// The board the build baked (DIFFDRIVE_BOARD), whatever was selected.
int bakedBoard();

// The composed board's motor pair. Owned by the board's own singleton
// (board_nezha.cpp's NezhaBoard, board_cutebot.cpp's own equivalent),
// constructed lazily on first call, living for the process's whole
// lifetime -- the same lazy-singleton shape shims.cpp's own Rig/
// ensure() already uses. Rig::left/right (shims.cpp) bind to these
// references once, at Rig's own construction, in place of declaring
// concrete NezhaMotorPort members directly.
struct BoardMotors {
  DiffDrive::Motor& left;
  DiffDrive::Motor& right;
};

// Constructs (on first call) and returns this build's motor pair.
BoardMotors boardMotors();

// The side's built-in position move or nullptr when the
// composed board's port has none (Cutebot Pro). side: 0 = left, 1 = right.
// shims.cpp's ensure() hands both to MotionEngine::setPositionMotors().
DiffDrive::PositionMotor* boardPositionMotor(int side);

// Which physical port/sign one side of the composed board is
// currently wired to, and applying a change to it -- the two halves
// `configure motor` needs (shims.cpp's configureMotor()) that only the
// composed board's own concrete port type can answer, since
// DiffDrive::Motor itself carries no notion of "port". side: 0 = left,
// 1 = right. The wiring DECISION (is this a swap, does the pair end up
// sharing a port) stays entirely in motor_wiring.h's
// applyWiringRequest() -- these two hooks only let a board-agnostic
// caller read and apply the result against whichever concrete port
// type this build composed.
MotorWiring boardWiring(int side);
void boardConfigureWiring(int side, uint8_t port, int8_t sign);

// diagValue() ordinals 21/22/23/24/27/35-40 (shims.cpp) -- Nezha-only
// counters and wiring readbacks that used to read `ensure().left`/
// `.right` directly as a NezhaMotorPort. A board with no meaning for a
// given ordinal answers 0, matching diagValue()'s own existing
// default; see board_nezha.cpp's own doc comment for the Nezha
// mapping, factored into nezha_port.h's host-testable
// nezhaBoardDiagValue() so it is provable without a live board.
int boardDiagValue(int ordinal);

// The role string HELLO's banner reports for the active board
// (comms/protocol.cpp): "NEZHA2", "CUTEBOTPRO", or "NOBOT".
const char* boardRoleName();

// The optional WheelCommandTap this board installs on MotionEngine --
// shims.cpp's ensure() calls this once, right after constructing Rig,
// and forwards the result straight to `engine.setWheelCommandTap()`. A
// board with no use for the shaped setpoint (Nezha, forever) returns
// nullptr, which MotionEngine already treats as "no tap installed" --
// byte-identical to before this hook existed. Constructed lazily
// alongside boardMotors()'s own singleton; see each board's own
// definition.
WheelCommandTap* boardWheelCommandTap();

// The board's own gyro, or nullptr when it has none. Cutebot Pro V2.1+
// carries one behind its 0x10 MCU (cutebot_port.h CutebotGyro); Nezha
// has none. Probed once on the first call, which must hold the bus guard
// (shims.cpp's attachSensors()).
class GyroSource;
GyroSource* boardGyro();

// Hybrid actuation config (comms/config_fields.h ordinals 43/44): the
// mode (0 off / 1 threshold-with-hysteresis / 2 plateau-only) and floor
// [mm/s] CutebotActuationPolicy reads each cycle. Meaningless on a
// board with no onboard loop -- board_nezha.cpp's
// own implementation reports mode 0 / floor 0 on GET and refuses every
// SET (returns false), which shims.cpp's config accessors treat as a
// silent no-op, the same "ignored, not erred" shape every other
// out-of-range wire SET in this codebase gets. `SET onboard_pid 0`
// still always ACKS on every board -- refusing the WIRE command is not
// the same as refusing to store a value nothing on this board reads.
// The four-channel line sensor, read under the caller's BusGuard
// (shims.cpp's lineSensorBits()). Bit i set = channel i sees the line,
// channel 0 on the robot's left. Nezha: the PlanetX Trackbit at 0x1A.
// Cutebot Pro: the built-in sensor behind the 0x10 MCU (cmd 0x60 [0]),
// which shares that MCU's select->read state with the encoders, so it
// must never be read outside the guard. -1 when the read fails.
int boardLineBits();

// One line-sensor channel's grey level, 0..255; -1 when the board has
// no such read (Nezha) or the read fails.
int boardLineGrey(int channel);

// speed_path (config ordinal 53): 0 = 0x60 duty, 1 = 0x77 +
// 0x70 mode 3. Applies to both Nezha ports; a board with no such path
// (Cutebot Pro) reads back 0 and refuses (returns false) every SET.
int boardSpeedPath();
bool boardSetSpeedPath(int path);

int boardOnboardMode();
bool boardSetOnboardMode(int mode);
float boardOnboardFloor();
bool boardSetOnboardFloor(float floor);

}  // namespace diffDrive
