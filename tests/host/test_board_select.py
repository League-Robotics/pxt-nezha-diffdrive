"""Runtime board selection (src/platform/board_select.cpp).

One firmware image carries both board drivers; the board is chosen once
per boot, before the robot is first used, and latched after that. Each
test loads its own copy of the library, because the selection is
process-lifetime state, exactly as on the robot.
"""

import ctypes
import pathlib

import pytest

from test_kernel_harness import compile_shared_lib

_HERE = pathlib.Path(__file__).resolve().parent
_SRC = _HERE.parent.parent / "src"


def _build(tmp_path_factory, name, baked=None):
    flags = ["-DDIFFDRIVE_HOST_BUILD"]
    if baked:
        flags.append(f"-DDIFFDRIVE_BOARD={baked}")
    path = compile_shared_lib(
        tmp_path_factory,
        sources=[_SRC / "platform" / "board_select.cpp",
                 _HERE / "board_select_shim.cpp"],
        out_name=f"libboard_select_{name}.so",
        production_flags=flags,
    )
    lib = ctypes.CDLL(str(path))
    lib.bsRole.restype = ctypes.c_char_p
    lib.bsSelect.argtypes = [ctypes.c_int]
    return lib


def test_no_board_by_default(tmp_path_factory):
    lib = _build(tmp_path_factory, "none")
    assert lib.bsActive() == 0
    assert lib.bsSelected() == 0
    assert lib.bsRole() == b"NOBOT"
    assert lib.bsDiag() == 0
    assert lib.bsMotorsConnected() == 0


@pytest.mark.parametrize("kind,role,diag", [
    (1, b"NEZHA2", 111),
    (2, b"CUTEBOTPRO", 222),
])
def test_selected_board_gets_every_call(tmp_path_factory, kind, role, diag):
    lib = _build(tmp_path_factory, f"sel{kind}")
    assert lib.bsSelect(kind) == 1
    assert lib.bsActive() == kind
    assert lib.bsSelected() == 1
    assert lib.bsRole() == role
    assert lib.bsDiag() == diag
    assert lib.bsMotorsConnected() == 1


def test_bake_is_the_default_and_a_stored_board_overrides_it(tmp_path_factory):
    lib = _build(tmp_path_factory, "baked", baked="DIFFDRIVE_BOARD_NEZHA")
    assert lib.bsSelect(2) == 1
    assert lib.bsRole() == b"CUTEBOTPRO"


def test_baked_board_without_a_request(tmp_path_factory):
    lib = _build(tmp_path_factory, "bakedonly",
                 baked="DIFFDRIVE_BOARD_CUTEBOT_PRO")
    assert lib.bsActive() == 2


def test_selection_latches_on_first_use(tmp_path_factory):
    lib = _build(tmp_path_factory, "latch")
    assert lib.bsSelect(1) == 1
    assert lib.bsActive() == 1
    assert lib.bsSelect(2) == 0
    assert lib.bsActive() == 1


def test_unknown_board_is_refused(tmp_path_factory):
    lib = _build(tmp_path_factory, "unknown")
    assert lib.bsSelect(3) == 0
    assert lib.bsSelect(0) == 0
    assert lib.bsActive() == 0


@pytest.mark.parametrize("kind,has_wifi", [(0, 1), (1, 1), (2, 0)])
def test_only_the_cutebot_has_no_wifi_connector(tmp_path_factory, kind, has_wifi):
    lib = _build(tmp_path_factory, f"wifi{kind}")
    if kind:
        assert lib.bsSelect(kind) == 1
    assert lib.bsHasWifi() == has_wifi


@pytest.mark.parametrize("found,stored", [(1, 2), (2, 1)])
def test_the_motor_boards_answer_beats_a_stored_board(
        tmp_path_factory, found, stored):
    """A micro:bit moved to another chassis carries its old setting along
    (zozut, 2026-12-11: stored cutebot-pro, sitting on a Nezha)."""
    lib = _build(tmp_path_factory, f"moved{found}")
    lib.bsSetFound(found)
    assert lib.bsSelect(stored) == 1
    assert lib.bsActive() == found
    assert lib.bsDetected() == 1


def test_the_motor_boards_answer_beats_the_bake(tmp_path_factory):
    lib = _build(tmp_path_factory, "bakewrong", baked="DIFFDRIVE_BOARD_NEZHA")
    lib.bsSetFound(2)
    assert lib.bsRole() == b"CUTEBOTPRO"


def test_no_motor_board_means_no_board_whatever_is_stored(tmp_path_factory):
    lib = _build(tmp_path_factory, "absent", baked="DIFFDRIVE_BOARD_NEZHA")
    lib.bsSetFound(-1)
    assert lib.bsSelect(2) == 1
    assert lib.bsRole() == b"NOBOT"
    assert lib.bsSelected() == 0
    assert lib.bsDetected() == 0


def test_the_board_is_probed_once_per_boot(tmp_path_factory):
    lib = _build(tmp_path_factory, "once")
    lib.bsSetFound(1)
    assert lib.bsProbes() == 0
    lib.bsActive()
    lib.bsSetFound(2)
    assert lib.bsActive() == 1
    assert lib.bsSelected() == 1
    assert lib.bsProbes() == 1
