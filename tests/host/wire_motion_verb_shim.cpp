// wire_motion_verb_shim.cpp -- extern "C" ctypes surface for sprint 003
// ticket 004's own host tests (test_wire_motion_verbs.py): the six
// motion verbs' wire decode/dispatch, and src/comms/wire_adapter.h's
// WireAdapter wired to a REAL kernel. Test scaffolding only: nothing
// under src/ knows this file exists, and it is compiled only into this
// test's own throwaway shared library.
//
// Two handles, two different jobs, mirroring wire_grammar_shim.cpp's own
// one-shim-several-concerns shape:
//
//   - WvHandle (wvXxx functions): WireHandler + WireMockAdapter, exactly
//     like wire_grammar_shim.cpp's own Handle -- exercises decode arity/
//     malformed-input/dispatch for all six motion verbs at the wire
//     level, independent of what any one concrete Adapter does with
//     them.
//   - WaHandle (waXxx functions): WireHandler + the REAL
//     diffDrive::WireAdapter (src/comms/wire_adapter.h), wired to a REAL
//     DiffDrive::DifferentialDrive kernel over FakeMotor -- this is what
//     proves WHEELS_V's real effect (ticket 004's own acceptance
//     criterion) and WireAdapter's own GET/SET field-name table and
//     STOP/ESTOP wiring, end to end, with no micro:bit involved.
//
// WaHandle supplies its OWN definitions of the shims.cpp free functions
// wire_adapter.cpp forward-declares (setWheelsTimed/stopAll/estopAll/
// setKernelValue/getConfigValue/diagValue) -- a FakeMotor-backed kernel
// standing in for the real Rig/NezhaMotorPort composition, the same
// "same-package forward declaration, different definition per build"
// pattern protocol.cpp/shims.cpp already use in production. Those
// functions take NO handle parameter (matching the real production
// signatures exactly -- wire_adapter.cpp must stay signature-compatible
// with shims.cpp's real definitions), so they operate against a single
// process-wide "active" WaHandle pointer, armed by waCreate()/cleared by
// waDestroy(). This is safe under pytest's default single-threaded,
// one-test-at-a-time execution (no xdist parallelism in this repo's test
// config) -- never call two WaHandle instances' waFeed()/waStep()
// concurrently from separate threads.
//
// The test-double setWheelsTimed()/getConfigValue()/setKernelValue()/
// diagValue() bodies below intentionally mirror shims.cpp's real
// implementations field-for-field (same math, same field ordinals) so a
// test exercising WireAdapter through this shim is exercising the exact
// translation production code performs. Sprint 008 ticket 003 (closing
// host-harness-double-drift.md/R-25, PY-03): setWheelsTimed() now calls
// the SAME real MotionEngine::wheelsV() engineWheelsX()/engineMoveX()
// already use below -- there is no "countsPerLength fixed at 1.0"
// shortcut left for ANY verb that reaches the kernel through `engine`.
// A test computing an expected duty for WHEELS_V must read this
// handle's own REAL waCountsPerMm(), exactly the way the WHEELS_X/
// MOVE_X real-effect tests already do (test_wire_motion_verbs.py).
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

#include "core/diffdrive.h"
#include "fake_pose_source.h"
#include "fake_ports.h"
#include "motion/motion_engine.h"
#include "comms/wire_adapter.h"
#include "comms/wire_handler.h"
#include "wire_mock_adapter.h"

namespace {

// Accumulates every Sink::write() into one buffer for the whole test to
// inspect -- callers slice it on '\n' from the Python side. Identical to
// wire_grammar_shim.cpp's own RecordingSink; duplicated rather than
// shared because the two shims compile into separate shared libraries
// (ctypes cannot span a symbol across two independently-loaded .so
// files without extra plumbing this test scaffolding doesn't need).
class RecordingSink : public Wire::Sink {
 public:
  void write(const char* data, size_t length) override {
    buffer_.append(data, length);
  }
  const std::string& buffer() const { return buffer_; }
  void clear() { buffer_.clear(); }

 private:
  std::string buffer_;
};

// ---- WvHandle: WireHandler + WireMockAdapter ----------------------------

struct WvHandle {
  WireMockAdapter adapter;
  RecordingSink sink;
  Wire::WireHandler handler;
  WvHandle() : handler(adapter, sink) {}
};

// ---- WaHandle: WireHandler + the REAL WireAdapter + a REAL kernel over
// FakeMotor -----------------------------------------------------------

// Forward declaration: WaHandle's constructor wires this in as the REAL
// WireAdapter's nowMs (diffDrive::WireAdapter::NowMsFn) -- defined below
// `g_activeWaHandle`, since it reads that handle's own FakeClock,
// exactly like protocol.cpp's own wireNowMs() reads its Protocol
// instance's clock_ through the same kind of singleton indirection a
// plain, non-capturing function pointer requires. This is what makes
// the every-accepted-verb-arms-a-motion-obligation invariant
// (wire_adapter.h's own header comment) observable from a host test.
uint32_t waNowMs();

// A position-capable port that only records what the engine asked of it:
// the routing tests read beginMove()/hardStop() counts, never a plant.
// A move stays live until the test calls finish(), standing in for the
// brick reaching its target. The quantum is the brick's (10 counts).
class RecordingPositionPort final : public DiffDrive::PositionMotor {
 public:
  bool supportsPositionMove() const override { return supported; }
  float positionQuantum() const override { return 10.0f; }
  bool beginMove(float deltaCounts, float degPerSec) override {
    ++beginCalls;
    lastDelta = std::round(deltaCounts / 10.0f) * 10.0f;
    lastRate = degPerSec;
    live = true;
    return true;
  }
  bool hardStop() override {
    ++stopCalls;
    live = false;
    return true;
  }
  bool moveLive() const override { return live; }
  bool driven() const override { return live; }
  float lastMoveCounts() const override { return lastDelta; }
  void finish() { live = false; }

  bool supported = true;
  bool live = false;
  int beginCalls = 0;
  int stopCalls = 0;
  float lastDelta = 0.0f;  // [counts]
  float lastRate = 0.0f;   // [deg/s]
};

struct WaHandle {
  FakeMotor motorLeft;
  FakeMotor motorRight;
  FakeClock clock;
  FakeSleeper sleeper;
  FakeFiberLauncher launcher;
  DiffDrive::DifferentialDrive kernel;
  // The same MotionEngine WHEELS_X/MOVE_X's real dispatch needs,
  // constructed over `kernel`/`clock` above exactly like shims.cpp's own
  // Rig::engine (see engineWheelsX()/engineMoveX()/
  // engineDefaultCruise() below, the test-double mirrors of the
  // production forward-declared functions wire_adapter.cpp calls for
  // these two verbs). Declared AFTER kernel/clock: member init order
  // follows declaration order, not the initializer list below -- same
  // rule shims.cpp's own Rig documents for its `engine` member.
  diffDrive::MotionEngine engine;
  // GO_TO_W's own PoseSource test double, mirror of shims.cpp's own
  // gOtos/otosRef() -- see engineGoToW() below. `poseSourceAvailable`
  // stands in for OtosPort::connected(): a test that wants to exercise
  // GO_TO_W's "no pose source" refusal sets this false via
  // waSetPoseSourceAvailable() instead of needing an actual
  // disconnected-sensor test double.
  FakePoseSource pose;
  bool poseSourceAvailable = true;
  // The ports the engine hands position moves to. Attached only when a
  // test asks (waAttachPositionPorts), so every existing test keeps the
  // kernel-only composition it always had.
  RecordingPositionPort posLeft;
  RecordingPositionPort posRight;
  diffDrive::WireAdapter adapter;
  RecordingSink sink;
  Wire::WireHandler handler;

  // ---- sprint 004 ticket 004: raw settable state for buildSnapshot()'s
  // five new forward-declared reads (poseX/poseY/poseHeading/otosGet/
  // wheelSpeed). Deliberately SEPARATE from `pose`/`poseSourceAvailable`
  // above: on the real robot, poseX()/poseY()/poseHeading() read
  // odometry (Rig.x/y/heading, shims.cpp) while GO_TO_W's PoseSource
  // reads OTOS (otosRef()) -- two DIFFERENT sensors. Reusing the
  // float/radian FakePoseSource for both here would conflate them AND
  // reintroduce a rad<->cdeg round-trip rounding risk the "pose
  // passthrough" and "h/oh both cdeg" scale tests exist specifically to
  // rule out (an exact integer pass-through, no conversion in the way).
  int poseXValue = 0;          // [mm], poseX()'s raw return
  int poseYValue = 0;          // [mm], poseY()'s raw return
  int poseHeadingCdeg = 0;     // [cdeg], poseHeading()'s raw return

  // otosGet()'s raw state -- `otosXRaw01mm`/`otosYRaw01mm` are 0.1 mm
  // (WireAdapter::buildSnapshot() divides by 10; NOT pre-divided here,
  // so a test setting these proves the adapter's own division, not this
  // shim's), `otosHeadingCdeg` is ALREADY centidegrees (otosGet(2)'s own
  // real contract -- see wire_adapter.cpp's own hazard-2 comment).
  // `otosConnectedValue` backs otosGet(7) independently of the other
  // three -- a disconnected OTOS can still report a stale cached pose,
  // per this ticket's own R-22 test requirement.
  int otosXRaw01mm = 0;        // [0.1 mm]
  int otosYRaw01mm = 0;        // [0.1 mm]
  int otosHeadingCdeg = 0;     // [cdeg], already-scaled
  bool otosConnectedValue = false;

  // wheelSpeed()'s raw state -- mm/s, no further scaling anywhere in the
  // adapter (the issue's own "wheel speed" scale test exists to catch a
  // stray x10 copied from the reference's own mm/s x10 telemetry
  // quantum, which this project does NOT adopt -- sprint.md Design
  // Rationale).
  int wheelSpeedLeftMms = 0;
  int wheelSpeedRightMms = 0;

  // Sprint 007 ticket 003 (closing R-11/BLK-03/API-03): mirrors
  // shims.cpp's real Rig::defaultCruiseMmS_ field-for-field, same
  // 150.0f seed -- see engineDefaultCruise()'s test-double
  // definition below, and waSetDefaultCruise()'s own comment for why
  // this is a direct field, not filtered through setKernelValue()'s
  // ">0" validation (mirrors waSetFullDutyVelocity()'s own unfiltered
  // convention -- test setup needs to be able to force this to exactly
  // 0, which the wire-level SET path deliberately cannot do).
  float defaultCruiseMmS = 150.0f;  // [mm/s]

  // Sprint 033 ticket 004: mirrors shims.cpp's real Rig::goToDeadline
  // -- the deadline the next go-to gets, an ordinary config row
  // (`goto_timeout`, ordinal 39) rather than the private handoff field
  // it used to be. Mirrored as a plain field for the same reason
  // defaultCruiseMmS above is: this handle has no Rig, and the field
  // is the whole of the real accessor's state. The block-layer half
  // (engineSetGoToDeadline()/engineGoToRArmed()) has no test-double
  // counterpart here at all -- wire_adapter.cpp reaches goToR()
  // through the five-parameter engineGoToR() below, which carries its
  // own timeout argument and never reads this field, exactly as in
  // production.
  uint32_t goToDeadline = 0;  // [ms]

  // Sprint 040 ticket 004: mirrors the WIRE SURFACE production exposes
  // for onboard_pid/onboard_floor (ordinals 43/44) -- this handle has
  // no board.h composition at all, so unlike shims.cpp's real
  // accessors (which forward to whichever board is compiled, and
  // refuse on Nezha), these are plain, always-writable fields. That is
  // deliberate: this double's whole job is proving the WIRE protocol
  // dispatches to the right ordinal and round-trips a value, not
  // reproducing a specific board's policy -- see
  // test_config_surface_single_source.py's own header comment on what
  // the compiled half of that file proves and what it does not.
  float onboardModeValue = 0.0f;    // [1] mirrors onboard_pid
  float onboardFloorMmS = 200.0f;   // [mm/s] mirrors onboard_floor

  // Plain stored fields, like the two above.
  float wheelScale[2] = {1.0f, 1.0f};  // [1] mirrors wheel_scale_left/right
  float motorPort[2] = {1.0f, 2.0f};   // [M1..M4] mirrors motor_port_left/right
  float positionModeValue =
      static_cast<float>(diffDrive::MotionEngine::kDefaultPositionMode);  // [1] mirrors position_mode
  float speedPathValue = 0.0f;      // [1] mirrors speed_path
  float wheelDiameter = 90.28f;        // [mm] mirrors wheel_diameter
  float trackWidth = 114.2f;           // [mm] mirrors track_width

  // A settable override for diagValue()'s otherwise kernel/engine-
  // derived ordinals (i2cf=8, lexc=9, posl=10, posr=11, dutl=12,
  // dutr=13, cyc=16, cycovr=19, wrng=25, bias=42, rej=43,
  // step=44, sens=45) -- lets a scale test or the
  // widest-FULL-frame byte-budget test pin an EXACT raw value (e.g.
  // i2cf=26) with no need to drive dozens of simulated I2C faults (etc.)
  // through the real kernel just to land on one. An armed ordinal wins
  // over the real kernel.output()/engine read below; an unarmed ordinal
  // (the default) still reads the real computed value, keeping this
  // shim's mirror of shims.cpp's own diagValue() switch meaningful for
  // every other already-tested boolean ordinal (0-7, 14, 15).
  static constexpr int kMaxDiagOverride = 64;
  bool diagOverrideArmed[kMaxDiagOverride] = {};
  int diagOverrideValue[kMaxDiagOverride] = {};

  explicit WaHandle(const Wire::Identity& identity)
      : kernel(motorLeft, motorRight, clock, sleeper, launcher),
        engine(kernel, clock),
        adapter(identity, &waNowMs),
        handler(adapter, sink) {}
};

// The single process-wide "active" WaHandle the test-double shims.cpp
// free functions below operate against -- see this file's own header
// comment for why a handle parameter isn't an option (production
// signature compatibility) and why this is safe under pytest's
// single-threaded execution.
WaHandle* g_activeWaHandle = nullptr;

// The real nowMs backing g_activeWaHandle's own WireAdapter -- see this
// function's own forward-declaration comment above. Same "operates
// against the single process-wide active handle" contract as
// setWheelsTimed()/etc. below (a plain NowMsFn cannot carry a handle
// parameter any more than those can).
uint32_t waNowMs() {
  if (g_activeWaHandle == nullptr) return 0;
  return static_cast<uint32_t>(g_activeWaHandle->clock.nowMicros() /
                               1000ull);
}

}  // namespace

// ---- test-double definitions of the shims.cpp free functions
// wire_adapter.cpp forward-declares ---------------------------------------
// Must live in the SAME namespace wire_adapter.cpp forward-declares them
// in (diffDrive) -- these ARE the definitions the linker resolves
// wire_adapter.o's calls to, in this shared library.
namespace diffDrive {

void setWheelsTimed(int left, int right, uint32_t durationMs) {
  if (g_activeWaHandle == nullptr) return;
  // Sprint 008 ticket 003 (closes host-harness-double-drift.md/R-25,
  // PY-03 item 2): mirrors shims.cpp's real setWheelsTimed() EXACTLY --
  // `r.engine.wheelsV(static_cast<float>(left), static_cast<float>(right),
  // durationMs)` -- not just its velocity/twist math. The prior version
  // computed the same split by hand and called `kernel.drive()`
  // directly, which bypassed MotionEngine::wheelsV() entirely and, with
  // it, wheelsV()'s own FIRST act, cancelMove() (motion_engine.cpp,
  // motion-api.md S6: "wheels_* clears the planner") -- WHEELS_V's
  // command-supersession of an in-flight MOVE_X/GO_TO_R/GO_TO_W was
  // untested and untestable through this double. Routing through the
  // REAL engine also means this now applies the REAL countsPerMm()
  // scaling (no more implicit "countsPerLength fixed at 1.0"), the same
  // way engineWheelsX()/engineMoveX() below already do -- see this
  // file's own header comment.
  g_activeWaHandle->engine.wheelsV(static_cast<float>(left),
                                   static_cast<float>(right), durationMs);
}

void stopAll() {
  if (g_activeWaHandle == nullptr) return;
  // Sprint 005 ticket 004: mirrors shims.cpp's real stopAll() exactly --
  // `r.engine.endMove(); r.kernel.neutral();` -- not just the kernel
  // half. The pre-fix version omitted engine.endMove(), which meant a
  // still-live goal-directed move-engine move (MOVE_X/GO_TO_R/GO_TO_W)
  // stayed reported "active" (isMoveActive()) through this double after
  // a real STOP, something production has never done -- untested and
  // untestable through this double until this ticket's own completion-
  // channel logic needed to observe engineMoveActive() actually go
  // false here. (No deliverStopNow() call here, unlike production --
  // that is a CODAL-fiber cross-fiber-stop concern this host-portable
  // double has never modeled, same as every other WaHandle double
  // function in this file.)
  g_activeWaHandle->engine.endMove();
  g_activeWaHandle->kernel.neutral();
}

void estopAll() {
  if (g_activeWaHandle == nullptr) return;
  // Sprint 005 ticket 004: mirrors shims.cpp's real estopAll() exactly
  // -- `r.engine.endMove(); r.kernel.estop(); r.kernel.emergencyStopMotors();`
  // -- see stopAll()'s own comment above for why engine.endMove() is
  // the piece that was missing. kernel.emergencyStopMotors() (which
  // ALSO re-sets the estop latch, diffdrive.cpp) is added too, for the
  // same completeness -- kernel.estop() alone already covers this
  // double's own observable estop surface (Output.estopped), so this is
  // not separately exercised by name, only kept signature-faithful.
  g_activeWaHandle->engine.endMove();
  g_activeWaHandle->kernel.estop();
  g_activeWaHandle->kernel.emergencyStopMotors();
}

// this ticket (sprint 029 ticket 004, design motion-profile-
// unification.md S4.7, extended by ticket 009's own lag=37): mirrors
// shims.cpp's real kLimitsFields/findLimitsField() exactly -- the
// eleven shaping ordinals this ticket routes through MotionLimits
// (v_floor=8, stop_distance=18, accel=19, decel=20, v_max=21, jerk=28,
// omega_max=30, omega_floor=34, arrive_dist=35, arrive_yaw=36, lag=37)
// are handled here, BEFORE setKernelValue()/getConfigValue() below ever
// reach their own kernel-field switch -- same gate shims.cpp's real
// functions apply.
static bool waSetLimitsFieldIfKnown(int field, float v) {
  if (g_activeWaHandle == nullptr) return true;
  MotionLimits& lim = g_activeWaHandle->engine.limits();
  switch (field) {
    case 8: lim.setVFloor(v); return true;
    case 18: lim.setStopDistance(v); return true;
    case 19: lim.setAccel(v); return true;
    case 20: lim.setDecel(v); return true;
    case 21: lim.setVMax(v); return true;
    case 28: lim.setJerk(v); return true;
    case 30: lim.setOmegaMax(v); return true;
    case 34: lim.setOmegaFloor(v); return true;
    case 35: lim.setArriveDist(v); return true;
    case 36: lim.setArriveYaw(v); return true;
    case 37: lim.setLag(v); return true;
    default: return false;
  }
}

static bool waGetLimitsFieldIfKnown(int field, float& out) {
  if (g_activeWaHandle == nullptr) { out = 0.0f; return true; }
  const MotionLimits& lim = g_activeWaHandle->engine.limits();
  switch (field) {
    case 8: out = lim.vFloor; return true;
    case 18: out = lim.stopDistance; return true;
    case 19: out = lim.accel; return true;
    case 20: out = lim.decel; return true;
    case 21: out = lim.vMax; return true;
    case 28: out = lim.jerk; return true;
    case 30: out = lim.omegaMax; return true;
    case 34: out = lim.omegaFloor; return true;
    case 35: out = lim.arriveDist; return true;
    case 36: out = lim.arriveYaw; return true;
    case 37: out = lim.lag; return true;
    default: return false;
  }
}

// Mirrors shims.cpp's real kConfigAccessors table exactly: one row per
// non-shaping config ordinal, each with its own get and set accessor, so
// this double cannot answer a GET from one place and apply a SET to
// another. The wire NAMES these ordinals answer to are not restated here
// any more than they are in shims.cpp -- the REAL comms/config_fields.h
// (compiled into this library through the real wire_adapter.cpp) is what
// turns a wire name into one of these numbers, for the double exactly as
// for production.
//
// `WaHandle` models what a host test can observe: a real kernel over
// FakeMotor, a real MotionEngine, and a `defaultCruiseMmS` standing in
// for Rig::defaultCruise_. Where the real accessor also touches Rig
// state this handle has no equivalent of, that row's comment says so.
static float waGetMaxDuty(WaHandle& h) { return h.kernel.config().maxDuty; }
static void waSetMaxDuty(WaHandle& h, float v) { h.kernel.setMaxDuty(v); }

static float waGetFullDutyVelocity(WaHandle& h) {
  return h.kernel.config().fullDutyVelocity;
}
static void waSetFullDutyVelocity(WaHandle& h, float v) {
  h.kernel.setFullDutyVelocity(v);
}

static float waGetKp(WaHandle& h) { return h.kernel.config().kp; }
static void waSetKp(WaHandle& h, float v) { h.kernel.setKp(v); }

static float waGetKi(WaHandle& h) { return h.kernel.config().ki; }
static void waSetKi(WaHandle& h, float v) { h.kernel.setKi(v); }

static float waGetIMax(WaHandle& h) { return h.kernel.config().iMax; }
static void waSetIMax(WaHandle& h, float v) { h.kernel.setIMax(v); }

static float waGetKaff(WaHandle& h) { return h.kernel.config().kaff; }
static void waSetKaff(WaHandle& h, float v) { h.kernel.setKaff(v); }

static float waGetPidMax(WaHandle& h) { return h.kernel.config().pidMax; }
static void waSetPidMax(WaHandle& h, float v) { h.kernel.setPidMax(v); }

static float waGetTwistHoldGain(WaHandle& h) {
  return h.kernel.config().twistHoldGain;
}
static void waSetTwistHoldGain(WaHandle& h, float v) {
  h.kernel.setTwistHoldGain(v);
}

static float waGetPosErrMax(WaHandle& h) {
  return h.kernel.config().posErrMax;
}
static void waSetPosErrMax(WaHandle& h, float v) {
  h.kernel.setPositionErrorMax(v);
}

static float waGetStallSpeed(WaHandle& h) {
  return h.kernel.config().stallSpeed;
}
static void waSetStallSpeed(WaHandle& h, float v) {
  const DiffDrive::DifferentialDrive::Config c = h.kernel.config();
  h.kernel.setStall(v, c.stallDemand, c.stallWindow);
}

static float waGetStallDemand(WaHandle& h) {
  return h.kernel.config().stallDemand;
}
static void waSetStallDemand(WaHandle& h, float v) {
  const DiffDrive::DifferentialDrive::Config c = h.kernel.config();
  h.kernel.setStall(c.stallSpeed, v, c.stallWindow);
}

static float waGetStallWindow(WaHandle& h) {
  return h.kernel.config().stallWindow;
}
static void waSetStallWindow(WaHandle& h, float v) {
  const DiffDrive::DifferentialDrive::Config c = h.kernel.config();
  h.kernel.setStall(c.stallSpeed, c.stallDemand, v);
}

static float waGetLambdaEnabled(WaHandle& h) {
  return h.kernel.config().lambdaEnabled ? 1.0f : 0.0f;
}
static void waSetLambdaEnabled(WaHandle& h, float v) {
  h.kernel.setLambdaEnabled(v != 0.0f);
}

static float waGetCrawlPulse(WaHandle& h) {
  return h.kernel.config().crawlPulse;
}
static void waSetCrawlPulse(WaHandle& h, float v) {
  h.kernel.setCrawlPulse(v);
}

// default_cruise: same ">0" silent-ignore validation the real accessor
// applies to Rig::defaultCruise_ -- see WaHandle::defaultCruiseMmS's own
// comment for what stands in for that field here.
static float waGetDefaultCruise(WaHandle& h) { return h.defaultCruiseMmS; }
static void waSetDefaultCruise(WaHandle& h, float v) {
  if (v > 0.0f) h.defaultCruiseMmS = v;
}

// rotational_slip: a thin forward to the REAL
// MotionEngine::setRotationalSlip(), which owns its own ">0, else keep
// the prior value" validation.
static float waGetRotationalSlip(WaHandle& h) {
  return h.engine.rotationalSlip();
}
static void waSetRotationalSlip(WaHandle& h, float v) {
  h.engine.setRotationalSlip(v);
}

static float waGetStallClear(WaHandle& h) {
  return h.kernel.output().stallHalted ? 1.0f : 0.0f;
}
static void waSetStallClear(WaHandle& h, float v) {
  if (v != 0.0f) h.kernel.clearStallLatch();
}

// rebase: a PARTIAL mirror of the real accessor, by necessity -- the
// real one also resets shims.cpp's own Odometry object and arms the
// deferred OTOS zero, neither of which this handle has any equivalent of
// (no Rig-shaped dead-reckoning state, no OtosPort -- see this file's
// own header comment). What IS mirrored exactly is the one real,
// host-observable side effect a test can hang an assertion on: the REAL
// kernel's own rebasePosition() call, whose effect is visible through
// kernel.output().positionEpochLeft/Right after the next step() -- see
// waOutputPositionEpochLeft/Right below. The dropped halves are pinned
// by a source-text check instead
// (test_rebase_shims_cpp_zeroes_encoder_frame_and_reseeds_otos).
//
// GET is refused by the real WireAdapter::onGet() before it can reach
// here, exactly as in production.
static float waGetRebase(WaHandle&) { return 0.0f; }
static void waSetRebase(WaHandle& h, float v) {
  if (v != 0.0f) h.kernel.rebasePosition();
}

static float waGetEstopClear(WaHandle& h) {
  return h.kernel.output().estopped ? 1.0f : 0.0f;
}
static void waSetEstopClear(WaHandle& h, float v) {
  if (v != 0.0f) h.kernel.estopClear();
}

static float waGetTwistFeedForward(WaHandle& h) {
  return h.kernel.config().twistFeedForward;
}
static void waSetTwistFeedForward(WaHandle& h, float v) {
  h.kernel.setTwistFeedForward(v);
}
static float waGetStraightTrim(WaHandle& h) {
  return h.kernel.config().straightTrim;
}
static void waSetStraightTrim(WaHandle& h, float v) {
  h.kernel.setStraightTrim(v);
}

// goto_timeout: mirrors shims.cpp's cfgGetGoToDeadline()/
// cfgSetGoToDeadline() exactly, including the "0 is legal, negative is
// refused" rule (see those accessors' own comment for why 0 has to
// store).
static float waGetGoToDeadline(WaHandle& h) {
  return static_cast<float>(h.goToDeadline);
}
static void waSetGoToDeadline(WaHandle& h, float v) {
  if (v < 0.0f) return;
  h.goToDeadline = static_cast<uint32_t>(v);
}

// Sprint 039 ticket 004: thin forwards to the REAL MotionEngine's own
// nudge config surface, mirroring shims.cpp's cfgGetNudgeAmplitude()/
// cfgGetNudgeWidth()/cfgGetNudgeSettle() exactly (this handle's `engine`
// IS a real diffDrive::MotionEngine, same as waGetRotationalSlip()
// above).
static float waGetNudgeAmplitude(WaHandle& h) {
  return h.engine.nudgeAmplitude();
}
static void waSetNudgeAmplitude(WaHandle& h, float v) {
  h.engine.setNudgeAmplitude(v);
}
static float waGetNudgeWidth(WaHandle& h) {
  return static_cast<float>(h.engine.nudgeWidthTicks());
}
static void waSetNudgeWidth(WaHandle& h, float v) {
  h.engine.setNudgeWidthTicks(static_cast<int32_t>(std::lround(v)));
}
static float waGetNudgeSettle(WaHandle& h) { return h.engine.nudgeSettle(); }
static void waSetNudgeSettle(WaHandle& h, float v) {
  h.engine.setNudgeSettle(v);
}

// onboard_pid/onboard_floor (sprint 040 ticket 004): plain field
// round-trip -- see WaHandle::onboardModeValue's own comment for why
// this double does not reproduce a board's own refusal behaviour.
static float waGetOnboardMode(WaHandle& h) { return h.onboardModeValue; }
static void waSetOnboardMode(WaHandle& h, float v) { h.onboardModeValue = v; }
static float waGetOnboardFloor(WaHandle& h) { return h.onboardFloorMmS; }
static void waSetOnboardFloor(WaHandle& h, float v) { h.onboardFloorMmS = v; }
static float waGetWheelScaleLeft(WaHandle& h) { return h.wheelScale[0]; }
static void waSetWheelScaleLeft(WaHandle& h, float v) { h.wheelScale[0] = v; }
static float waGetWheelScaleRight(WaHandle& h) { return h.wheelScale[1]; }
static void waSetWheelScaleRight(WaHandle& h, float v) { h.wheelScale[1] = v; }
static float waGetMotorPortLeft(WaHandle& h) { return h.motorPort[0]; }
static void waSetMotorPortLeft(WaHandle& h, float v) { h.motorPort[0] = v; }
static float waGetMotorPortRight(WaHandle& h) { return h.motorPort[1]; }
static void waSetMotorPortRight(WaHandle& h, float v) { h.motorPort[1] = v; }
static float waGetWheelDiameter(WaHandle& h) { return h.wheelDiameter; }
static void waSetWheelDiameter(WaHandle& h, float v) { h.wheelDiameter = v; }
static float waGetTrackWidth(WaHandle& h) { return h.trackWidth; }
static void waSetTrackWidth(WaHandle& h, float v) { h.trackWidth = v; }

static float waGetPositionMode(WaHandle& h) { return h.positionModeValue; }
static void waSetPositionMode(WaHandle& h, float v) {
  h.positionModeValue = v;
  // Mirrors shims.cpp's cfgSetPositionMode(): the engine does the routing.
  h.engine.setPositionMode(static_cast<int>(v));
}
static float waGetSpeedPath(WaHandle& h) { return h.speedPathValue; }
static void waSetSpeedPath(WaHandle& h, float v) { h.speedPathValue = v; }

struct WaConfigAccessor {
  int ordinal;
  float (*get)(WaHandle&);        // [unscaled]
  void (*set)(WaHandle&, float);  // [unscaled]
};

static const WaConfigAccessor kWaConfigAccessors[] = {
    {0, &waGetMaxDuty, &waSetMaxDuty},
    {1, &waGetFullDutyVelocity, &waSetFullDutyVelocity},
    {2, &waGetKp, &waSetKp},
    {3, &waGetKi, &waSetKi},
    {4, &waGetIMax, &waSetIMax},
    {5, &waGetKaff, &waSetKaff},
    {6, &waGetPidMax, &waSetPidMax},
    {7, &waGetTwistHoldGain, &waSetTwistHoldGain},
    {9, &waGetPosErrMax, &waSetPosErrMax},
    {10, &waGetStallSpeed, &waSetStallSpeed},
    {11, &waGetStallDemand, &waSetStallDemand},
    {12, &waGetStallWindow, &waSetStallWindow},
    {13, &waGetLambdaEnabled, &waSetLambdaEnabled},
    {14, &waGetCrawlPulse, &waSetCrawlPulse},
    {15, &waGetDefaultCruise, &waSetDefaultCruise},
    {16, &waGetRotationalSlip, &waSetRotationalSlip},
    {17, &waGetStallClear, &waSetStallClear},
    {32, &waGetRebase, &waSetRebase},
    {33, &waGetEstopClear, &waSetEstopClear},
    {38, &waGetStraightTrim, &waSetStraightTrim},
    {51, &waGetTwistFeedForward, &waSetTwistFeedForward},
    {39, &waGetGoToDeadline, &waSetGoToDeadline},
    {40, &waGetNudgeAmplitude, &waSetNudgeAmplitude},
    {41, &waGetNudgeWidth, &waSetNudgeWidth},
    {42, &waGetNudgeSettle, &waSetNudgeSettle},
    {43, &waGetOnboardMode, &waSetOnboardMode},
    {44, &waGetOnboardFloor, &waSetOnboardFloor},
    {45, &waGetWheelScaleLeft, &waSetWheelScaleLeft},
    {46, &waGetWheelScaleRight, &waSetWheelScaleRight},
    {47, &waGetMotorPortLeft, &waSetMotorPortLeft},
    {48, &waGetMotorPortRight, &waSetMotorPortRight},
    {49, &waGetWheelDiameter, &waSetWheelDiameter},
    {50, &waGetTrackWidth, &waSetTrackWidth},
    {52, &waGetPositionMode, &waSetPositionMode},
    {53, &waGetSpeedPath, &waSetSpeedPath},
};

static const WaConfigAccessor* waFindConfigAccessor(int ordinal) {
  for (const auto& entry : kWaConfigAccessors) {
    if (entry.ordinal == ordinal) return &entry;
  }
  return nullptr;
}

// Mirrors shims.cpp's real setKernelValue() exactly: the shaping gate
// first, then the accessor table, then a silent no-op for anything else.
// Same x1000 scaling convention on the way in.
void setKernelValue(int field, int value) {
  if (g_activeWaHandle == nullptr) return;
  const float v = static_cast<float>(value) * 0.001f;
  if (waSetLimitsFieldIfKnown(field, v)) return;
  if (const WaConfigAccessor* entry = waFindConfigAccessor(field)) {
    entry->set(*g_activeWaHandle, v);
  }
}

// Mirrors shims.cpp's real getConfigValue() exactly, including the
// `std::lround(v * 1000.0)` DOUBLE-precision product (`v` promotes
// against the `1000.0` double literal, same as production) -- not
// `static_cast<int>(v * 1000.0f)`, single-precision and truncating,
// which is what this line used to read.
int getConfigValue(int field) {
  if (g_activeWaHandle == nullptr) return 0;
  float v = 0.0f;
  if (waGetLimitsFieldIfKnown(field, v)) {
    return static_cast<int>(std::lround(v * 1000.0));
  }
  if (const WaConfigAccessor* entry = waFindConfigAccessor(field)) {
    v = entry->get(*g_activeWaHandle);
  } else {
    return 0;
  }
  return static_cast<int>(std::lround(v * 1000.0));
}

// Mirrors shims.cpp's real engineWheelsX()/engineMoveX()/
// engineDefaultCruise() exactly -- these are what WHEELS_X's/MOVE_X's
// real dispatch (WireAdapter::onWheelsX()/
// onMoveX(), wire_adapter.cpp) forward-declares and calls; `engine`
// here is the SAME real MotionEngine class production code uses, wired
// to this handle's own real kernel/FakeMotor pair (this file's own
// header comment). `rotationRad` arrives already converted from the
// wire's milliradian integer -- see wire_adapter.cpp's mradToRad().
void engineWheelsX(float left, float right, float cruise,
                   uint32_t timeoutMs) {
  if (g_activeWaHandle == nullptr) return;
  g_activeWaHandle->engine.wheelsX(left, right, cruise, timeoutMs);
}

void engineMoveX(float distance, float rotationRad, float cruise,
                 uint32_t timeoutMs) {
  if (g_activeWaHandle == nullptr) return;
  g_activeWaHandle->engine.moveX(distance, rotationRad, cruise, timeoutMs);
}

// Sprint 007 ticket 003 (closing R-11/BLK-03/API-03,
// cruise-zero-sentinel-full-duty-lunge.md): mirrors shims.cpp's real,
// POST-FIX engineDefaultCruise() exactly -- returns the handle's own
// defaultCruiseMmS_-equivalent field, NOT a fullDutyVelocity/countsPerMm
// derivation. This double previously mirrored the OLD (pre-fix)
// derivation; left unchanged, it would have kept
// test_wheels_x_cruise_zero_uses_configured_default and its MOVE_X/
// GO_TO_R/GO_TO_W siblings silently exercising the retired contract
// while the real fix shipped elsewhere -- a fully green suite proving
// nothing about the actual behavior change. See waSetDefaultCruise()
// below for the test-setup setter.
float engineDefaultCruise() {
  if (g_activeWaHandle == nullptr) return 0.0f;
  return g_activeWaHandle->defaultCruiseMmS;
}

// SUC-003: mirrors shims.cpp's real engineADecel()/
// engineDefaultCruiseForDistance() exactly -- both are thin
// forwards onto the SAME real `engine` member every other engineXxx()
// function in this file already drives, so a test exercising the real
// WireAdapter's distance-aware default-cruise resolution is exercising
// the exact bridge production code uses.
float engineADecel() {
  if (g_activeWaHandle == nullptr) return 0.0f;
  return g_activeWaHandle->engine.limits().decel;
}

float engineDefaultCruiseForDistance(float distanceMm) {
  if (g_activeWaHandle == nullptr) return 0.0f;
  return g_activeWaHandle->engine.defaultCruiseForDistance(distanceMm);
}

// SUC-003: mirrors shims.cpp's real engineDominantAxisTravel() --
// forwards onto the SAME real `engine`'s MotionEngine::
// dominantAxisTravel() (renamed from dominantAxisTravelMm(), sprint 029
// ticket 003), so a pure-pivot MOVE_X test through this double
// exercises the exact formula production uses.
float engineDominantAxisTravel(float distanceMm, float rotationRad) {
  if (g_activeWaHandle == nullptr) return 0.0f;
  return g_activeWaHandle->engine.dominantAxisTravel(distanceMm,
                                                      rotationRad);
}

// Sprint 039 ticket 001 (SUC-001): mirrors shims.cpp's real
// enginePulseWheels()/countsPerMm() -- what the real WireAdapter's
// onRun()-reached execPulse() (wire_adapter.cpp) forward-declares and
// calls for `RUN pulse <ampLeft> <ampRight> <widthTicks> #<id>`. This
// double has no Rig/BusGuard to mirror (this file's own header comment
// on why WaHandle has no equivalent of production's I2C-serialization
// concerns) -- it forwards straight onto the SAME real `engine` every
// other engineXxx() function in this file already drives, so a
// wire-level test exercising RUN's own decode/dispatch/result-string
// path is exercising the exact bridge production code uses.
void enginePulseWheels(float ampLeft, float ampRight, int32_t widthTicks,
                       float& outLeft, float& outRight) {
  if (g_activeWaHandle == nullptr) {
    outLeft = 0.0f;
    outRight = 0.0f;
    return;
  }
  const diffDrive::MotionEngine::PulseResult result =
      g_activeWaHandle->engine.pulseWheels(ampLeft, ampRight, widthTicks);
  outLeft = result.left;
  outRight = result.right;
}

float countsPerMm() {
  if (g_activeWaHandle == nullptr) return 0.0f;
  return g_activeWaHandle->engine.countsPerMm();
}

// Mirrors shims.cpp's real engineMoveV()/engineGoToR()/engineGoToW()
// exactly -- what WireAdapter::onMoveV()/onGoToR()/onGoToW()
// (wire_adapter.cpp) forward-declares and calls.
// `omegaRad` arrives already converted from the wire's milliradian
// integer, same as engineMoveX()'s `rotationRad` above. `poseSource`
// stands in for shims.cpp's own gOtos/otosRef() -- see this handle's
// own `pose`/`poseSourceAvailable` fields and this file's own header
// comment.
void engineMoveV(float vx, float omegaRad, uint32_t durationMs) {
  if (g_activeWaHandle == nullptr) return;
  g_activeWaHandle->engine.moveV(vx, omegaRad, durationMs);
}

void engineGoToR(float x, float y, float speed, float arrive,
                uint32_t timeoutMs) {
  if (g_activeWaHandle == nullptr) return;
  g_activeWaHandle->engine.goToR(x, y, speed, arrive, timeoutMs);
}

bool engineGoToW(float x, float y, float speed, float arrive,
                uint32_t timeoutMs) {
  if (g_activeWaHandle == nullptr) return false;
  if (!g_activeWaHandle->poseSourceAvailable) return false;
  g_activeWaHandle->engine.goToW(g_activeWaHandle->pose, x, y, speed, arrive,
                                 timeoutMs);
  return true;
}

// SUC-003: mirrors shims.cpp's real engineGoToWChord() -- the TRUE
// chord from this handle's own FakePoseSource (`pose`, the SAME source
// engineGoToW() above dispatches through) to (worldX, worldY), not
// hypot(worldX, worldY) of the target alone.
float engineGoToWChord(float worldX, float worldY) {
  if (g_activeWaHandle == nullptr) return 0.0f;
  const float dx = worldX - g_activeWaHandle->pose.x();
  const float dy = worldY - g_activeWaHandle->pose.y();
  return std::hypot(dx, dy);
}

// Sprint 005 ticket 004 (closing wire-motion-completion-signal.md/R-23):
// mirrors shims.cpp's real engineMoveActive() exactly -- the ONE
// genuinely new read WireAdapter::resolvePendingReason() (wire_adapter.cpp)
// needs for MOVE_X/GO_TO_R/GO_TO_W. Reads this handle's OWN real
// MotionEngine::isMoveActive(), the SAME engine engineWheelsX()/
// engineMoveX()/engineMoveV()/engineGoToR()/engineGoToW() above already
// drive -- so a test exercising the real WireAdapter's completion
// channel is exercising the exact bridge production code uses, not a
// separate notion of "active."
bool engineMoveActive() {
  if (g_activeWaHandle == nullptr) return false;
  return g_activeWaHandle->engine.isMoveActive() ||
         g_activeWaHandle->engine.isPositionMoveActive();
}

// Stands in for protocol.cpp's own protocolOfferRun() -- the seam
// WireAdapter::onRun() reaches the RunBridge (and thence TypeScript)
// through. tests/host/ has no Protocol, no fiber and no TypeScript, so
// this RECORDS the colon-joined text instead of dispatching it, which
// is exactly what a wire-level test wants to assert on: that `RUN`
// decoded, passed the registry check, and handed the right text down.
//
// Accepts by default; rbOfferRunShouldFail below lets a test arm the
// refusal path (a full queue) and check it becomes an `err`, not an ack.
static char g_lastOfferedRun[64] = {};
static int g_offerRunCalls = 0;
static bool g_offerRunAccepts = true;

bool protocolOfferRun(const char* text) {
  ++g_offerRunCalls;
  std::snprintf(g_lastOfferedRun, sizeof(g_lastOfferedRun), "%s",
                text == nullptr ? "" : text);
  return g_offerRunAccepts;
}

// STATUS's transport fields: the real ones live in protocol.cpp (pxt.h).
static bool g_statusWifi = false;
static bool g_statusRadio = false;
static int g_statusChannel = 0;
static int g_statusGroup = 0;
bool protocolWifiConnected() { return g_statusWifi; }
bool protocolRadioEnabled() { return g_statusRadio; }
int protocolRadioChannel() { return g_statusChannel; }
int protocolRadioGroup() { return g_statusGroup; }

// Mirrors shims.cpp's real engineMoveEndedByDeadline() exactly -- the
// SECOND genuinely new read resolvePendingReason() (wire_adapter.cpp)
// needs, alongside engineMoveActive() above. Reads this handle's OWN
// real MotionEngine::lastSegmentEndedByDeadline(), the SAME engine
// service_move() (below) drives, so a test exercising the real
// WireAdapter's completion channel exercises the exact bridge
// production code uses, not a separate notion of "why."
bool engineMoveEndedByDeadline() {
  if (g_activeWaHandle == nullptr) return false;
  return g_activeWaHandle->engine.lastSegmentEndedByDeadline();
}

bool engineMoveEndedByWrongWay() {
  if (g_activeWaHandle == nullptr) return false;
  return g_activeWaHandle->engine.lastSegmentEndedByWrongWay();
}

// board.h's boardSelected(): true unless a test clears it with
// waSetBoardSelected(), to prove the motion verbs refuse with no board.
static bool g_boardSelected = true;
bool boardSelected() { return g_boardSelected; }

// Mirrors the subset of shims.cpp's real diagValue() switch
// wire_adapter.cpp's status() actually reads (see that file's kDiag*
// constants) -- read straight off the SAME kernel setWheelsTimed()/
// stopAll()/estopAll() above drive, so a status() call after a WHEELS_V/
// STOP/ESTOP dispatch reflects that call's real effect. Sprint 004
// ticket 004 extends this with the FULL-column ordinals (8/9/10/11/12/
// 13/16/19/25) buildSnapshot() now also reads, each overridable via
// waSetDiagOverride() (this handle's own diagOverrideArmed/Value arrays,
// above) so a scale test can pin an exact raw value with no real fault
// injection required.
int diagValue(int what) {
  if (g_activeWaHandle == nullptr) return 0;
  if (what >= 0 && what < WaHandle::kMaxDiagOverride &&
      g_activeWaHandle->diagOverrideArmed[what]) {
    return g_activeWaHandle->diagOverrideValue[what];
  }
  const DiffDrive::DifferentialDrive::Output out =
      g_activeWaHandle->kernel.output();
  switch (what) {
    case 0: return out.ready ? 1 : 0;
    case 1: return out.estopped ? 1 : 0;
    case 2: return out.stallHalted ? 1 : 0;
    case 3: return out.leaseExpired ? 1 : 0;
    case 4: return out.connectedLeft ? 1 : 0;
    case 5: return out.connectedRight ? 1 : 0;
    // Sprint 008 ticket 003 (closes host-harness-double-drift.md/R-25,
    // PY-03 item 1): matches shims.cpp's real diagValue() exactly --
    // the SUSPECT pair, not the LATCHED wedgeLeft/wedgeRight pair
    // (diffdrive.h declares both -- genuinely different signals,
    // wedged() vs wedgeSuspect() on the Motor port). This line used to
    // read wedgeLeft/wedgeRight.
    case 6: return out.wedgeSuspectLeft ? 1 : 0;
    case 7: return out.wedgeSuspectRight ? 1 : 0;
    case 8: return static_cast<int>(out.i2cFaultCount);
    case 9: return static_cast<int>(out.leaseExpiryCount);
    case 10: return static_cast<int>(out.positionLeft);
    case 11: return static_cast<int>(out.positionRight);
    case 12: return static_cast<int>(out.appliedDutyLeft * 100.0f);
    case 13: return static_cast<int>(out.appliedDutyRight * 100.0f);
    case 14: return static_cast<int>(out.velocityLeft);
    case 15: return static_cast<int>(out.velocityRight);
    case 16: return static_cast<int>(out.cycleCount);
    case 19: return static_cast<int>(out.cycleOverrunCount);
    case 25: return static_cast<int>(g_activeWaHandle->engine.wrongWayCount());
    case 41: return g_activeWaHandle->engine.isPositionMoveActive() ? 1 : 0;
    case 47: return g_activeWaHandle->engine.isLegLive() ? 1 : 0;
    case 45: return 2;  // no sensors: SensorConfig::kEncodersOnly
    default: return 0;
  }
}

// ---- sprint 004 ticket 004: buildSnapshot()'s five new forward-
// declared reads -- see WaHandle's own field comments above for why
// poseX/Y/heading and otosGet() are backed by SEPARATE raw state rather
// than the existing float/radian FakePoseSource. ----

int poseX() {
  if (g_activeWaHandle == nullptr) return 0;
  return g_activeWaHandle->poseXValue;
}

int poseY() {
  if (g_activeWaHandle == nullptr) return 0;
  return g_activeWaHandle->poseYValue;
}

int poseHeading() {
  if (g_activeWaHandle == nullptr) return 0;
  return g_activeWaHandle->poseHeadingCdeg;
}

// Mirrors shims.cpp's real otosGet() ordinal contract for the four
// cases wire_adapter.cpp actually reads (0/1: 0.1 mm; 2: already cdeg;
// 7: connected) -- every other ordinal (vx/vy/omega/productId/imu
// calibration) is out of this ticket's scope and returns 0.
int otosGet(int what) {
  if (g_activeWaHandle == nullptr) return 0;
  switch (what) {
    case 0: return g_activeWaHandle->otosXRaw01mm;
    case 1: return g_activeWaHandle->otosYRaw01mm;
    case 2: return g_activeWaHandle->otosHeadingCdeg;
    case 7: return g_activeWaHandle->otosConnectedValue ? 1 : 0;
    default: return 0;
  }
}

int wheelSpeed(int which) {
  if (g_activeWaHandle == nullptr) return 0;
  return which == 0 ? g_activeWaHandle->wheelSpeedLeftMms
                     : g_activeWaHandle->wheelSpeedRightMms;
}

}  // namespace diffDrive

extern "C" {

void waSetBoardSelected(int selected) {
  diffDrive::g_boardSelected = selected != 0;
}

// ============================================================================
// WvHandle: WireHandler + WireMockAdapter -- decode/dispatch tests
// ============================================================================

void* wvCreate() { return new WvHandle(); }
void wvDestroy(void* handle) { delete static_cast<WvHandle*>(handle); }

void wvFeed(void* handle, const char* data, int length) {
  static_cast<WvHandle*>(handle)->handler.feed(data,
                                                static_cast<size_t>(length));
}

uint32_t wvMalformedCount(void* handle) {
  return static_cast<WvHandle*>(handle)->handler.malformedCount();
}

int wvSinkLength(void* handle) {
  return static_cast<int>(static_cast<WvHandle*>(handle)->sink.buffer().size());
}
int wvSinkRead(void* handle, char* out, int cap) {
  WvHandle* h = static_cast<WvHandle*>(handle);
  size_t n = h->sink.buffer().size();
  if (static_cast<int>(n) > cap) n = static_cast<size_t>(cap);
  std::memcpy(out, h->sink.buffer().data(), n);
  return static_cast<int>(n);
}
void wvSinkClear(void* handle) { static_cast<WvHandle*>(handle)->sink.clear(); }

// ---- canned Result setters (Wire::Result's DECLARATION-ORDER ordinal) ----

void wvSetWheelsVResult(void* handle, int result) {
  static_cast<WvHandle*>(handle)->adapter.wheelsVResult =
      static_cast<Wire::Result>(result);
}
void wvSetWheelsXResult(void* handle, int result) {
  static_cast<WvHandle*>(handle)->adapter.wheelsXResult =
      static_cast<Wire::Result>(result);
}
void wvSetMoveXResult(void* handle, int result) {
  static_cast<WvHandle*>(handle)->adapter.moveXResult =
      static_cast<Wire::Result>(result);
}
void wvSetMoveVResult(void* handle, int result) {
  static_cast<WvHandle*>(handle)->adapter.moveVResult =
      static_cast<Wire::Result>(result);
}
void wvSetGoToRResult(void* handle, int result) {
  static_cast<WvHandle*>(handle)->adapter.goToRResult =
      static_cast<Wire::Result>(result);
}
void wvSetGoToWResult(void* handle, int result) {
  static_cast<WvHandle*>(handle)->adapter.goToWResult =
      static_cast<Wire::Result>(result);
}

// ---- call-count / last-args readback --------------------------------------

int wvWheelsVCalls(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.wheelsVCalls;
}
float wvLastWheelsVLeft(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastWheelsVLeft;
}
float wvLastWheelsVRight(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastWheelsVRight;
}
uint32_t wvLastWheelsVDuration(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastWheelsVDuration;
}
uint32_t wvLastWheelsVId(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastWheelsVId;
}

int wvWheelsXCalls(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.wheelsXCalls;
}
float wvLastWheelsXLeft(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastWheelsXLeft;
}
float wvLastWheelsXRight(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastWheelsXRight;
}
float wvLastWheelsXCruise(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastWheelsXCruise;
}
uint32_t wvLastWheelsXTimeout(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastWheelsXTimeout;
}

int wvMoveXCalls(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.moveXCalls;
}
float wvLastMoveXDistance(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastMoveXDistance;
}
float wvLastMoveXRotation(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastMoveXRotation;
}
float wvLastMoveXCruise(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastMoveXCruise;
}
uint32_t wvLastMoveXTimeout(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastMoveXTimeout;
}

int wvMoveVCalls(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.moveVCalls;
}
float wvLastMoveVVx(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastMoveVVx;
}
float wvLastMoveVOmega(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastMoveVOmega;
}
uint32_t wvLastMoveVDuration(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastMoveVDuration;
}

int wvGoToRCalls(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.goToRCalls;
}
float wvLastGoToRX(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastGoToRX;
}
float wvLastGoToRY(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastGoToRY;
}
float wvLastGoToRSpeed(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastGoToRSpeed;
}
float wvLastGoToRArrive(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastGoToRArrive;
}
uint32_t wvLastGoToRTimeout(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastGoToRTimeout;
}

int wvGoToWCalls(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.goToWCalls;
}
float wvLastGoToWX(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastGoToWX;
}
float wvLastGoToWY(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastGoToWY;
}
// Sprint 008 (wire-timeout-hardening.md): GO_TO_W's own `timeout` was
// already recorded by WireMockAdapter (wire_mock_adapter.h's
// lastGoToWTimeout) but had no exported accessor -- every one of the
// other five verbs already had one for its own timeout/duration field
// (see wvLastGoToRTimeout immediately above), so this closes that one
// gap rather than leaving GO_TO_W as the sole verb this suite cannot
// directly prove the shared clamp reached.
uint32_t wvLastGoToWTimeout(void* handle) {
  return static_cast<WvHandle*>(handle)->adapter.lastGoToWTimeout;
}

// ============================================================================
// WaHandle: WireHandler + the REAL WireAdapter + a REAL kernel over
// FakeMotor -- WHEELS_V's real effect, GET/SET's field table, STOP/ESTOP.
// ============================================================================

void* waCreate(const char* name, const char* serial, const char* drivetrain,
              const char* profile, const char* version) {
  // `identity`'s pointer fields are borrowed (Wire::Identity's own doc
  // comment) -- the CALLER (the Python test) must keep name/serial/
  // drivetrain/profile/version alive for the handle's whole lifetime,
  // same contract as wire_grammar_shim.cpp's wgSetIdentity.
  Wire::Identity identity;
  identity.name = name;
  identity.serial = serial;
  identity.drivetrain = drivetrain;
  identity.profile = profile;
  identity.version = version;
  WaHandle* h = new WaHandle(identity);
  g_activeWaHandle = h;
  return h;
}

void waDestroy(void* handle) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  if (g_activeWaHandle == h) g_activeWaHandle = nullptr;
  delete h;
}

void waFeed(void* handle, const char* data, int length) {
  static_cast<WaHandle*>(handle)->handler.feed(data,
                                               static_cast<size_t>(length));
}

uint32_t waMalformedCount(void* handle) {
  return static_cast<WaHandle*>(handle)->handler.malformedCount();
}

int waSinkLength(void* handle) {
  return static_cast<int>(static_cast<WaHandle*>(handle)->sink.buffer().size());
}
int waSinkRead(void* handle, char* out, int cap) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  size_t n = h->sink.buffer().size();
  if (static_cast<int>(n) > cap) n = static_cast<size_t>(cap);
  std::memcpy(out, h->sink.buffer().data(), n);
  return static_cast<int>(n);
}
void waSinkClear(void* handle) { static_cast<WaHandle*>(handle)->sink.clear(); }

// ---- kernel calibration + stepping (test setup, not part of the wire
// surface) -------------------------------------------------------------

void waSetMaxDuty(void* handle, float v) {
  static_cast<WaHandle*>(handle)->kernel.setMaxDuty(v);
}
void waSetFullDutyVelocity(void* handle, float v) {
  static_cast<WaHandle*>(handle)->kernel.setFullDutyVelocity(v);
}

// Sprint 007 ticket 003: direct test-setup setter for
// WaHandle::defaultCruiseMmS, mirroring waSetFullDutyVelocity()'s own
// pattern exactly -- unfiltered (unlike setKernelValue()'s wire-level
// case 15 above), so a test can force this to exactly 0.0f to exercise
// the "without configured default" refusal path.
void waSetDefaultCruise(void* handle, float v) {
  static_cast<WaHandle*>(handle)->defaultCruiseMmS = v;
}

// SUC-003 test setup: direct forwards onto the real MotionEngine's own
// validated MotionLimits setters (motion_limits.h) -- lets a wire-level
// test drive this handle's own distance-aware default-cruise resolver
// (defaultCruiseForDistance(), design S8: v_default(D) = min(vMax,
// sqrt(decel*D))).
//
// this ticket: waSetADecelMmS2()/waSetVMaxMmS() used to
// forward onto MotionEngine::setADecelMmS2()/setVMaxMmS() (both
// deleted) and select "shaped mode" at nonzero aDecelMmS2_ -- that
// toggle is gone; MotionLimits::decel defaults to 400 (never 0), so
// MOVE_X/GO_TO_R/GO_TO_W's cruise==0 sentinel ALWAYS resolves through
// the distance-aware formula now (see engineADecel()'s own comment
// below). Names kept (shim names are test scaffolding, not renamed) --
// only their bodies move onto limits().
void waSetADecelMmS2(void* handle, float mmS2) {
  static_cast<WaHandle*>(handle)->engine.limits().setDecel(mmS2);
}
void waSetVMaxMmS(void* handle, float mmS) {
  static_cast<WaHandle*>(handle)->engine.limits().setVMax(mmS);
}
// brake_frac is RETIRED (design S8's wire-name table): the new
// v_default(D) formula has no brake_frac term at all. Kept as a no-op
// (not removed) so the many existing wa.set_brake_frac(...) call sites
// in test_wire_motion_verbs.py stay valid, harmless setup lines that
// prove brake_frac has no effect, rather than needing every call site
// edited out.
void waSetBrakeFrac(void* handle, float frac) {
  (void)handle;
  (void)frac;
}

// ---- MotionEngine geometry readback (sprint 003 ticket 011): lets a
// WHEELS_X/MOVE_X test compute its own hand-computed expected duty from
// this handle's REAL countsPerMm()/effectiveTrackWidth() instead of
// hard-coding MotionEngine's default geometry constants -- same
// "read it back, don't hard-code it" pattern motion_engine_shim.cpp's
// own meCountsPerMm()/meEffectiveTrackWidth() already establish. -------

float waCountsPerMm(void* handle) {
  return static_cast<WaHandle*>(handle)->engine.countsPerMm();
}
float waEffectiveTrackWidth(void* handle) {
  return static_cast<WaHandle*>(handle)->engine.effectiveTrackWidth();
}

// this ticket (sprint 029 ticket 004, K5): direct readback of the
// REAL kernel's own Config::vMin -- proves `SET v_floor <x>` (ordinal
// 8) no longer reaches the kernel at all (it now writes ONLY
// MotionLimits::vFloor; the kernel's vMin stays pinned at its
// compiled-in 0 forever, ensure()'s own Config seed in shims.cpp).
// getConfigValue(8) itself cannot be used for this: it now reads
// MotionLimits::vFloor, the very value under test, not the kernel
// field this accessor checks instead.
float waKernelVMin(void* handle) {
  return static_cast<WaHandle*>(handle)->kernel.config().vMin;
}

int waBegin(void* handle) {
  return static_cast<int>(static_cast<WaHandle*>(handle)->kernel.begin());
}
void waStep(void* handle) { static_cast<WaHandle*>(handle)->kernel.step(); }

// ---- position-move routing probes ----------------------------------------
// Attach (1) or detach (0) the recording ports as the engine's position
// motors; `supported` 0 models a board whose ports refuse position moves.
void waAttachPositionPorts(void* handle, int attach, int supported) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  h->posLeft.supported = supported != 0;
  h->posRight.supported = supported != 0;
  if (attach) h->engine.setPositionMotors(&h->posLeft, &h->posRight);
  else h->engine.setPositionMotors(nullptr, nullptr);
}
void waSetPositionModeDirect(void* handle, int mode) {
  diffDrive::waSetPositionMode(*static_cast<WaHandle*>(handle),
                               static_cast<float>(mode));
}
int waPosBeginCalls(void* handle, int side) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  return (side == 0 ? h->posLeft : h->posRight).beginCalls;
}
int waPosStopCalls(void* handle, int side) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  return (side == 0 ? h->posLeft : h->posRight).stopCalls;
}
float waPosLastDelta(void* handle, int side) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  return (side == 0 ? h->posLeft : h->posRight).lastDelta;
}
// The brick reached its target on both wheels.
void waPosFinish(void* handle) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  h->posLeft.finish();
  h->posRight.finish();
}
int waPositionMoveActive(void* handle) {
  return static_cast<WaHandle*>(handle)->engine.isPositionMoveActive() ? 1 : 0;
}
int waWireMoveActive(void*) { return diffDrive::engineMoveActive() ? 1 : 0; }
int waIsDriving(void* handle) {
  return static_cast<WaHandle*>(handle)->engine.isDriving() ? 1 : 0;
}

// Sprint 005 ticket 004: waStep() above only steps the KERNEL -- unlike
// production's tickDrive() (shims.cpp), it never also calls
// engine.service(), so no existing WaHandle test could drive a
// move-engine move (MOVE_X/GO_TO_R/GO_TO_W) to a REAL completion (goal
// reached, deadline expired, or stalled) the way tickDrive()'s own
// `kernel.step(); engine.service();` pair does. Exposed as its own
// call (not folded into waStep()) so a test controls the two
// independently, matching meServiceMove()'s own sibling export in
// motion_engine_shim.cpp. Returns whether the move is STILL active
// after this call (MotionEngine::service()'s own return value). Shim
// name kept as waServiceMove (this ticket renamed the
// underlying MotionEngine method to service(); this test-scaffolding
// export is not renamed).
int waServiceMove(void* handle) {
  return static_cast<WaHandle*>(handle)->engine.service() ? 1 : 0;
}

// Directly arms a FakeMotor's NEXT tick()'s committed position/sample
// time (fake_ports.h's own armed-then-committed contract) -- lets a
// test simulate "the wheel has physically reached this encoder count"
// without hand-rolling a duty-to-position physics model. Mirrors
// motion_engine_shim.cpp's own meMotorArmPosition() exactly. `side`: 0
// == left, 1 == right, same convention as every other side-taking
// export in this file (e.g. waMotorLastStagedDuty()).
void waArmMotorPosition(void* handle, int side, float positionCounts,
                        uint64_t sampleTimeUs) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  FakeMotor& motor = (side == 0 ? h->motorLeft : h->motorRight);
  motor.nextPositionValue = positionCounts;
  motor.nextSampleTimeUs = sampleTimeUs;
}

float waMotorLastStagedDuty(void* handle, int side) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  return (side == 0 ? h->motorLeft : h->motorRight).lastStagedDuty;
}

// Sprint 008 ticket 003 (closes host-harness-double-drift.md/R-25,
// PY-03 item 1): drives the two INDEPENDENT FakeMotor wedge signals
// (fake_ports.h's own wedgedValue/wedgeSuspectValue) through a real
// kernel.step() cycle -- lets a test discriminate diagValue()'s
// ordinals 6/7 (which read the SUSPECT pair, this ticket's own fix)
// from the different LATCHED wedgeLeft/wedgeRight pair, something no
// WaHandle test could previously do at all. `side`: 0 == left,
// 1 == right, same convention as waMotorLastStagedDuty() above.
void waSetMotorWedged(void* handle, int side, int wedged) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  (side == 0 ? h->motorLeft : h->motorRight).wedgedValue = wedged != 0;
}
void waSetMotorWedgeSuspect(void* handle, int side, int suspect) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  (side == 0 ? h->motorLeft : h->motorRight).wedgeSuspectValue =
      suspect != 0;
}

// Sprint 008 ticket 003: the real, public MotionEngine::isMoveActive()
// -- the observable proof that setWheelsTimed()'s now-real
// engine.wheelsV() call supersedes an in-flight MOVE_X/GO_TO_R/GO_TO_W
// move via cancelMove() (motion_engine.cpp, motion-api.md S6), the same
// way engine.wheelsX() already does. cancelMove() itself is PRIVATE on
// MotionEngine (by design -- callers reach it only through a primitive
// or the move engine's own lifecycle), so this is the only external
// hook a host test has to prove it ran.
int waEngineMoveActive(void* handle) {
  return static_cast<WaHandle*>(handle)->engine.isMoveActive() ? 1 : 0;
}

// Sprint 029 ticket 010: the real, public MotionEngine::isDriving()
// (seg_.active || hold_.active) -- unlike waEngineMoveActive() above
// (seg_.active alone), this also reads true for a continuous WHEELS_V/
// MOVE_V hold. Lets a host test drive shims.cpp::tickDrive()'s own
// `wasActive` decision by hand (that function is production CODAL/Rig
// code, not host-compilable) with EITHER source, to reproduce the
// STATUS/TLM staleness-after-a-hold-ends bug this ticket found (the
// OLD isMoveActive()-based wasActive never triggers the post-hold
// settle-to-rest step) and confirm the fix (isDriving()) closes it.
int waEngineIsDriving(void* handle) {
  return static_cast<WaHandle*>(handle)->engine.isDriving() ? 1 : 0;
}

// The real, public kernel.output().positionEpochLeft/Right -- the
// observable proof that a `SET rebase` reached the REAL
// kernel.rebasePosition() (diffdrive.h's own deferred request counter):
// both change, on the kernel's OWN next step(), only alongside that
// call. Read AFTER waStep(), never before -- the request is deferred by
// design.
uint32_t waOutputPositionEpochLeft(void* handle) {
  return static_cast<WaHandle*>(handle)->kernel.output().positionEpochLeft;
}
uint32_t waOutputPositionEpochRight(void* handle) {
  return static_cast<WaHandle*>(handle)->kernel.output().positionEpochRight;
}

// ---- the real nowMs + motion-obligation tracking, and GO_TO_W's
// FakePoseSource ---------------------------------------------------

// Sets this handle's own FakeClock, which waNowMs() (the WireAdapter's
// wired-in NowMsFn) reads -- lets a test prove hasLiveMotionObligation()
// both arms (right after an accepted motion verb) and later clears
// (once this clock has been advanced past the armed deadline).
void waSetNowMs(void* handle, uint32_t ms) {
  static_cast<WaHandle*>(handle)->clock.nowUs =
      static_cast<uint64_t>(ms) * 1000ull;
}

int waHasLiveMotionObligation(void* handle) {
  return static_cast<WaHandle*>(handle)->adapter.hasLiveMotionObligation()
             ? 1
             : 0;
}

// Sprint 005 ticket 004: the real WireAdapter::lastDone()/lastDoneReason()
// -- lets a test poll the completion channel directly, without needing
// to route through a SUBSEQUENT sequenced verb's own ack/nack (the
// production reading path, exercised separately by this ticket's
// ack/nack-based tests). Wire::DoneReason's DECLARATION-ORDER ordinal,
// as int -- same int-not-enum-class convention every other ctypes-
// facing result in this file already uses (e.g. waOnTlm()'s own int
// param/return).
uint32_t waLastDone(void* handle) {
  return static_cast<WaHandle*>(handle)->adapter.lastDone();
}
int waLastDoneReason(void* handle) {
  return static_cast<int>(
      static_cast<WaHandle*>(handle)->adapter.lastDoneReason());
}

// GO_TO_W's own PoseSource test double (FakePoseSource, tests/host/
// fake_pose_source.h) -- see this file's own header comment and
// engineGoToW()'s doc comment above.
void waSetPose(void* handle, float x, float y, float heading) {
  static_cast<WaHandle*>(handle)->pose.setPose(x, y, heading);
}

void waSetPoseSourceAvailable(void* handle, int available) {
  static_cast<WaHandle*>(handle)->poseSourceAvailable = available != 0;
}

// ---- sprint 004 ticket 004: buildSnapshot()'s own raw settable state
// -- RAW shim units in every case (0.1 mm for OTOS, mm/s for wheel
// speed, mm/cdeg for pose), never pre-scaled, so a test exercising the
// real WireAdapter::buildSnapshot() is exercising the adapter's OWN
// scale factors, not this shim's. ----

void waSetPoseRaw(void* handle, int x_mm, int y_mm, int heading_cdeg) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  h->poseXValue = x_mm;
  h->poseYValue = y_mm;
  h->poseHeadingCdeg = heading_cdeg;
}

void waSetOtosRaw(void* handle, int x_01mm, int y_01mm, int heading_cdeg) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  h->otosXRaw01mm = x_01mm;
  h->otosYRaw01mm = y_01mm;
  h->otosHeadingCdeg = heading_cdeg;
}

void waSetOtosConnected(void* handle, int connected) {
  static_cast<WaHandle*>(handle)->otosConnectedValue = connected != 0;
}

void waSetWheelSpeed(void* handle, int left_mms, int right_mms) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  h->wheelSpeedLeftMms = left_mms;
  h->wheelSpeedRightMms = right_mms;
}

// `what` is a diagValue() ordinal (see this file's own diagValue()
// comment) -- arms an override that wins over the real kernel/engine
// read until this handle is destroyed. Silently ignored if `what` is
// out of the override array's bounds.
void waSetDiagOverride(void* handle, int what, int value) {
  WaHandle* h = static_cast<WaHandle*>(handle);
  if (what < 0 || what >= WaHandle::kMaxDiagOverride) return;
  h->diagOverrideArmed[what] = true;
  h->diagOverrideValue[what] = value;
}

// ---- sprint 004 ticket 004: telemetry projection readback -----------

const Wire::Snapshot* waBuildSnapshot(void* handle) {
  return &static_cast<WaHandle*>(handle)->adapter.buildSnapshot();
}

int waSnapshotCount(const Wire::Snapshot* snapshot) {
  return static_cast<int>(snapshot->count);
}

const char* waSnapshotColumnName(const Wire::Snapshot* snapshot, int index) {
  return snapshot->columns[index].name;
}

int32_t waSnapshotColumnValue(const Wire::Snapshot* snapshot, int index) {
  return snapshot->columns[index].value;
}

int waSnapshotColumnHex(const Wire::Snapshot* snapshot, int index) {
  return snapshot->columns[index].hex ? 1 : 0;
}

void waEmitTelemetry(void* handle, const Wire::Snapshot* snapshot) {
  static_cast<WaHandle*>(handle)->handler.emitTelemetry(*snapshot);
}

// Returns Wire::Result's DECLARATION-ORDER ordinal, as int -- same
// int-not-enum-class convention every other ctypes-facing result in
// this file already uses (e.g. wvSetWheelsVResult's own int param).
int waOnTlm(void* handle, int mode) {
  return static_cast<int>(static_cast<WaHandle*>(handle)->adapter.onTlm(
      static_cast<Wire::TlmMode>(mode)));
}

int waHasLiveTelemetry(void* handle) {
  return static_cast<WaHandle*>(handle)->adapter.telemetryEnabled() ? 1 : 0;
}

// The real WireAdapter::consumeOneShotTelemetry() -- lets a test drive
// TLM NOW's own one-shot arm/consume cycle directly, the same way
// waOnTlm() above already exposes onTlm() directly, bypassing the wire
// grammar entirely.
int waConsumeOneShotTelemetry(void* handle) {
  return static_cast<WaHandle*>(handle)->adapter.consumeOneShotTelemetry()
             ? 1
             : 0;
}


void waSetTransportStatus(int wifi, int radio, int channel, int group) {
  diffDrive::g_statusWifi = wifi != 0;
  diffDrive::g_statusRadio = radio != 0;
  diffDrive::g_statusChannel = channel;
  diffDrive::g_statusGroup = group;
}
}  // extern "C"
