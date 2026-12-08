"""Build the AMG V8 engine loop layers (Phase 6).

Source : CC0 recording "S63 AMG V8 Engine Revs" by marcelweiss, Freesound #505321
         (https://freesound.org/s/505321/), decoded to mono 44.1 kHz WAV by
         tools/audio/decode_audio.py (Blender's audaspace).
Output : assets/audio/amg_v8_<layer>.wav  - seamless loops, pitch flattened to a known rpm
         assets/audio/amg_v8_layers.txt  - name, reference rpm, nominal load, rms

The clip is 6.2 s of stationary revs: idle at 59 Hz firing frequency (a V8 fires 4 times
per revolution: f = rpm / 15, so 888 rpm), throttle blips, a held rev that slowly falls,
and a settle to a raised idle. Four layers are cut from the parts whose pitch can be
followed (verified against the spectrogram):
    idle      0.02-0.42 s   idle, light load
    idle_hi   5.62-6.16 s   raised idle after the revs
    cruise    4.02-5.36 s   held rev, falling slowly; moderate level -> light / off load
    load      loud blips    sustained throttle sections -> on load
For each layer the firing-frequency ridge f(t) is tracked inside a band (Viterbi over the
harmonic salience S(f) + 0.7 S(2f) + 0.5 S(3f)), then the layer is resampled along a time
warp with dp/dn = f_ref / f(p), which flattens the pitch to f_ref (the median of f(t)).
The runtime then plays each layer at rate = rpm / rpm_ref and crossfades the layers by rpm
and load. Loops are closed with a 60 ms equal-power crossfade.
Usage: py -3.12 -I build_engine_layers.py <decoded.wav> <assets/audio dir> [--plot DIR]
"""
import sys, wave, numpy as np

src, out_dir = sys.argv[1], sys.argv[2]
w = wave.open(src); sr = w.getframerate(); assert sr == 44100 and w.getnchannels() == 1
x = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64) / 32768
x -= np.mean(x)

LAYERS = [  # name, segments (s), band (Hz), nominal load
    ("idle",    [(0.02, 0.42)],               (50, 70),   0.15),
    ("idle_hi", [(5.62, 6.16)],               (62, 90),   0.15),
    ("cruise",  [(4.02, 5.36)],               (115, 175), 0.35),
    ("load",    [(1.98, 2.48), (3.22, 3.86)], (125, 235), 1.00),
]
HOP, WIN, NFFT = 220, 3072, 16384

def track(seg, band):
    grid = np.exp(np.linspace(np.log(band[0]), np.log(band[1]), 120))
    binf = sr / NFFT; sal = []
    for i in range(0, len(seg) - WIN, HOP):
        S = np.abs(np.fft.rfft(seg[i:i + WIN] * np.hanning(WIN), NFFT))
        at = lambda f: np.interp(f / binf, np.arange(len(S)), S)
        s = at(grid) + 0.7 * at(2 * grid) + 0.5 * at(3 * grid)
        sal.append(s / (s.max() + 1e-12))
    sal = np.array(sal); lg = np.log(grid)
    trans = ((lg[:, None] - lg[None, :]) / 0.02) ** 2      # per 5 ms
    cost = -np.log(sal[0] + 1e-3); back = []
    for t in range(1, len(sal)):
        tot = cost[:, None] + trans; j = np.argmin(tot, axis=0); back.append(j)
        cost = tot[j, np.arange(len(grid))] - np.log(sal[t] + 1e-3)
    p = [int(np.argmin(cost))]
    for j in reversed(back): p.append(int(j[p[-1]]))
    f = grid[np.array(p[::-1])]
    t = (np.arange(len(f)) * HOP + WIN / 2)
    return t, np.convolve(np.pad(f, 4, mode="edge"), np.ones(9) / 9, mode="valid")

def flatten(seg, t, f, fref):
    fs = np.interp(np.arange(len(seg)), t, f)              # f at every source sample
    out, p = [], 0.0
    while p < len(seg) - 2:
        i = int(p); a = p - i
        out.append(seg[i] * (1 - a) + seg[i + 1] * a)
        p += fs[i] / fref                                    # read faster where the source is higher
    return np.array(out)

def loop(y, xf=int(0.06 * sr)):
    a = np.linspace(0, np.pi / 2, xf)
    head, tail = y[:xf], y[-xf:]
    body = y[xf:-xf].copy()
    joint = tail * np.cos(a) + head * np.sin(a)             # equal power: tail fades out, head fades in
    return np.concatenate([body, joint])

info, plots = [], []
for name, segs, band, load in LAYERS:
    parts, refs, tracks = [], [], []
    for a, b in segs:
        seg = x[int(a * sr):int(b * sr)]
        t, f = track(seg, band); tracks.append((a, t, f)); refs.append(np.median(f))
    fref = float(np.median(np.concatenate([tr[2] for tr in tracks])))
    for (a, b), (_, t, f) in zip(segs, tracks):
        y = flatten(x[int(a * sr):int(b * sr)], t, f, fref)
        parts.append(loop(y) if len(segs) == 1 else y)
    if len(parts) > 1:   # join sections with crossfades, then close the loop
        xf = int(0.05 * sr); a_ = np.linspace(0, np.pi / 2, xf); y = parts[0]
        for q in parts[1:]: y = np.concatenate([y[:-xf], y[-xf:] * np.cos(a_) + q[:xf] * np.sin(a_), q[xf:]])
        y = loop(y)
    else:
        y = parts[0]
    rms = float(np.sqrt(np.mean(y ** 2)))
    y = y * (0.25 / rms)                                     # all layers at the same rms; the mixer sets levels
    y = np.clip(y, -0.98, 0.98)
    o = wave.open(f"{out_dir}/amg_v8_{name}.wav", "wb"); o.setnchannels(1); o.setsampwidth(2); o.setframerate(sr)
    o.writeframes((y * 32767).astype(np.int16).tobytes()); o.close()
    info.append((name, fref * 15.0, load, rms, len(y) / sr))
    plots.append((name, tracks))
    print(f"{name:8s} ref {fref:6.1f} Hz = {fref * 15:5.0f} rpm  load {load:.2f}  source rms {rms:.3f}  loop {len(y) / sr:.2f} s  f range {min(tr[2].min() for tr in tracks):.0f}..{max(tr[2].max() for tr in tracks):.0f} Hz")
with open(f"{out_dir}/amg_v8_layers.txt", "w", newline="\n") as fo:
    fo.write("# name ref_rpm load source_rms seconds -- loops cut from Freesound 505321 (CC0) by marcelweiss, see docs/ASSETS.md\n")
    for n, r, l, s, d in info: fo.write(f"{n} {r:.0f} {l:.2f} {s:.4f} {d:.3f}\n")
if "--plot" in sys.argv:
    np.save(sys.argv[sys.argv.index("--plot") + 1] + "/layer_tracks.npy", np.array([(a + tt / sr, ff) for _, trs in plots for a, t, f in trs for tt, ff in zip(t, f)]))
