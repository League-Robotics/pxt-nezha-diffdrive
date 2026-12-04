"""MOVE_X pure pivots close on the gyro heading.

The Cutebot Pro V2.1's board gyro made the estimator a heading reference
on that robot; MotionEngine::moveX() now hands a pure pivot to the same
pivot closure goToW() uses: after the encoder pivot settles, read the
estimator heading and pivot out the residual. Played against the true
two-wheel robot of pose_estimator_shim.cpp with rotational slip.
"""
import ctypes
import math

import pytest

from test_goto_block_regression import _FULL_DUTY_VELOCITY, _PERIOD_MS
from test_pivot_closure import DEG, LANDING, _rig, _wrap
from test_pivot_closure import lib as closure_lib  # noqa: F401 -- fixture
from test_pose_estimator import ENCODERS_ONLY, GYRO_ONLY
from test_pose_estimator import lib as estimator_lib  # noqa: F401 -- fixture


@pytest.fixture
def lib(closure_lib):
    lib = closure_lib
    f, u, i = ctypes.c_float, ctypes.c_uint32, ctypes.c_int
    lib.peMoveX.argtypes = [ctypes.c_void_p, f, f, f, u, i]
    return lib


def _pivot(lib, rig, p, degrees, use_heading=1):
    start = lib.peTruthHeading(rig.h)
    lib.peMoveX(rig.h, 0.0, degrees * DEG, p["speed"], 20000, use_heading)
    ticks = lib.peRunMove(rig.h, _FULL_DUTY_VELOCITY, _PERIOD_MS, 6000)
    assert ticks < 6000
    return _wrap(lib.peTruthHeading(rig.h) - start) / DEG


@pytest.mark.parametrize("slip", [1.0, 1.03, 1.05, 0.95])
@pytest.mark.parametrize("degrees", [90, -90, 180, 45, -135])
def test_gyro_closed_pivot_lands_on_truth(lib, slip, degrees):
    rig, p = _rig(lib, GYRO_ONLY, slip)
    try:
        turned = _pivot(lib, rig, p, degrees)
        assert abs(_wrap((turned - degrees) * DEG) / DEG) < LANDING
        assert lib.pePivotCorrections(rig.h) <= 3
        assert not lib.pePivotTimedOut(rig.h)
    finally:
        rig.close()


def test_without_a_heading_source_slip_misses(lib):
    rig, p = _rig(lib, GYRO_ONLY, 1.05)
    try:
        turned = _pivot(lib, rig, p, 90, use_heading=0)
        assert abs(turned - 90) > 3.0
        assert lib.pePivotCorrections(rig.h) == 0
    finally:
        rig.close()


def test_encoders_only_ignores_the_heading_source(lib):
    results = []
    for use in (0, 1):
        rig, p = _rig(lib, ENCODERS_ONLY, 1.05)
        try:
            results.append(_pivot(lib, rig, p, 90, use_heading=use))
            assert lib.pePivotCorrections(rig.h) == 0
        finally:
            rig.close()
    assert results[0] == results[1]


def test_a_straight_is_not_closed(lib):
    rig, p = _rig(lib, GYRO_ONLY, 1.05)
    try:
        lib.peMoveX(rig.h, 300.0, 0.0, p["speed"], 20000, 1)
        assert lib.peRunMove(rig.h, _FULL_DUTY_VELOCITY, _PERIOD_MS, 6000) < 6000
        assert lib.pePivotCorrections(rig.h) == 0
    finally:
        rig.close()


# ---------------------------------------------------------------------------
# A forward MOVE_X straight holds the line it starts on (goToW()'s
# cross-track steering against the estimator) on a chassis that curves.
# ---------------------------------------------------------------------------


def _straight(lib, rig, p, distance, use_heading):
    lib.peSetWheelScale.argtypes = [ctypes.c_void_p, ctypes.c_float, ctypes.c_float]
    lib.peSetWheelScale(rig.h, 1.0, 1.03)  # right wheel truly 3 % long
    x0, y0, h0 = lib.peTruthX(rig.h), lib.peTruthY(rig.h), lib.peTruthHeading(rig.h)
    lib.peMoveX(rig.h, distance, 0.0, p["speed"], 30000, use_heading)
    assert lib.peRunMove(rig.h, _FULL_DUTY_VELOCITY, _PERIOD_MS, 12000) < 12000
    dx, dy = lib.peTruthX(rig.h) - x0, lib.peTruthY(rig.h) - y0
    cross = -dx * math.sin(h0) + dy * math.cos(h0)
    along = dx * math.cos(h0) + dy * math.sin(h0)
    return along, cross, _wrap(lib.peTruthHeading(rig.h) - h0) / DEG


def test_curving_straight_drifts_without_a_heading_source(lib):
    rig, p = _rig(lib, GYRO_ONLY)
    try:
        along, cross, turned = _straight(lib, rig, p, 1000.0, 0)
        assert abs(turned) > 10.0
        assert abs(cross) > 50.0
    finally:
        rig.close()


def test_gyro_steered_straight_holds_the_line(lib):
    rig, p = _rig(lib, GYRO_ONLY)
    try:
        along, cross, turned = _straight(lib, rig, p, 1000.0, 1)
        assert abs(turned) < 1.0
        assert abs(cross) < 10.0
        # The encoders count 1000 mm; the long right wheel makes the true
        # centre travel ~1.5 % more, which no heading reference can see.
        assert along == pytest.approx(1015.0, abs=10.0)
    finally:
        rig.close()


# ---------------------------------------------------------------------------
# A MOVE_X figure keeps one heading frame: a pivot turns from the heading
# the last command meant to end on, a straight drives along it, so a leg's
# end-of-leg heading error is not carried round the figure.
# ---------------------------------------------------------------------------


def _rectangle(lib, rig, p, use_heading):
    # The Cutebot board gyro: no bias fit in motion (CutebotGyro::biasFromMotion).
    lib.peGyroBiasFromMotion.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.peGyroBiasFromMotion(rig.h, 0)
    lib.peSetWheelScale.argtypes = [ctypes.c_void_p, ctypes.c_float, ctypes.c_float]
    lib.peSetWheelScale(rig.h, 1.0, 1.02)
    x0, y0, h0 = lib.peTruthX(rig.h), lib.peTruthY(rig.h), lib.peTruthHeading(rig.h)
    for leg in (1000.0, 600.0, 1000.0, 600.0):
        lib.peMoveX(rig.h, leg, 0.0, p["speed"], 30000, use_heading)
        assert lib.peRunMove(rig.h, _FULL_DUTY_VELOCITY, _PERIOD_MS, 12000) < 12000
        lib.peMoveX(rig.h, 0.0, 90.0 * DEG, p["speed"], 20000, use_heading)
        assert lib.peRunMove(rig.h, _FULL_DUTY_VELOCITY, _PERIOD_MS, 6000) < 6000
    closure = math.hypot(lib.peTruthX(rig.h) - x0, lib.peTruthY(rig.h) - y0)
    return closure, _wrap(lib.peTruthHeading(rig.h) - h0) / DEG


def test_rectangle_closes_in_heading_and_position_with_the_gyro(lib):
    rig, p = _rig(lib, GYRO_ONLY, 1.03)
    try:
        closure, heading = _rectangle(lib, rig, p, 1)
        assert abs(heading) < 1.0
        assert closure < 25.0
    finally:
        rig.close()


def test_rectangle_drifts_without_the_gyro(lib):
    rig, p = _rig(lib, GYRO_ONLY, 1.03)
    try:
        closure, heading = _rectangle(lib, rig, p, 0)
        assert abs(heading) > 5.0
        assert closure > 100.0
    finally:
        rig.close()


def test_a_robot_turned_by_hand_pivots_from_where_it_points(lib):
    rig, p = _rig(lib, GYRO_ONLY)
    try:
        lib.peHand.argtypes = [ctypes.c_void_p] + [ctypes.c_float] * 4 + [ctypes.c_int]
        _pivot(lib, rig, p, 90)                 # intended heading is now 90
        for _ in range(50):                     # a hand turns it 45 deg in 0.5 s
            lib.peHand(rig.h, 0.01, 0.0, 0.0, 45.0 * DEG / 0.5, 1)
        for _ in range(100):                    # and lets it settle
            lib.peHand(rig.h, 0.01, 0.0, 0.0, 0.0, 1)
        turned = _pivot(lib, rig, p, 90)
        assert abs(turned - 90.0) < LANDING     # not 45: the old frame is dropped
    finally:
        rig.close()


# ---------------------------------------------------------------------------
# No speed ceiling by default (2026-12-04): a held drive gets the speed it
# asks for, up to what the motors deliver.
# ---------------------------------------------------------------------------


def test_held_drive_is_not_capped_at_250(lib):
    rig, p = _rig(lib, GYRO_ONLY)
    try:
        lib.peSetLimits(rig.h, p["accel"], p["decel"], 0.0, p["omega_max"])  # v_max 0 = none
        lib.peWheelsV.argtypes = [ctypes.c_void_p, ctypes.c_float, ctypes.c_float, ctypes.c_uint32]
        x0 = lib.peTruthX(rig.h)
        lib.peRunTicks.argtypes = [ctypes.c_void_p, ctypes.c_float, ctypes.c_uint32, ctypes.c_uint32]
        lib.peWheelsV(rig.h, 600.0, 600.0, 6000)
        lib.peRunTicks(rig.h, _FULL_DUTY_VELOCITY, _PERIOD_MS, 6000 // _PERIOD_MS)
        travelled = lib.peTruthX(rig.h) - x0
        # Capped at 250 mm/s, 6 s covers well under 1500 mm.
        assert travelled > 2000.0
    finally:
        rig.close()
