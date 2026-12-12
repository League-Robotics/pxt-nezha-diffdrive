"""Peak vs final heading of +90 deg pivots, camera-measured, one per cruise.

    APRILCAM_DAEMON_HOST=angst uv run --with intelhex --with zeroconf --with psutil \\
        python tests/dev/pivot_overshoot.py --cruise 0 95 0 95
"""
import argparse
import json

from devlink import Cam, fix, open_serial, send_move, settled, wrap

ap = argparse.ArgumentParser()
ap.add_argument('--robot', default='zozet')
ap.add_argument('--tag', type=int, default=57)
ap.add_argument('--set', nargs='*', default=[], help='FIELD=VALUE, RAM only, sent before the pivots')
ap.add_argument('--cruise', type=int, nargs='+', default=[0, 95])
a = ap.parse_args()
cam = Cam(tag=a.tag).start()
link = open_serial(a.robot)
for kv in a.set:
    k, v = kv.split('=')
    link.send(f'SET {k} {v}'); link.send(f'GET {k}')
    print([l for l in link.lines(1.0) if l.startswith('get')])
link.send('GET omega_floor'); print([l for l in link.lines(1.0) if l.startswith('get')])
for c in a.cruise:
    p = settled(cam)
    peak = [0.0]

    def poll():
        q = fix(cam, 1)
        d = wrap(q[2] - p[2])
        if d > peak[0]:
            peak[0] = d
    st = send_move(link, f'MOVE_X 0 1571 {c} 15000', on_poll=poll)
    q = settled(cam)
    print(json.dumps(dict(cruise=c, peak=round(peak[0], 1), final=round(wrap(q[2] - p[2]), 1),
                          reason=st.get('reason'), sens=st.get('sens'))))
link.close()
cam.close()
