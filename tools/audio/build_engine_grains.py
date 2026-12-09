"""Build the granular V8 engine sound bank (Phase 6 hotfix).

Why: the first Phase 6 engine played four short loops cut from ONE 6 s stationary rev clip,
pitch-shifted up to ~3.5x, plus a synthetic order layer - a buzzing, obviously repeating,
synthetic sound with no real on-load / off-load difference. Here the engine is resynthesised
from thousands of single engine cycles cut from several real V8 recordings, the way
production vehicle audio does it (granular / pitch-synchronous resynthesis, e.g. Crankcase
REV, Wwise / Unreal granular engines): every grain is one recorded cycle at a known rpm and
load, so at runtime the nearest recorded cycle is played with only a few percent of
resampling.

Sources (all real recordings, Freesound previews decoded with tools/audio/decode_audio.py):
    505321  "S63 AMG V8 Engine Revs"                 marcelweiss          CC0 1.0
    360451  "Corvette C5 INOX 2001"                  Galarne              CC0 1.0
    339703  "Audi V8 Acceleration Sound"             FFKoenigsegg20012017 CC0 1.0
    455926  "Acceleration sounds of Ford V8 5 Liter engine" (recorded inside the car)
                                                     noiseloop            CC BY 3.0
    384059  "ford mustang v8 rear.wav"             pastori666           CC BY 4.0
    384056  "ford mustang v8 rear 4.wav"             pastori666           CC BY 4.0
Banks:
    on   exterior, throttle open: rising free revs (AMG, Corvette) + full-load gear pulls (Audi)
    off  exterior, closed throttle: idle (Mustang, AMG, Corvette) + falling revs / overrun
    int  interior (driver's seat) on load: the Ford's gear pulls recorded in the cabin

Engine orders. A four-stroke V8 fires 4 times per crankshaft revolution, so the firing
frequency is f = rpm / 15 Hz; one engine cycle (every cylinder fires once) is two
revolutions, 120 / rpm seconds. A cross-plane V8's exhaust also carries the half orders
(multiples of rpm / 120) that give it its burble. For each segment the firing frequency is
tracked by Viterbi over a salience map, either
    'fire': S(f) + 0.7 S(2f) + 0.5 S(3f)                      (clear firing line), or
    'comb': mean_k S(k d) - mean_k S((k + 1/2) d), f = 8 d     (dense half-order comb),
inside a band chosen from the spectrogram; the order of the visible lines was identified
per source (idle rpm, gear-shift ratios). The phase of the cycle frequency rpm / 120 is
integrated and every whole cycle gives a mark: grain centre, rpm, cycle length, local rms.
Frames are put in banks by the rpm slope (rising free rev = throttle open, falling = closed).

Each source is equalised towards the bank's mean long-term spectrum (1/3 octave, limited to
+-6 dB) so that grains of different recordings sit together; levels are left to the runtime,
which normalises each grain by its local rms and applies its own loudness model.

Output: assets/audio/v8_grains.wav (mono 16-bit 44.1 kHz, the used segments back to back)
        assets/audio/v8_grains.txt (one mark per line: bank pos rpm period rms segment)
Usage : py -3.12 -I build_engine_grains.py <dir with 505321.wav ...> <assets/audio> [--plot DIR]
"""
import sys, wave, numpy as np
from scipy import signal

SR = 44100
src_dir, out_dir = sys.argv[1], sys.argv[2]
plot_dir = sys.argv[sys.argv.index("--plot") + 1] if "--plot" in sys.argv else None

# method: 'comb1' - the visible line spacing is the 1st order (rpm / 60): AMG, Corvette (idle
# rpm), Audi (the other reading would put its pulls at 7,400-10,000 rpm);
# 'comb2' - the spacing is the half order (rpm / 120): the Ford in-cabin recording (its two
# pulls then run 1,640 -> 4,510 and 3,190 -> 4,640 rpm with a 0.71 2nd -> 3rd shift ratio;
# read as 1st order it would be a 0.6 m/s2 crawl, unlike a recording of acceleration sounds).
#            source   t0     t1     kind    method   band of the firing frequency rpm/15 (Hz)
SEGMENTS = [
    ("505321", 0.02,  0.42, "idle",  "comb1", (50, 70)),
    ("384059", 0.3,   14.2, "idle",  "fire",  (47, 64)),       # Mustang V8 idle, firing line strongest
    ("384056", 0.5,   2.6,  "idle",  "fire",  (50, 64)),
    ("384056", 29.0,  31.3, "idle",  "fire",  (50, 64)),
    ("505321", 1.98,  2.48, "pull",  "fire",  (125, 235)),     # sustained throttle in the revs
    ("505321", 3.22,  3.86, "pull",  "fire",  (125, 235)),
    ("505321", 4.02,  5.36, "decay", "fire",  (115, 175)),     # held rev falling on a closed throttle
    ("360451", 5.0,   9.3,  "idle",  "comb1", (80, 105)),
    ("360451", 10.5,  14.0, "idle",  "comb1", (64, 86)),
    ("360451", 26.5,  33.0, "idle",  "comb1", (75, 100)),
    # free-rev decays: guided by the firing line measured every 0.3-0.5 s (peaks.py)
    ("360451", 22.8,  25.0, "decay", "guide", [(22.8, 224), (23.1, 200), (23.5, 162), (24.0, 125), (24.5, 94), (25.0, 68)]),
    ("360451", 34.8,  37.0, "decay", "guide", [(34.8, 234), (35.1, 216), (35.3, 196), (35.6, 168), (36.0, 139), (36.5, 107), (37.0, 77)]),
    ("339703", 2.0,   3.05, "pull",  "comb1", (240, 360)),
    ("339703", 3.55,  6.85, "pull",  "comb1", (220, 350)),
    ("339703", 7.1,   13.6, "pull",  "comb1", (220, 360)),
    ("455926", 1.5,   3.1,  "int",   "comb2", (150, 330)),
    ("455926", 4.0,   6.6,  "int",   "comb2", (180, 330)),
]
SOURCE_INFO = {
    "505321": "S63 AMG V8 Engine Revs, marcelweiss, CC0",
    "360451": "Corvette C5 INOX 2001, Galarne, CC0",
    "339703": "Audi V8 Acceleration Sound, FFKoenigsegg20012017, CC0",
    "455926": "Acceleration sounds of Ford V8 5 Liter engine, noiseloop, CC BY 3.0",
    "384059": "ford mustang v8 rear.wav, pastori666, CC BY 4.0",
    "384056": "ford mustang v8 rear 4.wav, pastori666, CC BY 4.0",
}
HOP, WIN, NFFT = 220, 3072, 16384


def load(name):
    w = wave.open(f"{src_dir}/{name}.wav"); assert w.getframerate() == SR and w.getnchannels() == 1
    x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64) / 32768
    return x - np.mean(x)


def track(seg, band, method, sigma, t0=0.0):
    if method == "guide":   # band = anchors (absolute s, firing Hz): +-10 % around the guide
        at_, af_ = np.array(band, dtype=float).T
        rel = np.exp(np.linspace(-0.10, 0.10, 61))
        tc = (np.arange(0, len(seg) - WIN, HOP) + WIN / 2) / SR + t0
        guide = np.exp(np.interp(tc, at_, np.log(af_)))
        return track_rel(seg, guide, rel, sigma)
    grid = np.exp(np.linspace(np.log(band[0]), np.log(band[1]), 260))
    binf = SR / NFFT
    sal = []
    for i in range(0, len(seg) - WIN, HOP):
        S = np.log1p(np.abs(np.fft.rfft(seg[i:i + WIN] * np.hanning(WIN), NFFT)) * 30)
        at = lambda f: np.interp(f / binf, np.arange(len(S)), S)
        if method == "fire":
            s = at(grid) + 0.7 * at(2 * grid) + 0.5 * at(3 * grid)
        else:   # comb of equally spaced lines d = f / 4 (1st order) or f / 8 (half order)
            d = grid / (4.0 if method == "comb1" else 8.0)
            k = np.arange(2, 40)[:, None]
            on, off = at(k * d[None, :]), at((k + 0.5) * d[None, :])
            valid = ((k * d[None, :]) < 1500) & ((k * d[None, :]) > 30)
            s = (np.where(valid, on - off, 0).sum(0) / np.maximum(valid.sum(0), 1))
        s = s - s.min()
        sal.append(s / (s.max() + 1e-12))
    sal = np.array(sal); lg = np.log(grid)
    trans = ((lg[:, None] - lg[None, :]) / sigma) ** 2       # per 5 ms hop
    cost = -np.log(sal[0] + 1e-3); back = []
    for t in range(1, len(sal)):
        tot = cost[:, None] + trans; j = np.argmin(tot, axis=0); back.append(j)
        cost = tot[j, np.arange(len(grid))] - np.log(sal[t] + 1e-3)
    p = [int(np.argmin(cost))]
    for j in reversed(back): p.append(int(j[p[-1]]))
    f = grid[np.array(p[::-1])]
    t = np.arange(len(f)) * HOP + WIN / 2
    f = np.exp(np.convolve(np.pad(np.log(f), 3, mode="edge"), np.ones(7) / 7, mode="valid"))
    return t, f


def track_rel(seg, guide, rel, sigma):
    binf = SR / NFFT; sal = []
    for n, i in enumerate(range(0, len(seg) - WIN, HOP)):
        S = np.log1p(np.abs(np.fft.rfft(seg[i:i + WIN] * np.hanning(WIN), NFFT)) * 30)
        f = guide[n] * rel
        s = np.interp(f / binf, np.arange(len(S)), S) + 0.5 * np.interp(2 * f / binf, np.arange(len(S)), S)
        s = s - s.min(); sal.append(s / (s.max() + 1e-12))
    sal = np.array(sal); lg = np.log(rel)
    trans = ((lg[:, None] - lg[None, :]) / sigma) ** 2
    cost = -np.log(sal[0] + 1e-3); back = []
    for t in range(1, len(sal)):
        tot = cost[:, None] + trans; j = np.argmin(tot, axis=0); back.append(j)
        cost = tot[j, np.arange(len(rel))] - np.log(sal[t] + 1e-3)
    p = [int(np.argmin(cost))]
    for j in reversed(back): p.append(int(j[p[-1]]))
    f = guide * rel[np.array(p[::-1])]
    t = np.arange(len(f)) * HOP + WIN / 2
    f = np.exp(np.convolve(np.pad(np.log(f), 3, mode="edge"), np.ones(7) / 7, mode="valid"))
    return t, f


def third_octave_ltas(x):
    f, P = signal.welch(x, SR, nperseg=8192)
    centres = 20 * 2 ** (np.arange(0, 30) / 3)
    centres = centres[centres < 16000]
    lev = np.array([P[(f >= c / 2 ** (1 / 6)) & (f < c * 2 ** (1 / 6))].mean() + 1e-14 for c in centres])
    return centres, 10 * np.log10(lev)


# ---------------------------------------------------------------- track every segment
segs = []
for si, (src, a, b, kind, method, band) in enumerate(SEGMENTS):
    x = load(src)
    seg = x[int(a * SR):int(b * SR)]
    t, f = track(seg, band, method, 0.02, a)
    rpm = f * 15.0
    # rpm slope (rpm/s) over ~60 ms, for the on / off split of free revs
    slope = np.gradient(np.convolve(np.pad(rpm, 6, mode="edge"), np.ones(13) / 13, mode="valid"), HOP / SR)
    segs.append(dict(src=src, a=a, b=b, kind=kind, x=seg, t=t, rpm=rpm, slope=slope, band=band))
    print(f"segment {si:2d} {src} {a:6.2f}-{b:6.2f} {kind:4s} rpm {rpm.min():6.0f}..{rpm.max():6.0f}")

if plot_dir:   # tracks over the spectrograms, to verify by eye
    from PIL import Image, ImageDraw
    rows = []
    for si, s in enumerate(segs):
        fmax = (max(v[1] for v in s["band"]) if s["band"] and isinstance(s["band"][0], tuple) else s["band"][1]) * 2.2
        ff, tt, Z = signal.stft(s["x"], SR, nperseg=4096, noverlap=4096 - 441, nfft=16384)
        Z = 20 * np.log10(np.abs(Z[ff <= fmax]) + 1e-7)[::-1]
        Z = np.clip((Z - Z.max() + 55) / 55, 0, 1)
        W, H = 1000, 220
        im = Image.fromarray((Z * 255).astype(np.uint8)).resize((W, H)).convert("RGB")
        d = ImageDraw.Draw(im)
        dur = len(s["x"]) / SR
        for mult, col in ((1, (255, 40, 40)), (0.5, (60, 255, 60))):
            pts = [(int(W * (ti / SR) / dur), int(H * (1 - mult * fi / fmax))) for ti, fi in zip(s["t"], s["rpm"] / 15)]
            d.line(pts, fill=col, width=1)
        d.text((4, 4), f"{si} {s['src']} {s['a']}-{s['b']} {s['kind']}  red = firing (rpm/15), green = 2nd order  top {fmax:.0f} Hz", fill=(255, 255, 0))
        rows.append(im)
    sheet = Image.new("RGB", (1000, 222 * len(rows)))
    for i, im in enumerate(rows): sheet.paste(im, (0, 222 * i))
    sheet.save(f"{plot_dir}/grain_tracks.png")

# ---------------------------------------------------------------- marks and banks
def bank_of(kind, rpm, slope):
    if kind == "int": return "int" if slope > -400 else None          # skip the shifts
    if kind == "pull": return "on" if slope > -1200 else None      # held throttle (gear changes are outside the segments)
    if kind == "idle": return "off"
    if kind == "decay": return "off" if slope < 300 else None
    return None

# equalisation per bank: each source towards the bank mean (1/3 octave, +-6 dB)
bank_src = {}
for s in segs:
    bks = {"idle": ["off"], "decay": ["off"], "pull": ["on"], "int": ["int"]}[s["kind"]]
    for bk in bks: bank_src.setdefault(bk, {}).setdefault(s["src"], []).append(s["x"])
eq = {}
for bk, d in bank_src.items():
    lt = {src: third_octave_ltas(np.concatenate(xs)) for src, xs in d.items()}
    centres = next(iter(lt.values()))[0]
    mean = np.mean([v[1] - np.mean(v[1][(centres > 60) & (centres < 8000)]) for v in lt.values()], axis=0)
    for src, (c, lev) in lt.items():
        rel = lev - np.mean(lev[(c > 60) & (c < 8000)])
        eq[(bk, src)] = (c, np.clip(mean - rel, -6, 6))

def equalise(x, c, gain_db):
    freqs = np.concatenate([[0], c, [SR / 2]]) / (SR / 2)
    g = 10 ** (np.concatenate([[gain_db[0]], gain_db, [gain_db[-1]]]) / 20)
    taps = signal.firwin2(1023, np.clip(freqs, 0, 1), g)
    return signal.fftconvolve(x, taps, mode="same")

pack, marks = [], []
pos0 = 0
for si, s in enumerate(segs):
    x, t, rpm, slope = s["x"], s["t"], s["rpm"], s["slope"]
    # cycle phase: d(phase)/dt = rpm / 120 cycles per second, sampled per audio sample
    r = np.interp(np.arange(len(x)), t, rpm)
    phase = np.cumsum(r / 120.0 / SR)
    centres = np.searchsorted(phase, np.arange(1, int(phase[-1])))
    # one stream per bank this segment feeds (free revs feed both on and off)
    used = {}
    for c in centres:
        period = SR * 120.0 / r[c]
        if c - period < 64 or c + period > len(x) - 64: continue
        k = min(len(t) - 1, max(0, int((c - WIN / 2) / HOP)))
        bk = bank_of(s["kind"], r[c], slope[k])
        if bk: used.setdefault(bk, []).append((c, r[c], period))
    for bk, lst in used.items():
        c_, g_ = eq[(bk, s["src"])]
        y = equalise(x, c_, g_)
        y /= np.sqrt(np.mean(y ** 2)) + 1e-9
        y *= 0.12
        # local rms over the 2-cycle grain, smoothed over +-3 cycles
        rms = np.array([np.sqrt(np.mean(y[int(c - p):int(c + p)] ** 2)) for c, _, p in lst])
        rms = np.convolve(np.pad(rms, 3, mode="edge"), np.ones(7) / 7, mode="valid")
        for (c, rp, p), rr in zip(lst, rms):
            marks.append((bk, pos0 + c, rp, p, rr, si))
        pack.append(y); pos0 += len(y)
        print(f"  -> bank {bk:3s}: {len(lst):4d} cycles, rpm {min(v[1] for v in lst):5.0f}..{max(v[1] for v in lst):5.0f}")

y = np.concatenate(pack)
peak = np.max(np.abs(y))
y *= 0.97 / peak
o = wave.open(f"{out_dir}/v8_grains.wav", "wb"); o.setnchannels(1); o.setsampwidth(2); o.setframerate(SR)
o.writeframes((y * 32767).astype(np.int16).tobytes()); o.close()
with open(f"{out_dir}/v8_grains.txt", "w", newline="\n") as fo:
    fo.write("# granular V8 engine (tools/audio/build_engine_grains.py) - one engine cycle per line:\n")
    fo.write("# bank centre_sample rpm cycle_samples local_rms segment. Sources (Freesound): ")
    fo.write("; ".join(f"{k} {v}" for k, v in SOURCE_INFO.items()) + " - see docs/ASSETS.md\n")
    for bk, c, rp, p, rr, si in marks:
        fo.write(f"{bk} {int(c)} {rp:.1f} {p:.2f} {rr * 0.97 / peak:.5f} {si}\n")
for bk in ("on", "off", "int"):
    rp = np.array([m[2] for m in marks if m[0] == bk])
    if len(rp): print(f"bank {bk:3s}: {len(rp):5d} cycles  rpm {rp.min():5.0f}..{rp.max():5.0f}  per 500 rpm: {np.histogram(rp, bins=np.arange(500, 8001, 500))[0].tolist()}")
print(f"pack {len(y) / SR:.1f} s")

# Engine start (refinement pass): the Corvette's real cold start from the same CC0 recording,
# 2.55-4.0 s = starter whine, catch at 0.67 s, flare to ~1,450 rpm. The runtime fades the
# granular idle in over the last 0.45 s, where this clip fades out (equal power), with the
# flare continuing as an rpm decay to idle. The clip is stored at a -1 dBFS peak; the scale
# that brings its settled part (3.6-3.85 s, before the fade) to rms 1 - the level of a
# runtime grain - is written to v8_start.txt, so it joins the engine bus like a grain.
x = load("360451")
st = x[int(2.55 * SR):int(4.0 * SR)].copy()
n_in, n_out = int(0.03 * SR), int(0.45 * SR)
st[:n_in] *= np.sin(np.linspace(0, np.pi / 2, n_in)) ** 2
st[-n_out:] *= np.cos(np.linspace(0, np.pi / 2, n_out))
st = signal.sosfilt(signal.butter(2, 9000 / (SR / 2), output="sos"), st)
# the cranking (before the catch at 0.67 s) carries starter-gear ticks above 3 kHz that read as
# crackle on small speakers: crank through a 2.5 kHz low-pass, cross-faded to full band at the catch
lp = signal.sosfiltfilt(signal.butter(4, 2500 / (SR / 2), output="sos"), st)
k = np.clip((np.arange(len(st)) / SR - 0.60) / 0.10, 0, 1)
st = lp * (1 - k) + st * k
st *= 0.89 / np.max(np.abs(st))
ref = st[int((3.6 - 2.55) * SR):int((3.85 - 2.55) * SR)]
scale = 1.0 / (np.sqrt(np.mean(ref ** 2)) + 1e-9)
o = wave.open(f"{out_dir}/v8_start.wav", "wb"); o.setnchannels(1); o.setsampwidth(2); o.setframerate(SR)
o.writeframes((st * 32767).astype(np.int16).tobytes()); o.close()
with open(f"{out_dir}/v8_start.txt", "w", newline="\n") as fo:
    fo.write("# engine start clip (Freesound 360451, Galarne, CC0, 2.55-4.0 s): scale_to_grain_rms catch_s handover_s fade_s\n")
    fo.write(f"{scale:.4f} 0.67 1.00 0.45\n")
print(f"start clip {len(st) / SR:.2f} s, scale to grain rms {scale:.2f} (flare peak {20 * np.log10(0.89 * scale):.1f} dB over a grain's rms)")
