"""Telling a Nezha from a Cutebot Pro by its version reply
(src/platform/board_detect.cpp). The two real rows are the replies
recorded from zozut and zetuv on 2026-12-11."""

import ctypes
import pathlib

import pytest

from test_kernel_harness import compile_shared_lib

_HERE = pathlib.Path(__file__).resolve().parent
_SRC = _HERE.parent.parent / "src"

ABSENT, UNKNOWN, NEZHA, CUTEBOT_PRO = -1, 0, 1, 2
SILENT = b"\x00\x00\x00"
FLOATING = b"\xff\xff\xff"


@pytest.fixture(scope="module")
def lib(tmp_path_factory):
    path = compile_shared_lib(
        tmp_path_factory,
        sources=[_SRC / "platform" / "board_detect.cpp",
                 _HERE / "board_detect_shim.cpp"],
        out_name="libboard_detect.so",
        production_flags=["-DDIFFDRIVE_HOST_BUILD"],
    )
    loaded = ctypes.CDLL(str(path))
    loaded.bdReset.argtypes = [ctypes.c_char_p, ctypes.c_char_p,
                               ctypes.c_int, ctypes.c_int]
    return loaded


@pytest.mark.parametrize("nezha,cutebot,expected", [
    (b"\x01\x00\x03", SILENT, NEZHA),        # zozut
    (SILENT, b"\x02\x00\x01", CUTEBOT_PRO),  # zetuv
    (SILENT, SILENT, UNKNOWN),
    (FLOATING, FLOATING, UNKNOWN),
])
def test_board_is_named_by_the_query_it_answers(lib, nezha, cutebot, expected):
    lib.bdReset(nezha, cutebot, 1, 1)
    assert lib.bdDetect() == expected
    assert lib.bdStrays() == 0


def test_a_nezha_is_found_after_a_cutebot_query_spoiled_its_reply(lib):
    """zozut, 2026-12-11: switched on after boot, it was never found,
    because each sweep's Cutebot query zeroed the next sweep's reply."""
    lib.bdReset(b"\x01\x00\x03", SILENT, 1, 1)
    lib.bdSpoil()
    assert lib.bdDetect() == NEZHA
    assert lib.bdDetect() == NEZHA


def test_a_nezha_is_never_sent_the_cutebot_query(lib):
    """It would spoil the driver's first encoder read."""
    lib.bdReset(b"\x01\x00\x03", SILENT, 1, 1)
    assert lib.bdDetect() == NEZHA
    assert lib.bdCutebotAsked() == 0


def test_no_ack_is_absent_after_a_single_transaction(lib):
    """One failed call can cost ~11 s on a stuck bus, so never a second."""
    lib.bdReset(b"\x01\x00\x03", SILENT, 0, 1)
    assert lib.bdDetect() == ABSENT
    assert lib.bdCalls() == 1


def test_a_failed_read_is_absent(lib):
    lib.bdReset(b"\x01\x00\x03", SILENT, 1, 0)
    assert lib.bdDetect() == ABSENT
    assert lib.bdCalls() == 2


def test_queries_are_copied_to_ram_before_they_are_sent():
    """The nRF52's I2C DMA cannot read flash, so a constant handed to the
    bus goes out as garbage. No host build can show that; pin the copy."""
    source = (_SRC / "platform" / "board_detect.cpp").read_text()
    assert "bus.write(kAddress, frame, len)" in source
    assert "bus.write(kAddress, query" not in source
