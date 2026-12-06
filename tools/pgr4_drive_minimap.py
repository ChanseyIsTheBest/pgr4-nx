#!/usr/bin/env python3
"""pgr4-nx (2026-12-06, the PGO training on a driven race; the user: "During pgo training make sure you drive forward
not just sit still", "Try and drive on tokyo on time attack"): drives PGR4's car on the console over sys-botbase,
steered by the game's minimap. PGR4 has no autopilot, and blind steering (tools/console_drive.py's steady stick, or a
wandering one) pins the car on the first barrier: Tokyo's Shinjuku Kabukicho Loop starts at a right-hand hairpin.

Each loop takes a screenshot (pixelPeek, about 1.2 s with the transfer; the game stalls about 250 ms of it), finds the
minimap's orange arrow (the car, always heading up; the map option "Zoomed", the default) and the white route line
through it, takes the branch of the route closest to straight ahead at 20-42 pixels from the arrow, and steers toward
it (left stick x). The throttle (ZR) stays on, but for sharp turns taken fast (the picture's change between two
screenshots stands for the speed): off, and a brake tap in very sharp ones. When the picture stops changing on the
throttle (stuck on a barrier), a reverse with the stick the other way. When the game shows WRONG WAY (after a spin),
the other branch (turn round).

With one screenshot a second the car must be slow: Time Attack, VEHICLE, Class G, the Mini Cooper S (it laps Tokyo at
15-60 mph, a spin now and then that the WRONG WAY check undoes); a fast car spins on the throttle (the Ultimate Aero TT,
the default, spun in circles at the start).

    python tools/pgr4_drive_minimap.py OUT SECONDS [--save 25] [--gain 1.6] [--fast 14]

Writes OUT/drive_mm.log (one line a loop) and every SAVE-th screenshot. Only sys-botbase presses and pixelPeek; nothing
on the SD card. Needs Pillow.
"""
import argparse
import io
import math
import os
import sys
import time

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import switch_remote as sr  # noqa: E402

REGION = (30, 470, 320, 715)  # the minimap's corner of the 1280x720 screen


def grab(bot):
    raw = bytes.fromhex(bot.ask('pixelPeek', timeout=30.0))
    return raw, Image.open(io.BytesIO(raw)).convert('RGB')


def branches(whites, ax, ay, r0, r1):
    """The route's branches crossing the ring r0..r1 around the arrow: [(angle in degrees: 0 up, + right; pixels)]."""
    angles = []
    for (x, y) in whites:
        dx, dy = x - ax, y - ay
        if r0 <= math.hypot(dx, dy) <= r1:
            angles.append(math.degrees(math.atan2(dx, -dy)))
    if not angles:
        return []
    angles.sort()
    clusters = [[angles[0]]]
    for a in angles[1:]:
        if a - clusters[-1][-1] > 25:
            clusters.append([a])
        else:
            clusters[-1].append(a)
    if len(clusters) > 1 and clusters[0][0] + 360 - clusters[-1][-1] <= 25:  # a branch across +-180
        clusters[0] = [a + 360 for a in clusters[-1]] + clusters[0]
        clusters.pop()
    out = []
    for c in clusters:
        if len(c) >= 4:
            m = (sum(c) / len(c) + 180) % 360 - 180
            out.append((m, len(c)))
    return out


def analyse(im):
    """(arrow x, y, the branches near the arrow (20-42 px), the branches farther on (40-65 px)) or None when there is
    no arrow."""
    x0, y0, _, _ = REGION
    crop = im.crop(REGION)
    w, h = crop.size
    px = crop.load()
    ox, oy, on = 0, 0, 0
    whites = []
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            if r > 200 and 110 < g < 200 and b < 80:
                ox += x
                oy += y
                on += 1
            elif r > 190 and g > 190 and b > 190:
                whites.append((x, y))
    if on < 25:
        return None
    ax, ay = ox / on, oy / on
    return ax + x0, ay + y0, branches(whites, ax, ay, 20, 42), branches(whites, ax, ay, 45, 78)


def angle_diff(a, b):
    return (a - b + 180) % 360 - 180


def wrong_way(im):
    """The game's WRONG WAY banner (white letters outlined in red, above the car)."""
    px = im.load()
    w = r = 0
    for y in range(315, 360, 2):
        for x in range(520, 780, 2):
            p = px[x, y]
            if p[0] > 225 and p[1] > 225 and p[2] > 225:
                w += 1
            elif p[0] > 170 and p[1] < 70 and p[2] < 70:
                r += 1
    return w > 300 and r > 50


def small(im):
    return list(im.convert('L').resize((32, 18)).getdata())


def main():
    host = sr.host_of(sys.argv)  # takes --host IP out of the arguments (or SWITCH_HOST, out/switch_host.txt)
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('seconds', type=float)
    ap.add_argument('--save', type=int, default=25, help='keep every N-th screenshot (0: none)')
    ap.add_argument('--gain', type=float, default=1.6, help='full lock at 90 / gain degrees off straight ahead')
    ap.add_argument('--fast', type=float, default=14.0, help='picture change between shots that counts as fast')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    log = open(os.path.join(a.out, 'drive_mm.log'), 'a', encoding='utf-8')
    bot = sr.Bot(host)
    t0 = time.time()
    n = 0
    throttle = False
    prev = None
    still = 0
    stuck_n = 0
    last_angle = 0.0

    def set_throttle(on):
        nonlocal throttle
        if on != throttle:
            bot.send('press ZR' if on else 'release ZR')
            throttle = on

    try:
        while time.time() - t0 < a.seconds:
            ts = time.time()
            raw, im = grab(bot)
            shot_ms = (time.time() - ts) * 1000
            n += 1
            res = analyse(im)
            cur = small(im)
            diff = sum(abs(p - q) for p, q in zip(cur, prev)) / len(cur) if prev is not None else 99.0
            prev = cur
            note = ''
            bend = 0.0
            if res is None or not res[2]:
                angle = last_angle * 0.5
                note = 'no arrow' if res is None else 'no route'
            else:
                if wrong_way(im):
                    near = max(res[2], key=lambda c: abs(c[0]))[0]  # the other branch: turn round
                    note = 'wrong way'
                else:
                    near = min(res[2], key=lambda c: abs(c[0]))[0]
                # farther along the same branch (the bend after a corner the near ring does not see yet)
                far = [c[0] for c in res[3] if abs(angle_diff(c[0], near)) <= 60]
                if far:
                    far_a = min(far, key=lambda f: abs(angle_diff(f, near)))
                    bend = angle_diff(far_a, near)
                    angle = near + 0.75 * bend
                else:
                    bend = 0.0
                    angle = near
                last_angle = angle
            steer = max(-1.0, min(1.0, a.gain * angle / 90.0))
            still = still + 1 if throttle and diff < 2.5 else 0  # the picture barely changes on the throttle
            if still >= 3:
                # back out at full lock the other way, so the nose swings toward the route: the side it points to, or
                # bends to farther on, or (straight ahead: a wall square across it) each side in turn
                stuck_n += 1
                if abs(angle) > 8:
                    side = 1 if angle > 0 else -1
                elif abs(bend) > 4:
                    side = 1 if bend > 0 else -1
                else:
                    side = 1 if stuck_n % 2 else -1
                note += ' stuck: reverse'
                set_throttle(False)
                bot.send('setStick LEFT %d 0' % (-side * 32767))
                bot.send('press ZL')
                time.sleep(2.2)
                bot.send('release ZL')
                bot.send('setStick LEFT %d 0' % (side * 32767))
                set_throttle(True)
                time.sleep(1.0)
                still = 0
                prev = None
                print('%6.1f s stuck: reversed with the stick %s' % (time.time() - t0, 'left' if side > 0 else 'right'),
                      flush=True)
                continue
            bot.send('setStick LEFT %d 0' % int(steer * 32767))
            if abs(angle) > 100 and diff > a.fast:
                set_throttle(False)
                bot.send('press ZL')
                time.sleep(0.25)
                bot.send('release ZL')
                note += ' brake'
            elif abs(angle) > 60 and diff > a.fast * 0.7:
                set_throttle(False)
                note += ' coast'
            else:
                set_throttle(True)
            line = '%6.1f s #%d shot %4.0f ms diff %5.1f near %s far %s -> angle %6.1f steer %5.2f thr %d %s' % (
                time.time() - t0, n, shot_ms, diff, [('%.0f' % c[0], c[1]) for c in (res[2] if res else [])],
                [('%.0f' % c[0], c[1]) for c in (res[3] if res else [])], angle, steer, throttle, note)
            print(line, flush=True)
            log.write(line + '\n')
            log.flush()
            if a.save and n % a.save == 0:
                with open(os.path.join(a.out, 'mm_%04d.jpg' % n), 'wb') as f:
                    f.write(raw)
    finally:
        for c in ('release ZR', 'release ZL', 'setStick LEFT 0 0'):
            try:
                bot.send(c)
            except OSError:
                pass
        bot.close()
        log.close()
    print('drove %.0f s, %d shots' % (time.time() - t0, n), flush=True)


if __name__ == '__main__':
    main()
