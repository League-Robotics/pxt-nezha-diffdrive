"""Protocol::serviceWifi() prints no DBG:wifi line when there is nothing
to report. protocol.cpp is target-only, so this pins its source; the
predicates it calls are host-tested in test_board_select.py and
test_wifi_link.py.
"""
import pathlib
import re

_SRC = pathlib.Path(__file__).resolve().parent.parent.parent / "src"


def _service_wifi():
    text = (_SRC / "comms" / "protocol.cpp").read_text()
    body = text.split("void Protocol::serviceWifi() {", 1)[1].split("\n}\n", 1)[0]
    return re.sub(r"//[^\n]*", "", body)


def test_a_board_without_wifi_returns_before_anything_else():
    assert _service_wifi().strip().startswith("if (!boardHasWifi()) return;")


def test_the_periodic_line_skips_a_disabled_link_and_an_absent_module():
    body = _service_wifi()
    absent = body.index("if (wifiLink_.moduleAbsent())")
    periodic = body.index("kWifiDebugPeriod")
    assert absent < body.index("} else if (stateChanged ||") < periodic
    assert "wifiLink_.state() != WifiLink::kDisabled" in body[absent:periodic]
