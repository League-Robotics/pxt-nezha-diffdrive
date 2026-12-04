"""Held-drive speed on camera: WHEELS_V <v> <v> <ms>, scored as camera
distance / time. Optional --vmax sets v_max first. Checks the room ahead
against the field limits before driving.

    APRILCAM_DAEMON_HOST=angst uv run --with intelhex --with zeroconf \\
        --with psutil python tests/dev/speed_check.py --v 400 --ms 1000
"""
import argparse
import math
import sys
import time

from devlink import Cam, open_serial, settled, status

FIELD_X, FIELD_Y, MARGIN = 67.15, 44.65, 12.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--robot', default='zozet')
    ap.add_argument('--tag', type=int, default=57)
    ap.add_argument('--v', type=int, default=400)
    ap.add_argument('--ms', type=int, default=1000)
    ap.add_argument('--vmax', type=float, default=None)
    ap.add_argument('--accel', type=float, default=None, help='SET accel and decel first [mm/s^2]')
    a = ap.parse_args()
    cam = Cam(tag=a.tag).start()
    link = open_serial(a.robot)
    if a.accel is not None:
        link.send(f'SET accel {a.accel}')
        link.send(f'SET decel {a.accel}')
        list(link.lines(0.5))
    if a.vmax is not None:
        link.send(f'SET v_max {a.vmax}')
        list(link.lines(0.5))
    p0 = settled(cam)
    reach = a.v * a.ms / 10000.0 + 15.0  # [cm] commanded travel + coast allowance
    h = math.radians(p0[2])
    ex, ey = p0[0] + reach * math.cos(h), p0[1] + reach * math.sin(h)
    if abs(ex) > FIELD_X - MARGIN or abs(ey) > FIELD_Y - MARGIN:
        sys.exit(f'ABORT: {reach:.0f} cm ahead ends at ({ex:.1f},{ey:.1f}), outside the margin')
    t0 = time.time()
    link.send(f'WHEELS_V {a.v} {a.v} {a.ms}')
    samples = []
    while time.time() - t0 < a.ms / 1000.0 + 1.5:
        f = cam.latest
        if f:
            samples.append((time.time() - t0, f[0], f[1]))
        time.sleep(0.05)
    p1 = settled(cam)
    st = status(link)
    d = math.hypot(p1[0] - p0[0], p1[1] - p0[1])
    # Peak speed over 0.3 s windows of the camera track.
    peak = 0.0
    for i, (t, x, y) in enumerate(samples):
        for t2, x2, y2 in samples[i + 1:]:
            if t2 - t >= 0.3:
                peak = max(peak, math.hypot(x2 - x, y2 - y) * 10.0 / (t2 - t))
                break
    print(f'v={a.v} ms={a.ms} vmax={a.vmax}: moved {d:.1f} cm (mean {d * 10000.0 / a.ms:.0f} mm/s '
          f'over the lease), peak {peak:.0f} mm/s, reason={st.get("reason")}')
    link.close()
    cam.close()


if __name__ == '__main__':
    main()
