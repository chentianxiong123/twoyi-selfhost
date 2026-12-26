#!/usr/bin/env python3
"""Verify composed guest frames on an awake, unlocked device (adb + Pillow)."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import io
from pathlib import Path
import re
import subprocess
import time

from PIL import Image

PACKAGE = 'io.androidcontainer.gfxprobe'


def decode(crop):
    # Normalize scaling and tolerate the display's dithering/color conversion.
    image = crop.convert('RGB').resize((256, 256), Image.Resampling.BOX)
    green = lambda x, y: image.getpixel((x, y))[1] > 150
    sequence = sum(int(green(16 + 32 * i, 36)) << i for i in range(8))
    disc = [x for x in range(256) if green(x, 128)]
    bar = sum(image.getpixel((x, 216))[0] > 175 for x in range(256))
    center = (disc[0] + disc[-1]) / 2 if disc else -1
    expected = 38 + 2 * min(sequence, 180 - sequence)
    if (sequence >= 180 or abs(center - expected) > 2 or abs(len(disc) - 55) > 3
            or abs(bar - (sequence + 1) * 256 // 180) > 2):
        raise RuntimeError(f'pattern mismatch: seq={sequence} center={center} bar={bar}')
    # The overlay occupies a band with no other foreground in the base.
    band = [x for x in range(256) if image.getpixel((x, 74))[0] > 155]
    overlay = 'removed'
    if sequence < 160:
        tick = sequence // 2
        left = (30 + 2 * tick) * 256 / 480
        bits = sum(int(green(round(left + 8 + 16 * i), 74)) << i for i in range(8))
        if (not band or bits != tick or abs(band[0] - left) > 2 or abs(len(band) - 128) > 3):
            raise RuntimeError(f'overlay mismatch: seq={sequence} tick={bits} x={band[:2]} w={len(band)}')
        for y in (60, 87):
            if any(image.getpixel((round(left + 8 + 16 * i), y))[0] < 155 for i in range(8)):
                raise RuntimeError('overlay crop or height mismatch')
        overlay = f'tick={bits} left={band[0]} width={len(band)}'
    elif any(max(image.getpixel((x, y))) > 100 for x in range(256) for y in range(56, 92)):
        raise RuntimeError('base not restored after overlay removal')
    print(f'SCREEN seq={sequence} disc_x={center} bar_px={bar} overlay={overlay}', flush=True)
    return sequence


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-s', '--serial', required=True)
    parser.add_argument('--crops', type=Path, help='save only verified guest layer crops')
    args = parser.parse_args()

    def adb(*cmd):
        return subprocess.check_output(['adb', '-s', args.serial, *cmd], timeout=15)

    def shell(*cmd):
        return adb('shell', *cmd).decode()

    shell('am', 'force-stop', PACKAGE)
    try:
        shell('am', 'start', '-W', '-n', PACKAGE + '/com.twoyi.gfxprobe.MainActivity')
        time.sleep(0.6)
        processes = [line.split() for line in shell('ps', '-AZ').splitlines()
                     if line.endswith(' ' + PACKAGE)]
        for row in processes:
            print(f'PROCESS domain={row[0]} pid={row[2]} ppid={row[3]}')
        if len(processes) != 2 or not all(p[0].startswith('u:r:untrusted_app:') for p in processes):
            raise RuntimeError('expected host and guest in untrusted_app')
        pid, = [p[2] for p in processes if any(q[3] == p[2] for q in processes)]
        dump = shell('dumpsys', 'SurfaceFlinger')
        overlay = re.search(r'Output Layer .*?\(AndroidContainer\.Overlay#(\d+)\)', dump)
        if not overlay:
            raise RuntimeError('no separate overlay in SurfaceFlinger')
        print(f'LAYER AndroidContainer.Overlay#{overlay[1]}')
        layer = re.search(r'Output Layer .*?\(AndroidContainer\.Guest#(\d+)\)\s+'
                          r'Region visibleRegion .*?count=1\)\s+\[(.*?)\]', dump)
        if not layer:
            raise RuntimeError('no unobscured guest layer in SurfaceFlinger')
        rect = tuple(map(int, re.findall(r'\d+', layer[2])))
        print(f'LAYER AndroidContainer.Guest#{layer[1]} rect={rect}')

        def capture():
            image = Image.open(io.BytesIO(adb('exec-out', 'screencap', '-p')))
            crop = image.crop(rect)
            seq = decode(crop)
            if args.crops:
                args.crops.mkdir(parents=True, exist_ok=True)
                crop.save(args.crops / f'frame-{seq:03}.png')
            return seq

        # Overlap the PNG transfers: a slow wireless link must not push the
        # second capture past the overlay removal at frame 160.
        with ThreadPoolExecutor(max_workers=2) as workers:
            a = workers.submit(capture)
            time.sleep(0.65)
            b = workers.submit(capture)
            first, second = a.result(), b.result()
        if not first < second < 160:
            raise RuntimeError('expected two different live frames before the final frame')
        for _ in range(30):
            log = adb('logcat', '-d', '--pid=' + pid, '-v', 'raw', 'GUESTFRAME:I', '*:S').decode()
            if 'FAIL ' in log or 'DONE frames=' in log:
                break
            time.sleep(0.5)
        print(log.strip())
        if ('GLES draw_calls=260 direct_ahb_frames=260' not in log or
                'GPU draws=260 sync_exports=260 sync_submits=260 ' not in log or
                'acquire_fds=260 ' not in log or 'GPU renderer=' not in log):
            raise RuntimeError('missing GPU draw or acquire fence evidence')
        layer_ack = re.search(r'OVERLAY size=256x128 updates=80 holds=80 removals=1 release_waits=(\d+)', log)
        if not layer_ack or not 0 < int(layer_ack[1]) <= 80 or 'REMOVE seq=160 ' not in log:
            raise RuntimeError('overlay accounting mismatch')
        hwc = re.search(r'HWC2 frames=180 direct=180 release_waits=(\d+) destroyed_layer_waits=(\d+)', log)
        if not hwc or int(hwc[1]) + int(hwc[2]) != int(layer_ack[1]):
            raise RuntimeError('HWC2 direct composition or release accounting mismatch')
        ack = re.search(r'GUEST_ACK targets=180 backing_verified=180 present_waits=(\d+) release_waits=(\d+)', log)
        if not ack or int(ack[1]) != 180 or not 0 < int(ack[2]) <= 179:
            raise RuntimeError('no guest-side confirmation of both fence types')
        for _ in range(8):
            if any(PACKAGE in line and 'mCurrentFocus=' in line
                   for line in shell('dumpsys', 'window', 'displays').splitlines()):
                break
            time.sleep(0.25)
        else:
            raise RuntimeError('display probe lost focus before final capture')
        if 'size=480x800' not in log or 'DONE frames=180 reuses=178' not in log or 'guest_exit=0' not in log or capture() != 179:
            raise RuntimeError('missing completion or last frame')
        if 'AndroidContainer.Overlay#' + overlay[1] in shell('dumpsys', 'SurfaceFlinger', '--list').splitlines():
            raise RuntimeError('overlay still attached')
        print('PASS gralloc + HWC2 direct dual-layer display, independent cadence, crop, removal and fence waits')
    finally:
        shell('am', 'force-stop', PACKAGE)


if __name__ == '__main__':
    main()
