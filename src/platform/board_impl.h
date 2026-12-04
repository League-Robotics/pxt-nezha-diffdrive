// board_impl.h -- each board's own implementation of board.h's API,
// one namespace per board. board_select.cpp dispatches board.h's
// free functions to whichever namespace this boot selected; nothing
// else includes this header.
#pragma once

#include "board.h"
#include "gyro_source.h"

#define DIFFDRIVE_BOARD_IMPL_API                                   \
  BoardMotors boardMotors();                                       \
  DiffDrive::PositionMotor* boardPositionMotor(int side);          \
  MotorWiring boardWiring(int side);                               \
  void boardConfigureWiring(int side, uint8_t port, int8_t sign);  \
  int boardDiagValue(int ordinal);                                 \
  WheelCommandTap* boardWheelCommandTap();                         \
  GyroSource* boardGyro();                                         \
  int boardLineBits();                                             \
  int boardLineGrey(int channel);                                  \
  int boardSpeedPath();                                            \
  bool boardSetSpeedPath(int path);                                \
  int boardOnboardMode();                                          \
  bool boardSetOnboardMode(int mode);                              \
  float boardOnboardFloor();                                       \
  bool boardSetOnboardFloor(float floor);                          \
  /* Zeroes every motor this board can drive, from a fault handler: \
     no object, fiber or scheduler state may be touched. */         \
  void emergencyMotorStop();

namespace diffDrive {
namespace nezha { DIFFDRIVE_BOARD_IMPL_API }
namespace cutebot { DIFFDRIVE_BOARD_IMPL_API }
}  // namespace diffDrive
