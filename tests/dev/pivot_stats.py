"""Pivot accuracy in place: N left then N right 90 deg pivots at the
default pivot speed, each scored by a settled camera fix. Parks at
--at first (camera-corrected, dots_closure.TightPlacer). Prints the mean
and spread per direction and the rotational_slip that would make the
mean exactly 90.

    APRILCAM_DAEMON_HOST=angst uv run --with intelhex --with zeroconf \\
        --with psutil python tests/dev/pivot_stats.py --robot zozet --tag 57
"""
import argparse
import statistics

from devlink import Cam, open_serial, send_move, settled, wrap
from dots_closure import TightPlacer


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--robot', default='zozet')
    ap.add_argument('--tag', type=int, default=57)
    ap.add_argument('--n', type=int, default=8)
    ap.add_argument('--slip', type=float, required=True, help='rotational_slip in force')
    a = ap.parse_args()
    cam = Cam(tag=a.tag).start()
    link = open_serial(a.robot)
    p = settled(cam)
    p = TightPlacer(link, cam, turn=0).park(p, (0.0, 0.0), 0.0, tol=3.0, tries=2)
    print(f'parked at ({p[0]:.1f},{p[1]:.1f}) hdg {p[2]:.1f}')
    out = {}
    for sign, name in ((1, 'left'), (-1, 'right')):
        turns = []
        for _ in range(a.n):
            send_move(link, f'MOVE_X 0 {sign * 1571} 0 15000', limit=20)
            q = settled(cam)
            turns.append(sign * wrap(q[2] - p[2]))
            p = q
        out[name] = turns
        print(f'{name}: ' + ' '.join(f'{t:.1f}' for t in turns)
              + f'  mean {statistics.mean(turns):.2f} sd {statistics.stdev(turns):.2f}')
    m = statistics.mean(out['left'] + out['right'])
    print(f'overall mean {m:.2f} deg -> slip {a.slip * m / 90.0:.4f} would centre it on 90')
    link.close()
    cam.close()


if __name__ == '__main__':
    main()
