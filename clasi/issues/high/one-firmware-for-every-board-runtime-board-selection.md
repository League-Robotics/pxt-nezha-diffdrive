# One firmware for every board: runtime board selection

**Found**: 2026-12-03, on zozut (Cutebot Pro chassis).

## What happens

The board (Nezha vs Cutebot Pro) is a compile-time literal,
`DIFFDRIVE_BOARD` in `src/platform/board.h`, baked by
`tools/make_deploy.py` from `geometry.firmware_bake.board`. The fleet's
generic robot release (`League-Robotics/pxt-nezbot`, the hex
robot-console's "Flash robot firmware" button flashes) is a NEZHA build.
Flashed onto a Cutebot Pro it boots, answers the whole wire protocol and
reports `connL=1 connR=1`, but `i2cf` climbs nearly every control cycle
(26 faults in 32 cycles) and every motion verb ends `reason=stall`.
Nothing tells the operator the board type is wrong.

zozut (pxt-nezbot 1116, Nezha build) failed this way on every Cutebot Pro
tried; zetuv (make_deploy build, `board: cutebot-pro`, 1006) worked on all
of them, which first looked like a 1006→1116 regression. Rebuilding zozut
with `make_deploy --robot zozut` and `board: cutebot-pro` fixed it
(`i2cf=0`, moves end `reason=timeout`). The stakeholder flashes boards
constantly and wants this mix-up made impossible: one hex anything can
flash.

## Proposed resolution (stakeholder-approved direction, 2026-12-03)

Make the board a runtime selection inside a single universal build.

1. **Runtime board dispatch.** Both board drivers are already compiled
   (`board_nezha.cpp`, `board_cutebot.cpp`, each under `#if`); the board
   API in `board.h` is ~15 free functions. Replace the `#if` gates with a
   runtime-selected board (dispatch table or per-board namespaces behind
   the existing `board.h` API). Construct only the selected board's
   driver singletons (RAM). Runtime-ize the remaining switch sites:
   `kRole` in `comms/protocol.cpp` (setDeviceRole() already overrides the
   role at runtime) and the two Cutebot tuning blocks in `shims.cpp`
   (kernel config and `setArriveYaw`/`setArcYawClosure`). Host tests for
   both paths (`tests/host/sim_cutebot_bus.h` already exists).
2. **Board type stored in flash + set over the wire.** `SET board`
   (nezha | cutebot-pro) persisted in flash alongside the stored radio
   address / calibration (sprint 045's pattern), reported by HELLO's role
   and STATUS. With no stored board and no bake, motion verbs are refused
   with a clear, named error (not a silent stall). A make_deploy bake still
   works as the default for builds that set one.
3. **Auto-detect probe (follow-on, needs bench).** A boot or
   first-motion probe at 0x10 that distinguishes the boards
   (Cutebot `readHardVersion` frame `99 15 01 00 00 00 88` vs Nezha
   `02 46` encoder read), bounded by a hard I2C timeout so it cannot hit
   `high/first-i2c-command-can-wedge-the-program-with-no-recovery.md`.
   Stored `SET board` always overrides the probe. Needs both boards (and
   both Cutebot revisions) on the bench; note that design doc
   `docs/design/cutebot-pro-support.md` §4 rejected sniffing, so this
   step revisits that decision.
4. **Release + console.** pxt-nezbot's release becomes the universal
   hex; robot-console's single robot flash button then works for both
   boards. Optionally have robot-console warn when a robot's reported
   board is unset.

## Related tooling problems found the same day

- `make_deploy.py`'s docstring says `PXT_FORCE_LOCAL=0` selects the cloud
  compiler; pxt-core treats any non-empty value as "force local"
  (`!!process.env.PXT_FORCE_LOCAL`), and cloud builds need
  `pxt build --cloud-build`.
- Local Docker compile fails on current Docker: `pext/yotta:latest` is a
  manifest-v1 image, unsupported since containerd 2.1.

## Resolution (2026-12-03, out of process)

Done in this repo:

- Steps 1 and 2. `board_select.cpp` dispatches `board.h` to
  `diffDrive::nezha` / `diffDrive::cutebot` at runtime; the tracked
  default is `DIFFDRIVE_BOARD_NONE` (universal hex). Board comes from
  the stored `#board` setting (`_boardshow` / `_boardset nezha|cutebot-pro`
  / `_boardclear`, then `_reboot`), else the make_deploy bake (`nezha`
  when a robot config has no `board` key, `--bake board=none` for the
  universal hex), else none: no motor driver, HELLO role `NOBOARD`,
  every wire motion verb `err 8`, boot line
  `boot board none: motion refused until ...`. Cutebot tuning and
  zetuv-measured Cutebot geometry defaults apply when the Cutebot is
  selected at runtime.
- Tooling: `PXT_FORCE_LOCAL=0` now really selects `pxt build
  --cloud-build`; the TU checkpoint is skipped for cloud builds;
  `flash()` runs mbdeploy from the mbtools checkout.

Bench (zozut, 2026-12-03): universal hex announced `NOBOARD`,
`WHEELS_V`/`MOVE_X` answered `err 8`, `_boardset cutebot-pro` +
`_reboot` came back `CUTEBOTPRO` / `boot board cutebot-pro stored`.
Wheel motion NOT verified: zozut's motor MCU stopped answering
(`connL=0 connR=0`, `i2cf` every cycle) under every hex tried,
including the known-good `.tmp/binary-zozut-cutebot.hex` from earlier
that day -- a power/battery state, not this change.

Still open: drive verification on a powered Cutebot and on a Nezha;
step 3 (auto-detect probe); step 4 (release pxt-nezbot as the universal
hex). Note a mass-erase flash wipes `#board` along with the other
stored settings (`mbdeploy-mass-erase-wipes-the-stored-settings.md`),
so after such a flash the robot comes up `NOBOARD` until `_boardset`
is sent again.
