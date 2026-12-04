"""Orange-dots closure: odometry-only rectangle, camera-scored.

Places the robot on the SW orange dot facing east (camera-corrected,
dots.py's Placer), then drives the 100 x 60 cm dot rectangle
SW -> SE -> NE -> NW -> SW as four legs and four +90 deg pivots with NO
camera correction. Each corner is a settled camera fix scored against
its dot; the headline number is how far the final stop is from the SW
dot.

The camera is used only to abort, never to steer: before any motion the
whole projected rectangle is checked against the field limits less the
12 cm margin (.claude/rules/playfield-testing.md), and after every corner
the next leg is projected from the MEASURED pose and refused if it would
end within WALL_CLEAR of the physical wall.

    APRILCAM_DAEMON_HOST=angst uv run --with intelhex --with zeroconf \\
        --with psutil python tests/dev/dots_closure.py --robot zozet --tag 57
"""
import argparse
import json
import math
import sys
import time

from devlink import DOTS, Cam, open_serial, send_move, settled, status, wrap
from dots import Placer


class TightPlacer(Placer):
    """dots.py's Placer, pivoting at the default (calibrated) pivot speed and
    re-checking the heading until it is within 1.5 deg before any drive."""

    def face(self, p, h):
        for _ in range(4):
            if abs(wrap(h - p[2])) < 1.5:
                return p
            p = super().face(p, h)
        return p

FIELD_X, FIELD_Y = 67.15, 44.65   # [cm] half-extents
MARGIN = 12.0                      # [cm] pre-flight margin
WALL_CLEAR = 8.0                   # [cm] mid-run abort distance from the wall
ROUTE = [('SW', 'SE', 1000), ('SE', 'NE', 600), ('NE', 'NW', 1000), ('NW', 'SW', 600)]


def inside(x, y, margin):
    return abs(x) <= FIELD_X - margin and abs(y) <= FIELD_Y - margin


def leg_end(p, mm):
    h = math.radians(p[2])
    return p[0] + mm / 10.0 * math.cos(h), p[1] + mm / 10.0 * math.sin(h)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--robot', default='zozet')
    ap.add_argument('--tag', type=int, default=57)
    ap.add_argument('--cruise', type=int, default=120)
    ap.add_argument('--pivot', type=int, default=0)
    ap.add_argument('--log', default=None)
    a = ap.parse_args()

    cam = Cam(tag=a.tag).start()
    link = open_serial(a.robot)
    link.send('SET stall_clear 1')
    list(link.lines(0.5))
    print('status', status(link))

    p = settled(cam)
    print(f'found at ({p[0]:.1f},{p[1]:.1f}) hdg {p[2]:.1f}')
    pl = TightPlacer(link, cam, turn=0)
    # Stage mid-field first, so the approach to SW never runs along a wall.
    p = pl.park(p, (15.0, -15.0), 180.0, tol=3.0, tries=2)
    print(f'staged at ({p[0]:.1f},{p[1]:.1f}) hdg {p[2]:.1f}')
    p, first, fixes, err = pl.place(p, 'SW', 0.0)
    print(f'placed on SW: ({p[0]:.2f},{p[1]:.2f}) hdg {p[2]:.1f}, {err:.2f} cm off the dot after {fixes} fixes')

    # Pre-flight: the whole rectangle from the measured start, ideal turns.
    q = p
    for _, _, mm in ROUTE:
        x, y = leg_end(q, mm)
        if not inside(x, y, MARGIN):
            sys.exit(f'ABORT pre-flight: leg ends at ({x:.1f},{y:.1f}), outside the 12 cm margin')
        q = (x, y, wrap(q[2] + 90.0))
    print('pre-flight clear')

    start = p
    corners = []
    for frm, to, mm in ROUTE:
        x, y = leg_end(p, mm)
        if not inside(x, y, WALL_CLEAR):
            sys.exit(f'ABORT: next leg from measured ({p[0]:.1f},{p[1]:.1f}) hdg {p[2]:.1f} '
                     f'would end at ({x:.1f},{y:.1f}), within {WALL_CLEAR} cm of the wall')
        st = send_move(link, f'MOVE_X {mm} 0 {a.cruise} 20000', limit=30)
        after = settled(cam)
        moved = math.hypot(after[0] - p[0], after[1] - p[1])
        if moved < 0.6 * mm / 10.0:
            sys.exit(f'ABORT: leg {frm}->{to} asked {mm / 10:.0f} cm, moved {moved:.1f} ({st.get("reason")})')
        st = send_move(link, f'MOVE_X 0 1571 {a.pivot} 15000', limit=20)
        p2 = settled(cam)
        turned = wrap(p2[2] - after[2])
        if turned < 54.0:
            sys.exit(f'ABORT: pivot at {to} turned {turned:.1f} deg ({st.get("reason")})')
        dot = DOTS[to]
        e = math.hypot(p2[0] - dot[0], p2[1] - dot[1])
        corners.append(dict(dot=to, leg_cm=round(moved, 2), pivot_deg=round(turned, 1),
                            pose=[round(v, 2) for v in p2], err_cm=round(e, 2)))
        print(f'{to}: at ({p2[0]:.1f},{p2[1]:.1f}) hdg {p2[2]:.1f}; leg {moved:.1f} cm, '
              f'pivot {turned:.1f} deg; {e:.1f} cm from the {to} dot')
        p = p2

    res = dict(robot=a.robot, start=[round(v, 2) for v in start], corners=corners,
               closure_vs_dot_cm=round(math.hypot(p[0] - DOTS['SW'][0], p[1] - DOTS['SW'][1]), 2),
               closure_vs_start_cm=round(math.hypot(p[0] - start[0], p[1] - start[1]), 2),
               heading_err_deg=round(wrap(p[2] - start[2]), 1),
               t=time.strftime('%Y-%m-%d %H:%M:%S'))
    print(json.dumps(res))
    if a.log:
        with open(a.log, 'a') as f:
            f.write(json.dumps(res) + '\n')
    link.close()
    cam.close()


if __name__ == '__main__':
    main()
