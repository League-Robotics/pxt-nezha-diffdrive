// board_detect.h -- which motor board is this micro:bit plugged into?
//
// Both boards answer at I2C address 0x10, and each ACKs the other's
// frames and then reads back zeros, so neither an ACK nor a clean read
// says which one is there. Each does have its own version query, and
// only the right board answers it with a version. MEASURED 2026-12-11,
// query-only probe, each query repeated in different orders:
//
//                              zozut (Nezha)   zetuv (Cutebot Pro)
//   FF F9 00 00 88 00 00 00    01 00 03        00 00 00
//   FF F9 A0 01 00             00 00 00        02 00 01
//
// Both are reads: neither frame can move a motor on either board.
//
// Order matters. After the Cutebot query a Nezha answers its own next
// version query with zeros, however long the wait, and the one after that
// correctly (zozut, same day, every time). So the Nezha is asked first,
// twice, and once it answers the Cutebot query is not sent at all: that
// would spoil the driver's first encoder read.
#pragma once

#include "i2c_bus.h"

namespace diffDrive {

// What the bus says. The two boards' values are DIFFDRIVE_BOARD_*.
constexpr int kMotorBoardAbsent = -1;   // nothing ACKs at 0x10 (no power)
constexpr int kMotorBoardUnknown = 0;   // something ACKs, no version read

// One sweep: asks the Nezha, then the Cutebot Pro. `settle` waits out the few ms
// between a query and its read. It must not yield the fiber: the caller
// relies on detection being atomic (board_select.cpp activeBoard()).
int detectMotorBoard(I2CBus& bus, void (*settle)());

// Sweeps the robot's own bus up to `attempts` times, stopping at the
// first board recognised. Never yields. Target-only; a host harness that
// links board_select.cpp defines its own.
int probeMotorBoard(int attempts);

// For a robot that booted with no motor board: call about once a second.
// True once the same board has answered two calls running, i.e. the
// chassis has been switched on and a restart will find it. Never starts a
// transaction on a bus whose lines are held low, and pauses after one that
// stalls anyway (a stuck CODAL transaction blocks for ~11 s): 1 s at
// first, since switching the chassis on can stall a single sweep, then
// doubling to a minute while the stalls go on.
bool motorBoardAppeared();

}  // namespace diffDrive
