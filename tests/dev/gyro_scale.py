"""Gyro scale against the camera: pivot through whole revolutions and
compare the camera heading at the end with the start. Ending on the same
facing cancels the camera's orientation-dependent yaw error, so the
residual over N*360 deg is the gyro-closed rotation's scale error.

    APRILCAM_DAEMON_HOST=angst uv run --with intelhex --with zeroconf \\
        --with psutil python tests/dev/gyro_scale.py --robot zozet --tag 57
"""
import argparse

from devlink import Cam, open_serial, send_move, still_pose, wrap


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--robot', default='zozet')
    ap.add_argument('--tag', type=int, default=57)
    ap.add_argument('--revs', type=int, default=2)
    a = ap.parse_args()
    cam = Cam(tag=a.tag).start()
    link = open_serial(a.robot)
    for sign, name in ((1, 'left'), (-1, 'right')):
        p0 = still_pose(cam)
        for _ in range(4 * a.revs):
            send_move(link, f'MOVE_X 0 {sign * 1571} 0 15000', limit=20)
        p1 = still_pose(cam)
        err = wrap(p1[2] - p0[2]) * sign  # [deg] extra rotation in the turn direction
        total = 360.0 * a.revs
        print(f'{name}: {a.revs} rev -> {err:+.2f} deg over {total:.0f} '
              f'({100.0 * err / total:+.2f} %); moved {((p1[0]-p0[0])**2 + (p1[1]-p0[1])**2) ** 0.5:.1f} cm')
    link.close()
    cam.close()


if __name__ == '__main__':
    main()
