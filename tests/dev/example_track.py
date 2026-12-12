"""Camera-check a template example program (cutebot-robot-template/examples).

The robot must already run a TEST build of the example: the example as
main.ts plus a press.ts that maps `RUN press` to a button-A click. This
script places the robot on a start pose (dots.py's Placer, camera
corrected), checks the example's whole planned path against the field
limits less the 12 cm margin from that MEASURED pose, presses A over the
wire, records the camera track while the program runs, and scores each
planned corner and the final pose against the track.

The camera only aborts (ESTOP within WALL_CLEAR of the wall), never steers.

    APRILCAM_DAEMON_HOST=angst uv run --with intelhex --with zeroconf \\
        --with psutil --with matplotlib python tests/dev/example_track.py square
"""
import argparse
import json
import math
import sys
import time

from devlink import CAPTURES, Cam, fix, open_serial, settled, wrap
from dots_closure import FIELD_X, FIELD_Y, MARGIN, TightPlacer, inside

WALL_CLEAR = 8.0  # [cm]

# Each example: start pose (x, y, heading) and its steps, exactly as the
# example's button-A handler calls them: ('move', cm, deg) or ('goto', x, y).
EXAMPLES = {
    'square': ((-15.0, -15.0, 0.0), [('move', 30, 0), ('move', 0, 90)] * 4),
    'l-shape': ((-20.0, -12.0, 0.0), [('move', 40, 0), ('move', 0, 90), ('move', 25, 0)]),
    'z-shape': ((-15.0, 15.0, 0.0), [('move', 30, 0), ('move', 0, -135), ('move', 42.4, 0),
                                     ('move', 0, 135), ('move', 30, 0)]),
    'goto': ((-20.0, -20.0, 0.0), [('goto', 40, 0), ('goto', 0, 20), ('goto', 20, 20)]),
}


def plan(start, steps):
    """Ideal poses after each step; heading is None once a goto makes it uncertain."""
    x, y, h = start
    out = []
    for kind, a, b in steps:
        if kind == 'move':
            if a:  # straight (the examples never curve with move)
                x += a * math.cos(math.radians(h))
                y += a * math.sin(math.radians(h))
            if b and h is not None:
                h = wrap(h + b)
        else:
            hr = math.radians(h if h is not None else 0.0)
            x, y = x + a * math.cos(hr) - b * math.sin(hr), y + a * math.sin(hr) + b * math.cos(hr)
            h = wrap((h or 0.0) + math.degrees(math.atan2(b, a)))  # a split goto faces its bearing
        out.append((x, y, h))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('example', choices=sorted(EXAMPLES))
    ap.add_argument('--robot', default='zozet')
    ap.add_argument('--tag', type=int, default=57)
    ap.add_argument('--place', action='store_true', help='first park on the example start pose (camera corrected)')
    ap.add_argument('--limit', type=float, default=90.0, help='seconds before giving up on the run')
    a = ap.parse_args()
    start_goal, steps = EXAMPLES[a.example]

    cam = Cam(tag=a.tag).start()
    link = open_serial(a.robot)
    link.send('SET stall_clear 1')
    list(link.lines(0.5))

    p = settled(cam)
    print(f'found at ({p[0]:.1f},{p[1]:.1f}) hdg {p[2]:.1f}')
    if a.place:  # camera-corrected placement; off by default, the run starts where the robot is
        pl = TightPlacer(link, cam, turn=0)
        p = pl.park(p, start_goal[:2], start_goal[2], tol=2.0, tries=3)
        p = settled(cam)
        print(f'start ({p[0]:.1f},{p[1]:.1f}) hdg {p[2]:.1f}')

    want = plan(p, steps)
    for q in want:
        if not inside(q[0], q[1], MARGIN):
            sys.exit(f'ABORT pre-flight: planned point ({q[0]:.1f},{q[1]:.1f}) is inside the 12 cm margin; rerun with --place')
    print('pre-flight clear')

    link.send('RUN press')
    t0 = time.time()
    track = [(0.0, *p)]
    moved, still_since = False, None
    while time.time() - t0 < a.limit:
        q = fix(cam, 3)
        track.append((time.time() - t0, *q))
        if not inside(q[0], q[1], WALL_CLEAR):
            link.send('ESTOP')
            sys.exit(f'ESTOP: at ({q[0]:.1f},{q[1]:.1f}), within {WALL_CLEAR} cm of the wall')
        d = math.hypot(q[0] - track[-2][1], q[1] - track[-2][2])
        dh = abs(wrap(q[2] - track[-2][3]))
        if d > 0.15 or dh > 0.8:
            moved, still_since = True, None
        elif moved:
            still_since = still_since or time.time()
            if time.time() - still_since > 2.5:
                break
    end = settled(cam)
    track.append((time.time() - t0, *end))

    corners = []
    for i, w in enumerate(want):
        near = min(track, key=lambda r: math.hypot(r[1] - w[0], r[2] - w[1]))
        corners.append(dict(step=i + 1, want=[round(w[0], 1), round(w[1], 1)],
                            closest_cm=round(math.hypot(near[1] - w[0], near[2] - w[1]), 2)))
    last = want[-1]
    res = dict(example=a.example, robot=a.robot, start=[round(v, 2) for v in p],
               end=[round(v, 2) for v in end], want_end=[round(last[0], 2), round(last[1], 2)],
               end_err_cm=round(math.hypot(end[0] - last[0], end[1] - last[1]), 2),
               end_heading_err_deg=None if last[2] is None else round(wrap(end[2] - last[2]), 1),
               run_s=round(track[-1][0], 1), corners=corners, t=time.strftime('%Y-%m-%d %H:%M:%S'))
    print(json.dumps(res))

    out = CAPTURES / f'examples-{time.strftime("%Y%m%d")}'
    out.mkdir(parents=True, exist_ok=True)
    (out / f'{a.example}.json').write_text(json.dumps(dict(result=res, track=track), indent=1))
    try:
        import matplotlib
        matplotlib.use('Agg')
        import matplotlib.pyplot as plt
        fig, ax = plt.subplots(figsize=(7, 5))
        ax.add_patch(plt.Rectangle((-FIELD_X, -FIELD_Y), 2 * FIELD_X, 2 * FIELD_Y, fill=False))
        ax.plot([p[0]] + [w[0] for w in want], [p[1]] + [w[1] for w in want], 'o--', color='grey', label='planned')
        ax.plot([r[1] for r in track], [r[2] for r in track], '-', color='C1', label='camera')
        ax.set_aspect('equal')
        ax.legend()
        ax.set_title(f'{a.example} on {a.robot}: end {res["end_err_cm"]} cm off')
        fig.savefig(out / f'{a.example}.png', dpi=110)
    except ImportError:
        pass
    print('saved', out / f'{a.example}.json')
    link.close()
    cam.close()


if __name__ == '__main__':
    main()
