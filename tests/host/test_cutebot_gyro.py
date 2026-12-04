"""CutebotGyro: the Cutebot Pro V2.1 board's own gyro, read as 0xA0 [7].

The slot is Int32LE tenths of a degree, CCW+, accumulating (MEASURED on
zozet 2026-12-04 against the overhead camera). Present only on board
firmware 2.1 or later. Driven over the simulated board
(sim_cutebot_bus.h) through cutebot_port_shim.cpp.
"""
import ctypes
import math

import pytest

from test_cutebot_port import lib as port_lib  # noqa: F401 -- fixture

OK, FAILED = 0, 1


@pytest.fixture
def lib(port_lib):
    lib = port_lib
    vp, i, u = ctypes.c_void_p, ctypes.c_int, ctypes.c_uint
    lib.cpCreate.restype = vp
    lib.cpCreate.argtypes = [ctypes.c_float, ctypes.c_float, ctypes.c_float]
    lib.cpDestroy.argtypes = [vp]
    lib.cpSetVersion.argtypes = [vp, i, i, i]
    lib.cpSetGyroTenths.argtypes = [vp, i]
    lib.cpSetGyroClock.argtypes = [u]
    lib.cpGyroCreate.argtypes = [vp]
    lib.cpGyroCreate.restype = vp
    lib.cpGyroDestroy.argtypes = [vp]
    for name in ("cpGyroBegin", "cpGyroPresent", "cpGyroRead"):
        getattr(lib, name).argtypes = [vp]
        getattr(lib, name).restype = i
    for name in ("cpGyroHeading", "cpGyroRate"):
        getattr(lib, name).argtypes = [vp]
        getattr(lib, name).restype = ctypes.c_float
    lib.cpArmNack.argtypes = [vp]
    return lib


@pytest.fixture
def board(lib):
    h = lib.cpCreate(0.05, 0.0, 1000.0)
    g = lib.cpGyroCreate(h)
    yield h, g
    lib.cpGyroDestroy(g)
    lib.cpDestroy(h)


@pytest.mark.parametrize("version,present", [
    ((2, 1, 4), 1), ((2, 1, 0), 1), ((3, 0, 0), 1), ((2, 0, 5), 0), ((1, 9, 9), 0),
])
def test_present_only_on_firmware_two_one_or_later(lib, board, version, present):
    h, g = board
    lib.cpSetVersion(h, *version)
    assert lib.cpGyroBegin(g) == present
    assert lib.cpGyroPresent(g) == present


def test_decodes_tenths_ccw_positive_wrapped(lib, board):
    h, g = board
    assert lib.cpGyroBegin(g) == 1
    for tenths, want_deg in [(938, 93.8), (-1076, -107.6), (16267, -173.3),
                             (-16267, 173.3), (1800, 180.0)]:
        lib.cpSetGyroTenths(h, tenths)
        assert lib.cpGyroRead(g) == OK
        assert math.degrees(lib.cpGyroHeading(g)) == pytest.approx(want_deg, abs=1e-3)


def test_rate_is_the_change_over_the_time_between_reads(lib, board):
    h, g = board
    lib.cpSetGyroClock(1000)
    lib.cpSetGyroTenths(h, 0)
    assert lib.cpGyroBegin(g) == 1
    lib.cpSetGyroClock(1100)
    lib.cpSetGyroTenths(h, 90)  # 9 deg in 0.1 s
    assert lib.cpGyroRead(g) == OK
    assert math.degrees(lib.cpGyroRate(g)) == pytest.approx(90.0, rel=1e-4)


def test_a_failed_bus_read_is_reported_and_keeps_the_last_heading(lib, board):
    h, g = board
    lib.cpSetGyroTenths(h, 450)
    assert lib.cpGyroBegin(g) == 1
    lib.cpArmNack(h)
    lib.cpSetGyroTenths(h, 900)
    assert lib.cpGyroRead(g) == FAILED
    assert math.degrees(lib.cpGyroHeading(g)) == pytest.approx(45.0, abs=1e-3)
