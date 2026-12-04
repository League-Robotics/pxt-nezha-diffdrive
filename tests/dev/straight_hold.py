"""Straight-leg heading hold on camera: from a camera-parked start, drive
--mm forward (gyro-steered MOVE_X), score heading change and cross-track
against the start pose; pivot 180 and repeat back. --legs legs in all.

    APRILCAM_DAEMON_HOST=angst uv run --with intelhex --with zeroconf \\
        --with psutil python tests/dev/straight_hold.py --robot zozet --tag 57
"""
import argparse
import math

from devlink import Cam, open_serial, send_move, settled, still_pose, wrap
from dots_closure import TightPlacer


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--robot', default='zozet')
    ap.add_argument('--tag', type=int, default=57)
    ap.add_argument('--mm', type=int, default=800)
    ap.add_argument('--legs', type=int, default=4)
    a = ap.parse_args()
    cam = Cam(tag=a.tag).start()
    link = open_serial(a.robot)
    half = a.mm / 20.0
    TightPlacer(link, cam, turn=0).park(settled(cam), (-half, 0.0), 0.0, tol=2.0, tries=2)
    for leg in range(a.legs):
        p0 = still_pose(cam, fixes=4)
        send_move(link, f'MOVE_X {a.mm} 0 120 20000', limit=30)
        p1 = still_pose(cam, fixes=4)
        h = math.radians(p0[2])
        dx, dy = p1[0] - p0[0], p1[1] - p0[1]
        along = dx * math.cos(h) + dy * math.sin(h)
        cross = -dx * math.sin(h) + dy * math.cos(h)
        print(f'leg {leg + 1} hdg {p0[2]:6.1f}: along {along:6.1f} cm, cross {cross:+5.1f} cm, '
              f'heading change {wrap(p1[2] - p0[2]):+5.2f} deg')
        send_move(link, 'MOVE_X 0 3142 0 15000', limit=20)
    link.close()
    cam.close()


if __name__ == '__main__':
    main()
