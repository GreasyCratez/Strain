#!/usr/bin/env python3
"""Generates Strain's factory samples into Content/Samples: original sounds, synthesised here (no recordings).

Every pitched sample is centred on C3 (MIDI 60, 261.63 Hz), so it plays at its own pitch on Strain's default
Root Key. 44.1 kHz, 16-bit stereo, 4 to 6 seconds. Five are single held notes (Glass Choir, Bowed Steel, Felt Piano,
Breath, Music Box); three move in time, so STRETCH is plain to hear: Dusty Chords (the default), Crate Break, Arp Run.

    python tools/make_content.py
"""
import os
import wave

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.path.dirname(HERE), "Content", "Samples")
SR = 44100
C3 = 261.6256
rng = np.random.default_rng(20261204)


def t_of(sec):
    return np.arange(int(SR * sec)) / SR


def env_adsr(n, a, r):
    """linear attack (s), sustain at 1, cosine release over the last r seconds"""
    e = np.ones(n)
    na, nr = int(a * SR), int(r * SR)
    if na:
        e[:na] = np.linspace(0.0, 1.0, na)
    if nr:
        e[-nr:] *= 0.5 + 0.5 * np.cos(np.linspace(0.0, np.pi, nr))
    return e


def one_pole_lp(x, hz):
    a = np.exp(-2.0 * np.pi * hz / SR)
    y = np.empty_like(x)
    s = 0.0
    for i in range(len(x)):          # short sounds; plain loop is fine
        s = (1.0 - a) * x[i] + a * s
        y[i] = s
    return y


def write(name, L, R):
    os.makedirs(OUT, exist_ok=True)
    peak = max(np.max(np.abs(L)), np.max(np.abs(R)), 1e-9)
    g = 0.89 / peak                  # about -1 dBFS
    data = np.empty(len(L) * 2, dtype=np.int16)
    data[0::2] = np.clip(L * g * 32767.0, -32768, 32767).astype(np.int16)
    data[1::2] = np.clip(R * g * 32767.0, -32768, 32767).astype(np.int16)
    path = os.path.join(OUT, name + ".wav")
    with wave.open(path, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(data.tobytes())
    print("  %-14s %.1f s" % (name, len(L) / SR))


def glass_choir():
    """an 'ooh-aah' choir: six slightly detuned voices of a harmonic tone through vowel formants, slow vibrato"""
    t = t_of(4.5)
    formants = [(650, 90, 1.0), (1080, 110, 0.5), (2650, 160, 0.25), (3500, 200, 0.12)]   # an open 'ah'
    L = np.zeros_like(t)
    R = np.zeros_like(t)
    for v in range(6):
        det = 2 ** ((v - 2.5) * 0.045 / 12)
        vib = 1 + 0.004 * np.sin(2 * np.pi * (4.6 + 0.37 * v) * t + v)
        phase = 2 * np.pi * C3 * det * np.cumsum(vib) / SR
        voice = np.zeros_like(t)
        for h in range(1, 28):
            f = C3 * h
            if f > 9000:
                break
            amp = sum(a / (1 + ((f - fc) / bw) ** 2) for fc, bw, a in formants) / h ** 0.3
            voice += amp * np.sin(h * phase + rng.uniform(0, 2 * np.pi))
        pan = (v + 0.5) / 6
        L += voice * np.sqrt(1 - pan)
        R += voice * np.sqrt(pan)
    breath = one_pole_lp(rng.standard_normal(len(t)), 2500) * 0.02
    e = env_adsr(len(t), 0.5, 0.8)
    return (L + breath) * e, (R + breath) * e


def bowed_steel():
    """a bowed metal bar: stiff (slightly sharp) partials that swell and beat, a rough bow noise underneath"""
    t = t_of(4.5)
    L = np.zeros_like(t)
    R = np.zeros_like(t)
    for h in range(1, 18):
        f = C3 * h * np.sqrt(1 + 0.0009 * h * h)
        if f > 12000:
            break
        amp = 1.0 / h ** 1.1
        swell = 0.6 + 0.4 * np.sin(2 * np.pi * (0.3 + 0.07 * h) * t + h)
        L += amp * swell * np.sin(2 * np.pi * f * t + rng.uniform(0, 6.3))
        R += amp * swell * np.sin(2 * np.pi * f * 1.0007 * t + rng.uniform(0, 6.3))
    bow = one_pole_lp(rng.standard_normal(len(t)), 1800) * 0.06
    e = env_adsr(len(t), 0.9, 0.9)
    return (L + bow) * e, (R + bow * 0.8) * e


def felt_piano():
    """a felted piano note: stretched partials, each decaying faster the higher it is, a soft hammer thump"""
    t = t_of(4.0)
    L = np.zeros_like(t)
    R = np.zeros_like(t)
    for h in range(1, 24):
        f = C3 * h * np.sqrt(1 + 0.0004 * h * h)
        if f > 10000:
            break
        amp = 1.0 / h ** 1.6
        dec = np.exp(-t * (0.6 + 0.35 * h))
        for ch, d in ((L, 0.9996), (R, 1.0004)):            # two strings, a touch apart
            ch += amp * dec * np.sin(2 * np.pi * f * d * t + rng.uniform(0, 6.3))
    thump = one_pole_lp(rng.standard_normal(len(t)), 400) * np.exp(-t * 40) * 0.5
    e = env_adsr(len(t), 0.004, 0.3)
    return (L + thump) * e, (R + thump) * e


def breath():
    """air through a reed: band-limited noise with moving resonances (unpitched)"""
    t = t_of(5.0)
    out = []
    for ch in range(2):
        n = rng.standard_normal(len(t))
        lo = one_pole_lp(n, 3500) - one_pole_lp(n, 250)
        res = np.zeros_like(t)
        for fc in (700, 1400, 2300):
            wob = fc * (1 + 0.15 * np.sin(2 * np.pi * (0.21 + 0.05 * ch) * t + fc))
            res += np.sin(2 * np.pi * np.cumsum(wob) / SR) * one_pole_lp(rng.standard_normal(len(t)), 60)
        sig = lo + 0.5 * res
        sig *= 0.55 + 0.45 * np.sin(2 * np.pi * 0.33 * t + ch) ** 2
        out.append(sig * env_adsr(len(t), 0.6, 1.0))
    return out[0], out[1]


def music_box():
    """a tuned steel tine: a bright, bell-like strike (partials 1, 2, 3, 5.4, 8.9) and a long shimmer"""
    t = t_of(4.0)
    L = np.zeros_like(t)
    R = np.zeros_like(t)
    for ratio, amp, dec in ((1, 1.0, 0.9), (2, 0.35, 1.6), (3, 0.12, 2.4), (5.4, 0.18, 4.5), (8.93, 0.08, 7.0)):
        f = C3 * 2 * ratio                                    # a tine sounds an octave up: written at C4...
        f /= 2                                                # ...tuned down to C3 so it plays at the root
        dl = np.exp(-t * dec)
        L += amp * dl * np.sin(2 * np.pi * f * t)
        R += amp * dl * np.sin(2 * np.pi * f * 1.0011 * t + 0.4)
    click = rng.standard_normal(len(t)) * np.exp(-t * 300) * 0.08
    e = env_adsr(len(t), 0.001, 0.2)
    return (L + click) * e, (R + click) * e


# --- samples that move in time: these are the ones where STRETCH is obvious ---------------------------------------
def ep_note(t, f, vel=1.0):
    """an electric-piano-like tone: sine + a bell partial, a fast-decaying tine, a slower body"""
    body = np.sin(2 * np.pi * f * t) * np.exp(-t * 0.9)
    tine = 0.35 * np.sin(2 * np.pi * f * 2 * t + 0.3) * np.exp(-t * 3.5)
    bell = 0.12 * np.sin(2 * np.pi * f * 7.1 * t) * np.exp(-t * 9.0)
    return vel * (body + tine + bell)


def dusty_chords():
    """four chords around C (Cmaj9, Am9, Fmaj7, G13sus), 1.25 s each, a slow tremolo and a little record dust"""
    seg = 1.25
    t = t_of(seg * 4 + 0.6)
    L = np.zeros_like(t)
    R = np.zeros_like(t)
    st = lambda k: C3 * 2 ** (k / 12.0)
    chords = [(0, 4, 7, 11, 14), (-3, 0, 4, 7, 11), (-7, -3, 0, 4, 9), (-5, 0, 2, 5, 9)]
    for c, notes in enumerate(chords):
        t0 = int(c * seg * SR)
        n = len(t) - t0
        tt = t_of(n / SR)
        fade = np.minimum(1.0, np.maximum(0.0, (seg + 0.25 - tt) / 0.25))      # let it ring over the next chord a little
        for v, k in enumerate(notes):
            x = ep_note(tt + 0.0, st(k), 0.8 + 0.2 * rng.random()) * fade
            pan = 0.25 + 0.5 * v / (len(notes) - 1)
            L[t0:] += x * np.sqrt(1 - pan)
            R[t0:] += x * np.sqrt(pan)
    trem = 1 + 0.18 * np.sin(2 * np.pi * 4.2 * t)
    L *= trem
    R *= 2 - trem
    dust = np.zeros_like(t)
    pops = rng.integers(0, len(t), 90)
    dust[pops] = rng.uniform(-0.25, 0.25, len(pops))
    dust = one_pole_lp(dust, 3000) + one_pole_lp(rng.standard_normal(len(t)), 5000) * 0.004
    e = env_adsr(len(t), 0.01, 0.5)
    return (L + dust) * e, (R + dust) * e


def crate_break():
    """a two-bar drum break at 90 BPM with a lazy swing: kick, snare, hats (unpitched)"""
    bpm = 90.0
    beat = 60.0 / bpm
    t = t_of(beat * 8)
    L = np.zeros_like(t)
    R = np.zeros_like(t)

    def hit(at, x, pan=0.5):
        i = int(at * SR)
        n = min(len(x), len(t) - i)
        L[i:i + n] += x[:n] * np.sqrt(1 - pan)
        R[i:i + n] += x[:n] * np.sqrt(pan)

    kt = t_of(0.45)
    kick = np.sin(2 * np.pi * np.cumsum(48 + 110 * np.exp(-kt * 30)) / SR) * np.exp(-kt * 7) * 1.2
    st_ = t_of(0.3)
    snare_noise = rng.standard_normal(len(st_))
    snare = (snare_noise - one_pole_lp(snare_noise, 900)) * np.exp(-st_ * 14) * 0.7 + \
        np.sin(2 * np.pi * 185 * st_) * np.exp(-st_ * 20) * 0.6
    ht = t_of(0.08)
    hn = rng.standard_normal(len(ht))
    hat = (hn - one_pole_lp(hn, 6000)) * np.exp(-ht * 60) * 0.35
    eighth = beat / 2
    swing = eighth * 0.16
    for bar in range(2):
        b0 = bar * beat * 4
        kicks = (0.0, 1.75, 2.5) if bar == 0 else (0.0, 1.5, 2.5, 3.25)
        for k in kicks:
            hit(b0 + k * beat, kick)
        for k in (1.0, 3.0):
            hit(b0 + k * beat, snare, 0.55)
        hit(b0 + 3.75 * beat, snare * 0.3, 0.55)                     # a ghost note
        for e8 in range(8):
            at = b0 + e8 * eighth + (swing if e8 % 2 else 0.0)
            hit(at, hat * (1.0 if e8 % 2 == 0 else 0.6), 0.65)
    return L, R


def arp_run():
    """a plucked arpeggio up and down C minor pentatonic, sixteenths at 120 BPM, with a little echo"""
    six = 60.0 / 120.0 / 4
    seq = [0, 3, 5, 7, 10, 12, 15, 17, 19, 17, 15, 12, 10, 7, 5, 3]
    t = t_of(six * len(seq) * 2 + 1.0)
    L = np.zeros_like(t)
    R = np.zeros_like(t)
    pt = t_of(0.6)
    for i, k in enumerate(seq * 2):
        f = C3 * 2 ** (k / 12.0)
        x = np.zeros_like(pt)
        for h in range(1, 12):
            if f * h > 9000:
                break
            x += np.sin(2 * np.pi * f * h * pt + 0.2 * h) / h * np.exp(-pt * (6 + 2.5 * h))
        i0 = int(i * six * SR)
        n = min(len(x), len(t) - i0)
        pan = 0.35 + 0.3 * ((i % 4) / 3)
        L[i0:i0 + n] += x[:n] * np.sqrt(1 - pan)
        R[i0:i0 + n] += x[:n] * np.sqrt(pan)
    d = int(six * 3 * SR)                                          # a dotted-eighth echo, ping-ponged
    L2, R2 = L.copy(), R.copy()
    L2[d:] += 0.35 * R[:-d]
    R2[d:] += 0.35 * L[:-d]
    return L2, R2


if __name__ == "__main__":
    print("Strain factory samples ->", OUT)
    for name, fn in (("Glass Choir", glass_choir), ("Bowed Steel", bowed_steel), ("Felt Piano", felt_piano),
                     ("Breath", breath), ("Music Box", music_box), ("Dusty Chords", dusty_chords),
                     ("Crate Break", crate_break), ("Arp Run", arp_run)):
        write(name, *fn())
