"""Per pivot: what the robot's estimator (gyro-fused) heading says it
turned vs what the camera says. Separates "the closure did not correct"
from "the gyro itself is off".

    APRILCAM_DAEMON_HOST=angst uv run --with intelhex --with zeroconf \\
        --with psutil python tests/dev/pivot_vs_gyro.py --robot zozet --tag 57
"""
import argparse
import statistics

from devlink import Cam, open_serial, send_move, settled, tlm, wrap


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--robot', default='zozet')
    ap.add_argument('--tag', type=int, default=57)
    ap.add_argument('--n', type=int, default=6)
    ap.add_argument('--deg', type=float, default=90.0)
    a = ap.parse_args()
    cam = Cam(tag=a.tag).start()
    link = open_serial(a.robot)
    c0 = settled(cam)
    r0 = tlm(link)
    rows = []
    for i in range(2 * a.n):
        sign = 1 if i < a.n else -1
        send_move(link, f'MOVE_X 0 {int(sign * a.deg * 17.453292)} 0 15000', limit=20)
        c1 = settled(cam)
        r1 = tlm(link)
        est = wrap((r1['h'] - r0['h']) / 100.0) * sign
        camd = wrap(c1[2] - c0[2]) * sign
        rows.append((sign, est, camd))
        print(f'{"L" if sign > 0 else "R"}: estimator {est:6.2f}  camera {camd:6.2f}  diff {camd - est:+5.2f}')
        c0, r0 = c1, r1
    for sign, name in ((1, 'left'), (-1, 'right')):
        e = [r[1] for r in rows if r[0] == sign]
        c = [r[2] for r in rows if r[0] == sign]
        d = [r[2] - r[1] for r in rows if r[0] == sign]
        print(f'{name}: estimator mean {statistics.mean(e):.2f} sd {statistics.stdev(e):.2f} | '
              f'camera mean {statistics.mean(c):.2f} sd {statistics.stdev(c):.2f} | '
              f'cam-est mean {statistics.mean(d):+.2f} sd {statistics.stdev(d):.2f}')
    link.close()
    cam.close()


if __name__ == '__main__':
    main()
