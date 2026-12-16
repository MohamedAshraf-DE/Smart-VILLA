"""Fixed-camera captures of the mountain road for before/after comparisons (Phase 9).

  python tools/capture_road_views.py <output dir> [name filter] [--exe path]

Poses are computed from world/export/centerline.json (driver's eye on the left lane), so two
builds always render identical cameras. Frames come from SmartVilla.exe --look (the real renderer).
"""
import glob, json, os, shutil, subprocess, sys, time
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
S = json.load(open(os.path.join(ROOT, "world", "export", "centerline.json"), encoding="utf-8"))["samples"]

# name, station, lateral offset (+ = left), eye height, look-ahead (m), target height, target lateral, fov, phase, extras
VIEWS = [
    ("s0080_day", 80, 1.8, 1.5, 30, 1.6, 1.0, 62, "day", ""),
    ("s0160_day", 160, 1.8, 1.5, 30, 1.8, 1.0, 62, "day", ""),
    ("s0160_rain", 160, 1.8, 1.5, 30, 1.6, 1.0, 62, "day", "rain"),
    ("s0330_day", 330, 1.8, 2.3, 30, 1.8, 1.0, 62, "day", ""),
    ("s0330_rain", 330, 1.8, 2.3, 30, 1.6, 1.0, 62, "day", "rain"),
    ("s0520_day", 520, 1.8, 1.5, 30, 1.6, 1.0, 62, "day", ""),
    ("s0520_sunset", 520, 1.8, 1.5, 30, 1.6, 1.0, 62, "sunset", ""),
    ("s0520_night", 520, 1.8, 1.5, 30, 1.6, 1.0, 62, "night", ""),
    ("s0700_scenic", 700, 1.8, 2.5, 40, 1.0, -30.0, 62, "day", ""),
    ("s1250_day", 1250, 1.8, 1.5, 30, 1.6, 1.0, 62, "day", ""),
    ("s1250_rain", 1250, 1.8, 1.5, 30, 1.4, 1.0, 62, "day", "rain"),
    ("s2300_day", 2300, 1.8, 1.5, 30, 1.6, 1.0, 62, "day", ""),
    ("verge_day", 160, 2.2, 1.6, 7, 0.6, 7.0, 60, "day", ""),
    ("sign_approach", 396, 1.8, 1.9, 58, 1.6, -5.0, 48, "day", ""),
    ("sign_day", 436, 1.2, 1.5, 18, 1.9, -6.4, 55, "day", ""),
    ("sign_night", 436, 1.2, 1.5, 18, 1.9, -6.4, 55, "night", ""),
    ("sign_rain", 424, 1.2, 1.5, 30, 1.9, -5.4, 55, "day", "rain"),
    ("sign_close", 446, 0.0, 1.7, 8, 1.9, -7.2, 48, "day", ""),
    ("sign_close_night", 446, 0.0, 1.7, 8, 1.9, -7.2, 48, "night", ""),
    ("sign_car_day", 421, 1.3, 1.9, 30, 1.5, -4.4, 46, "day", "car@433"),
    ("sign_car_sunset", 421, 1.3, 1.9, 30, 1.5, -4.4, 46, "sunset", "car@433"),
    ("sign_car_night", 421, 1.3, 1.9, 30, 1.5, -4.4, 46, "night", "car@433"),
    ("sign_car_rain", 421, 1.3, 1.9, 30, 1.5, -4.4, 46, "day", "car@433,rain"),
    ("gate_day", 6, 0.0, 1.7, 40, 2.4, 0.0, 62, "day", ""),
    ("gate_sunset", 6, 0.0, 1.7, 40, 2.4, 0.0, 62, "sunset", ""),
    ("bridge_day", 1690, 1.8, 2.0, 30, 1.5, 1.0, 62, "day", ""),
    ("summit_day", 4250, 1.8, 2.0, 30, 1.5, 1.0, 62, "day", ""),
    ("stable_a", 80, 1.8, 1.5, 30, 1.6, 1.0, 62, "day", ""),
    ("stable_b", 80, 1.8, 1.5, 30, 1.6, 1.0, 62, "day", ""),
    ("asphalt_day", 240, 1.0, 1.1, 5, 0.0, 0.5, 55, "day", ""),
    ("asphalt_rain", 240, 1.0, 1.1, 6, 0.1, 0.5, 55, "day", "rain"),
]


def at(s, lat, h):
    q = S[min(int(s), len(S) - 1)]
    x, y, z = q["p"]; tx, tz = q["t"]
    return x + tz * lat, y + h, z - tx * lat


def main():
    a = [x for x in sys.argv[1:]]
    exe = os.path.join(ROOT, "bin", "Release", "SmartVilla.exe")
    if "--exe" in a:
        k = a.index("--exe"); exe = a[k + 1]; del a[k:k + 2]
    home = os.path.normpath(os.path.join(os.path.dirname(exe), "..", ".."))      # another checkout's exe renders that checkout
    out = os.path.abspath(a[0]); filt = a[1].split(",") if len(a) > 1 else []
    os.makedirs(out, exist_ok=True)
    cmd = [exe, "--offscreen", "--width", "1920", "--height", "1080", "--novsync"]
    names = []
    for n, s, lat, h, ahead, th, tlat, fov, phase, extra in VIEWS:
        if filt and not any(f in n for f in filt):
            continue
        e, t = at(s, lat, h), at(s + ahead, tlat, th)
        cmd += ["--look", "%.3f,%.3f,%.3f;%.3f,%.3f,%.3f;%g;%s;%s%s" % (*e, *t, fov, phase, n, ";" + extra if extra else "")]
        names.append(n)
    t0 = time.time()
    r = subprocess.run(cmd, cwd=home, capture_output=True, text=True)
    for n in names:
        hits = sorted(glob.glob(os.path.join(home, "screenshots", "**", n + ".png"), recursive=True), key=os.path.getmtime)
        hits = [h for h in hits if os.path.getmtime(h) >= t0 - 1]      # this run's frames only, never an older set
        if hits: shutil.move(hits[-1], os.path.join(out, n + ".png"))
        else: print("MISSING", n)
    print("exit", r.returncode, "->", out)


main()
