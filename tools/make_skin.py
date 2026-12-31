#!/usr/bin/env python3
"""Strain (Sample Strain) skin: writes Plugin Skins (TUI.json, Q-Links.json, every PNG) from code, plus previews.

A sample stretcher's editor (the waveform with its play range, the processing chain, then a page per group of
stages), drawn as a 90's rack sampler (0.4): a black faceplate with white silkscreen and white legend labels, coloured
knob caps on knurled black skirts (colour-coded by bank), rubber keys with red LEDs, a red seven-segment page number,
and every display (sample name, waveform, values, browser, the PLAY page's index) a green phosphor screen. The
screens show exactly what the 0.3 skin showed; only the drawing changed. The STRAIN wordmark has its
letters pulled apart one by one, like a stretched sample. Drawn for the MPC's 1280 x 628 touch screen and its
Q-Links: every page is laid out in banks of four controls in a row, one Q-Link bank each.

  MAIN         header (sample name, status, PREV / NEXT), the waveform with START / END, transport (PLAY, FREEZE,
               LOOP, REWIND), the processing chain (one switch per stage), STRETCH and RANGE banks
  SPECTRAL     PITCH, TONAL & DYNAMICS, HARMONICS and FILTER cards (four banks), stage switches in the card headers
  MIXERS       the octave mixer (eight faders, two banks) and the ratio mix (four ratios, four levels)
  FREE FILTER  eight band faders (two banks) and the shape buttons
  PLAY         ENVELOPE, KEYS and OUTPUT banks, and how Strain plays
  SAMPLE       the drive browser, now playing with a small waveform, and the BROWSE / START / END / ROOT KEY bank

One layout table per page drives both TUI.json and the preview renders, so the previews show exactly the geometry
the MPC gets (text is approximate: the MPC draws labels in Titillium Web).

Usage:  make_skin.py <build/params.json> <out skins dir> [--preview <dir>] [--screenshot <png>]
"""
import argparse
import json
import math
import os
import shutil
import struct
import sys
import wave as wavemod

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(os.environ.get("MPC_SDK") or os.path.join(HERE, "..", "..", ".."), "tools"))
from gen_ui import (Obj, obj, dump_json, entry, component_definition, action, knob_filmstrip_data,  # noqa: E402
                    button_data, knob_overlay_data, overlay_component)

FONT_SEMI = os.path.join(HERE, "fonts", "BarlowSemiCondensed-SemiBold.ttf")
FONT_MED = os.path.join(HERE, "fonts", "BarlowSemiCondensed-Medium.ttf")

# ------------------------------------------------------------------------------------------------------------------
# Parameters: a mirror of src/strain_params.h (checked against build/params.json)
# ------------------------------------------------------------------------------------------------------------------
OCT_NAMES = ["Octave -3", "Octave -2", "Octave -1", "Octave 0", "Octave +1", "Octave +1.5", "Octave +2", "Octave +3"]
BAND_NAMES = ["Band 62", "Band 125", "Band 250", "Band 500", "Band 1k", "Band 2k", "Band 4k", "Band 8k"]
WAVE_COLS, WAVE_LEVELS = 120, 24
PARAMS = ["Level", "Stretch", "FFT Size", "Window", "Start", "End", "Playhead", "Direction",
          "Play", "Freeze", "Loop", "Rewind",
          "Pitch Shift", "Freq Shift", "Spread", "Binaural", "Tonal/Noise", "T/N Bandwidth", "Compress", "Smooth",
          "Harm Count", "Harm Base", "Harm Bandwidth", "Harm Gauss", "Low Cut", "High Cut", "Damp", "Stop Band"] + \
         OCT_NAMES + ["Ratio %d" % k for k in range(1, 5)] + ["Ratio Level %d" % k for k in range(1, 5)] + BAND_NAMES + \
         ["FF Shape", "Harmonics On", "Tonal On", "Octave On", "Ratio On", "Spread On", "Compress On", "Pitch On", "Shift On",
          "Filter On", "Free Filter On",
          "Attack", "Release", "Velocity", "Voices", "Root Key", "Bend Range", "Keytrack", "Mono", "Width", "Glide", "Mod Depth",
          "Browse", "Browse Up", "Browse Down", "Browse Open", "Browse Back", "Browse Path"] + \
         ["Browse Line %d" % k for k in range(1, 8)] + ["Browse Pick %d" % k for k in range(1, 8)] + \
         ["Sample Prev", "Sample Next", "Sample", "Status", "Info"] + ["Wave %03d" % c for c in range(1, WAVE_COLS + 1)] + ["Bank"]
P = {n: i for i, n in enumerate(PARAMS)}
CHOICES = {"FFT Size": ["1K", "2K", "4K", "8K", "16K", "32K", "64K"], "Window": ["Hann", "Hamming", "Blackman", "B-Harris", "Paul"],
           "Playhead": ["Free", "Held", "Retrig"], "Direction": ["Fwd", "Ping", "Rev"],
           "FF Shape": ["-", "Flat", "Dark", "Bright", "Hollow", "Air"], "Velocity": ["Off", "Soft", "Full"],
           "Width": ["Mono", "Wide", "Huge"]}
BOOLS = ["Play", "Freeze", "Loop", "Harm Gauss", "Stop Band", "Harmonics On", "Tonal On", "Octave On", "Ratio On", "Spread On",
         "Compress On", "Pitch On", "Shift On", "Filter On", "Free Filter On", "Keytrack", "Mono"]


def H(name):
    return "Parameter %d" % P[name]


# ------------------------------------------------------------------------------------------------------------------
# Palette: clean graphite panels, bone-white print, GreasyCratez red as the one accent. No textures.
# ------------------------------------------------------------------------------------------------------------------
# 0.4: a 90's rack sampler. A black faceplate with white silkscreen, coloured knob caps on knurled black skirts,
# rubber keys with red LEDs, and every display a green phosphor screen (bezel, glass, scanlines, glow).
BG_TOP, BG_BOT = (27, 27, 29), (17, 17, 19)
CARD_TOP, CARD_BOT = (31, 31, 33), (24, 24, 26)
EDGE = (255, 255, 255)        # hairlines, used with a low alpha
PRINT = (236, 234, 226)       # silkscreen white
PRINT_SOFT = (196, 194, 188)
MUTED = (132, 130, 126)       # sub-titles, notes
INK = (16, 16, 18)
TEXT = PRINT
GLASS = (5, 15, 9)            # the screens
PHOS = (118, 255, 150)        # phosphor green
PHOS_HI = (205, 255, 215)
PHOS_MID = (64, 196, 104)
PHOS_DIM = (30, 96, 54)
LINE = PHOS_MID               # second lines on a screen (status, path)
LCD_BG = GLASS
LCD_TEXT = PHOS
RED = (226, 38, 43)           # GreasyCratez red: LEDs, the maker's name
RED_HI = (255, 92, 80)
RED_LO = (186, 26, 32)
CAPS = {"orange": (226, 104, 38), "green": (34, 150, 96), "cream": (226, 206, 150), "red": (200, 40, 40),
        "grey": (150, 150, 150)}
W, HT = 1280, 628
SS = 4
VAL_H = 22
NAME_DY, PILL_DY = 12, 24     # printed name centre / value pill top, below a control's bottom edge
BAND = 30                     # card title band

FONT_MONT = os.path.join(HERE, "fonts", "Montserrat-VF.ttf")
FONT_MONO = os.path.join(HERE, "fonts", "DejaVuSansMono.ttf")
FONT_MONO_B = os.path.join(HERE, "fonts", "DejaVuSansMono-Bold.ttf")
FONT_PIX = os.path.join(HERE, "fonts", "Silkscreen-Regular.ttf")
_FONTS = {}


def font(path, size, weight=None):
    key = (path, size, weight)
    if key not in _FONTS:
        f = ImageFont.truetype(path, size)
        if weight:
            f.set_variation_by_name(weight)
        _FONTS[key] = f
    return _FONTS[key]


def mont(size, weight="Bold"):
    return font(FONT_MONT, int(size), weight)


class BlendDraw:
    """ImageDraw for an RGBA image that blends translucent ink over it (PIL's own draw replaces the pixels, alpha
    and all, so a 10 % line on an RGBA image comes out solid once the image is flattened)"""

    def __init__(self, im):
        self.im = im

    def __getattr__(self, name):
        if name in ("textlength", "textbbox", "textsize"):
            return getattr(ImageDraw.Draw(self.im), name)

        def draw(*a, **k):
            layer = Image.new("RGBA", self.im.size, (0, 0, 0, 0))
            r = getattr(ImageDraw.Draw(layer), name)(*a, **k)
            self.im.alpha_composite(layer)
            return r
        return draw


def rgba(rgb, a=255):
    return tuple(rgb[:3]) + (a,)


def argb(rgb, a=255):
    return "%02x%02x%02x%02x" % (a, rgb[0], rgb[1], rgb[2])


def mix(c1, c2, t):
    return tuple(int(round(c1[i] + (c2[i] - c1[i]) * t)) for i in range(3))


def tracked(d, xy, text, fnt, fill, track=1.5, anchor="mm"):
    """Text with letter spacing. anchor 'mm' = centred on xy, 'lm' = left edge at xy, 'rm' = right edge."""
    widths = [d.textlength(ch, font=fnt) for ch in text]
    total = sum(widths) + track * (len(text) - 1)
    x = xy[0] - total / 2 if anchor[0] == "m" else (xy[0] - total if anchor[0] == "r" else xy[0])
    asc, desc = fnt.getmetrics()
    y = xy[1] - (asc + desc) / 2 + desc * 0.35 if anchor[1] == "m" else xy[1]
    for ch, w_ in zip(text, widths):
        d.text((x, y), ch, font=fnt, fill=fill)
        x += w_ + track
    return total


def text_w(text, fnt, track):
    d = ImageDraw.Draw(Image.new("L", (1, 1)))
    return sum(d.textlength(ch, font=fnt) for ch in text) + track * (len(text) - 1)


def downsample(im, w, h):
    return im.resize((w, h), Image.LANCZOS)


def vgrad(w, h, c1, c2):
    """top-to-bottom gradient (fast: one column, stretched)"""
    col = Image.new("RGB", (1, h))
    for y in range(h):
        col.putpixel((0, y), mix(c1, c2, y / max(1, h - 1)))
    return col.resize((w, h))


def rounded_fill(w, h, r, c_top, c_bot):
    """an RGBA rounded rectangle filled with a vertical gradient"""
    body = vgrad(w, h, c_top, c_bot).convert("RGBA")
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, w - 1, h - 1], radius=r, fill=255)
    body.putalpha(m)
    return body


def soft_shadow(size, box, r, alpha, blur):
    sh = Image.new("RGBA", size, (0, 0, 0, 0))
    ImageDraw.Draw(sh).rounded_rectangle(box, radius=r, fill=(0, 0, 0, alpha))
    return sh.filter(ImageFilter.GaussianBlur(blur))


# ------------------------------------------------------------------------------------------------------------------
# Controls
# ------------------------------------------------------------------------------------------------------------------
def knob_strip(size, cap="cream", frames=127, sweep=300.0):
    """A 90's sampler knob: a knurled black skirt, a coloured cap, a pointer line across both, printed scale ticks."""
    big = size * SS
    c = big / 2
    a0 = 90 + (360 - sweep) / 2
    r_skirt = big * 0.385
    r_cap = big * 0.255
    capc = CAPS[cap]
    base = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(base)
    # the printed scale: eleven ticks, longer at the ends and the middle
    for k in range(11):
        a = math.radians(a0 + sweep * k / 10)
        r0, r1 = big * (0.425 if k in (0, 5, 10) else 0.44), big * 0.488
        d.line([(c + math.cos(a) * r0, c + math.sin(a) * r0), (c + math.cos(a) * r1, c + math.sin(a) * r1)],
               fill=rgba(PRINT, 210 if k in (0, 5, 10) else 120), width=max(SS, int(big * 0.016)))
    base.alpha_composite(soft_shadow((big, big), [c - r_skirt, c - r_skirt + big * 0.04, c + r_skirt, c + r_skirt + big * 0.07],
                                     int(r_skirt), 170, big * 0.03))
    # skirt: black, knurled at its rim (the ridges are fine and even, so they need not turn)
    skirt = rounded_fill(int(2 * r_skirt), int(2 * r_skirt), int(r_skirt), (58, 58, 62), (14, 14, 16))
    base.alpha_composite(skirt, (int(c - r_skirt), int(c - r_skirt)))
    d = ImageDraw.Draw(base)
    n_r = 48
    for k in range(n_r):
        a = 2 * math.pi * k / n_r
        p0 = (c + math.cos(a) * r_skirt * 0.80, c + math.sin(a) * r_skirt * 0.80)
        p1 = (c + math.cos(a) * r_skirt * 0.985, c + math.sin(a) * r_skirt * 0.985)
        lit = 0.5 + 0.5 * math.cos(a + math.radians(135))
        d.line([p0, p1], fill=(int(20 + 60 * lit),) * 3 + (255,), width=max(1, int(SS * 0.9)))
    d.ellipse([c - r_skirt, c - r_skirt, c + r_skirt, c + r_skirt], outline=(6, 6, 8, 255), width=max(1, SS))
    d.ellipse([c - r_skirt * 0.80, c - r_skirt * 0.80, c + r_skirt * 0.80, c + r_skirt * 0.80], fill=(22, 22, 25, 255))
    # cap: a coloured dome, lit from the top left
    dcap = int(2 * r_cap)
    yy, xx = np.mgrid[0:dcap, 0:dcap].astype(np.float32)
    t = np.clip(np.hypot((xx - r_cap * 0.7) / (r_cap * 1.7), (yy - r_cap * 0.55) / (r_cap * 1.7)), 0, 1)[..., None]
    hi, lo = np.asarray(mix(capc, (255, 255, 255), 0.35), np.float32), np.asarray(mix(capc, (0, 0, 0), 0.38), np.float32)
    dome = Image.fromarray(np.uint8(hi * (1 - t) + lo * t), "RGB").convert("RGBA")
    m = Image.new("L", dome.size, 0)
    ImageDraw.Draw(m).ellipse([0, 0, dcap - 1, dcap - 1], fill=255)
    dome.putalpha(m)
    base.alpha_composite(dome, (int(c - r_cap), int(c - r_cap)))
    d = ImageDraw.Draw(base)
    d.ellipse([c - r_cap, c - r_cap, c + r_cap, c + r_cap], outline=rgba(mix(capc, (0, 0, 0), 0.6)), width=max(1, SS))
    ptr = (20, 20, 22) if cap == "cream" else (246, 244, 238)
    strip = Image.new("RGBA", (size, size * frames), (0, 0, 0, 0))
    for fi in range(frames):
        v = fi / (frames - 1)
        im = base.copy()
        dd = ImageDraw.Draw(im)
        rot = math.radians(a0 + sweep * v)
        w_ = max(SS * 2, int(big * 0.04))
        # on the cap ...
        p0 = (c + math.cos(rot) * r_cap * 0.15, c + math.sin(rot) * r_cap * 0.15)
        p1 = (c + math.cos(rot) * r_cap * 0.92, c + math.sin(rot) * r_cap * 0.92)
        dd.line([p0, p1], fill=rgba(ptr), width=w_)
        # ... and carried on across the skirt in white
        p2 = (c + math.cos(rot) * r_skirt * 0.84, c + math.sin(rot) * r_skirt * 0.84)
        p3 = (c + math.cos(rot) * r_skirt * 0.97, c + math.sin(rot) * r_skirt * 0.97)
        dd.line([p2, p3], fill=rgba(PRINT), width=w_)
        strip.paste(downsample(im, size, size), (0, fi * size))
    return strip


FADER_W, CAP_H, FADER_PAD = 56, 26, 6


def fader_geom(h):
    """travel of the cap's centre: (top y, bottom y) inside a fader image h tall"""
    return FADER_PAD + CAP_H / 2, h - FADER_PAD - CAP_H / 2


def fader_strip(h, frames=101):
    """A mixer slot with a phosphor-green level in it, under a black ridged cap with a white line."""
    w = FADER_W
    y_top, y_bot = fader_geom(h)
    strip = Image.new("RGBA", (w, h * frames), (0, 0, 0, 0))
    cw, chh = 42 * SS, CAP_H * SS
    cap = rounded_fill(int(cw), int(chh), SS * 3, (70, 70, 74), (20, 20, 22))
    cd = ImageDraw.Draw(cap)
    for k in range(1, 6):
        if k == 3:
            continue
        yk = chh * k / 6
        cd.line([(SS * 4, yk), (cw - SS * 4, yk)], fill=(8, 8, 10, 255), width=SS)
        cd.line([(SS * 4, yk + SS), (cw - SS * 4, yk + SS)], fill=(96, 96, 100, 255), width=SS)
    for fi in range(frames):
        v = fi / (frames - 1)
        big = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
        d = ImageDraw.Draw(big)
        cx = w * SS / 2
        sw = 3 * SS
        d.rectangle([cx - sw, FADER_PAD * SS, cx + sw, (h - FADER_PAD) * SS], fill=(4, 10, 6, 255), outline=(70, 70, 74, 255), width=SS)
        yc = (y_bot - (y_bot - y_top) * v) * SS
        if v > 0.0:
            d.rectangle([cx - sw + SS, yc, cx + sw - SS, (h - FADER_PAD) * SS - SS], fill=rgba(PHOS_MID))
            d.line([(cx, yc), (cx, (h - FADER_PAD) * SS - SS)], fill=rgba(PHOS), width=SS)
        big.alpha_composite(soft_shadow(big.size, [cx - cw / 2, yc - chh / 2 + SS * 3, cx + cw / 2, yc + chh / 2 + SS * 4],
                                        SS * 3, 190, SS * 3))
        big.alpha_composite(cap, (int(cx - cw / 2), int(yc - chh / 2)))
        d = ImageDraw.Draw(big)
        d.rounded_rectangle([cx - cw / 2, yc - chh / 2, cx + cw / 2, yc + chh / 2], radius=SS * 3, outline=(6, 6, 8, 255), width=SS)
        d.line([(cx - cw / 2 + SS * 3, yc), (cx + cw / 2 - SS * 3, yc)], fill=rgba(PRINT), width=SS * 2)
        strip.paste(downsample(big, w, h), (0, fi * h))
    return strip


def rubber_key(w, h, r=None, tint=None):
    """the body of a rubber key (at SS scale): a grey cap with a soft top light, in a dark slot"""
    r = r if r is not None else SS * 5
    big = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    big.alpha_composite(soft_shadow(big.size, [SS * 2, SS * 4, w * SS - SS * 2, h * SS - SS], r, 170, SS * 2))
    top, bot = (74, 74, 78), (46, 46, 50)
    if tint:
        top, bot = mix(top, tint, 0.55), mix(bot, tint, 0.55)
    big.alpha_composite(rounded_fill(w * SS - 4 * SS, h * SS - 4 * SS, r, top, bot), (2 * SS, 2 * SS))
    d = ImageDraw.Draw(big)
    d.rounded_rectangle([2 * SS, 2 * SS, w * SS - 2 * SS - 1, h * SS - 2 * SS - 1], radius=r, outline=(10, 10, 12, 255), width=SS)
    d.line([(2 * SS + r, 3 * SS + SS // 2), (w * SS - 2 * SS - r, 3 * SS + SS // 2)], fill=(255, 255, 255, 46), width=SS)
    return big


def led(big, cx, cy, rad, on):
    """a round red LED (at SS scale), glowing when on"""
    if on:
        g = Image.new("RGBA", big.size, (0, 0, 0, 0))
        ImageDraw.Draw(g).ellipse([cx - rad * 2.6, cy - rad * 2.6, cx + rad * 2.6, cy + rad * 2.6], fill=rgba(RED_HI, 120))
        big.alpha_composite(g.filter(ImageFilter.GaussianBlur(rad * 1.2)))
    d = ImageDraw.Draw(big)
    d.ellipse([cx - rad - SS, cy - rad - SS, cx + rad + SS, cy + rad + SS], fill=(8, 8, 10, 255))
    d.ellipse([cx - rad, cy - rad, cx + rad, cy + rad], fill=rgba(RED_HI if on else (70, 18, 18)))
    if on:
        d.ellipse([cx - rad * 0.45, cy - rad * 0.55, cx + rad * 0.15, cy - rad * 0.05], fill=(255, 220, 210, 230))


def chip(text, on, w, h, size=14, seed=0):
    """A stage switch: a rubber key with a red LED at its left; when on, the LED lights and the key turns red."""
    big = rubber_key(w, h, r=SS * 4, tint=(120, 34, 32) if on else None)
    led(big, h * SS * 0.42, h * SS / 2, h * SS * 0.13, on)
    d = ImageDraw.Draw(big)
    txt = (255, 255, 255) if on else (128, 126, 122)
    tracked(d, ((w * SS + h * SS * 0.70) / 2, h * SS / 2), text, font(FONT_SEMI, int(size * SS * 1.02)), rgba(txt), track=SS * 0.6)
    return downsample(big, w, h)


def toggle(on, w, h):
    """A switch inside a bank of knobs (ON / OFF)."""
    return chip("ON" if on else "OFF", on, w, h, size=16)


def draw_icon(d, kind, cx, cy, s, fill):
    if kind == "play":
        d.polygon([(cx - s * 0.55, cy - s * 0.7), (cx + s * 0.75, cy), (cx - s * 0.55, cy + s * 0.7)], fill=fill)
    elif kind == "freeze":                                     # pause bars: the playhead holds still
        d.rectangle([cx - s * 0.6, cy - s * 0.7, cx - s * 0.2, cy + s * 0.7], fill=fill)
        d.rectangle([cx + s * 0.2, cy - s * 0.7, cx + s * 0.6, cy + s * 0.7], fill=fill)
    elif kind == "loop":
        wd = max(2, int(s * 0.18))
        d.arc([cx - s, cy - s * 0.62, cx + s, cy + s * 0.62], 200, 340, fill=fill, width=wd)
        d.arc([cx - s, cy - s * 0.62, cx + s, cy + s * 0.62], 20, 160, fill=fill, width=wd)
        d.polygon([(cx + s * 0.55, cy - s * 0.85), (cx + s * 0.95, cy - s * 0.52), (cx + s * 0.45, cy - s * 0.30)], fill=fill)
        d.polygon([(cx - s * 0.55, cy + s * 0.85), (cx - s * 0.95, cy + s * 0.52), (cx - s * 0.45, cy + s * 0.30)], fill=fill)
    elif kind == "rewind":
        d.rectangle([cx - s * 0.85, cy - s * 0.65, cx - s * 0.62, cy + s * 0.65], fill=fill)
        d.polygon([(cx + s * 0.85, cy - s * 0.65), (cx - s * 0.45, cy), (cx + s * 0.85, cy + s * 0.65)], fill=fill)


TRANSPORT_TINT = {"play": (150, 40, 36)}                   # PLAY is the red key, like a REC key


def transport_button(icon, text, on, w, h):
    """A big rubber transport key: an LED in its top-left corner, the icon and the legend printed on the cap."""
    big = rubber_key(w, h, r=SS * 6, tint=TRANSPORT_TINT.get(icon))
    led(big, SS * 16, SS * 15, SS * 4.5, on)
    d = ImageDraw.Draw(big)
    fg = PRINT if on else (200, 198, 192)
    draw_icon(d, icon, w * SS / 2, h * SS * 0.42, h * SS * 0.15, rgba(fg))
    tracked(d, (w * SS / 2, h * SS * 0.76), text, font(FONT_SEMI, int(h * SS * 0.18)), rgba(fg), track=SS * 2.0)
    return downsample(big, w, h)


def pill_key(text, w, h, size=None):
    big = rubber_key(w, h, r=SS * 4)
    d = ImageDraw.Draw(big)
    tracked(d, (w * SS / 2, h * SS / 2), text, font(FONT_SEMI, int((size or h * 0.40) * SS * 1.05)), rgba(PRINT), track=SS * 1.6)
    return downsample(big, w, h)


def radio(text, on, w, h):
    return chip(text, on, w, h, size=int(h * 0.34))


WAVE_INK = [PHOS, PHOS_DIM, PHOS_HI]                       # inside the range, outside it, START / END


def wave_strip(colw, h):
    """one waveform column per frame: phosphor green inside the range, dim outside, a bright cursor at START / END"""
    frames = 3 * WAVE_LEVELS
    strip = Image.new("RGBA", (colw, h * frames), (0, 0, 0, 0))
    for f in range(frames):
        lv, shade = f % WAVE_LEVELS, f // WAVE_LEVELS
        im = Image.new("RGBA", (colw, h), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)
        half = 1 + int(round(lv / float(WAVE_LEVELS - 1) * (h // 2 - 3)))
        if shade == 2:
            for y in range(0, h, 4):                         # a dotted cursor line, like a CRT marker
                d.rectangle([colw // 2 - 1, y, colw // 2, y + 1], fill=rgba(PHOS_HI, 255))
        bw = max(1, colw - 3) if colw > 4 else max(1, colw - 1)
        d.rectangle([0, h // 2 - half, bw - 1, h // 2 + half - 1], fill=rgba(WAVE_INK[shade]))
        if shade == 0 and bw >= 3:
            d.line([(bw // 2, h // 2 - half), (bw // 2, h // 2 + half - 1)], fill=rgba(PHOS_HI, 140))
        strip.paste(im, (0, f * h))
    return strip


# ------------------------------------------------------------------------------------------------------------------
# Panel pieces
# ------------------------------------------------------------------------------------------------------------------
def panel():
    """a black faceplate, a little lighter at the top"""
    return vgrad(W, HT, BG_TOP, BG_BOT).convert("RGBA")


def mono(size, bold=False):
    return font(FONT_MONO_B if bold else FONT_MONO, int(size))


def card(im, x, y, w, h, title=None, sub=None, radius=6, seed=None):
    """a silkscreened section of the faceplate: a thin white frame, its title on a white label like a printed legend"""
    d = BlendDraw(im)
    d.rounded_rectangle([x, y, x + w - 1, y + h - 1], radius=radius, fill=rgba((255, 255, 255), 6), outline=rgba(PRINT, 58), width=1)
    if title is not None:
        f = font(FONT_SEMI, 15)
        tw = text_w(title, f, 2.4)
        d.rectangle([x + 12, y + 7, x + 12 + tw + 18, y + BAND - 6], fill=rgba(PRINT, 236))
        tracked(d, (x + 21, y + BAND / 2 + 1), title, f, rgba((14, 14, 16)), track=2.4, anchor="lm")
        if sub:
            tracked(d, (x + 12 + tw + 30, y + BAND / 2 + 1), sub.upper(), font(FONT_MED, 12), rgba(MUTED), track=1.4, anchor="lm")


def screen(im, x, y, w, h, radius=6, bezel=5):
    """a green phosphor screen: a dark bezel, the glass with a faint glow in its middle, scanlines, a glint"""
    x, y, w, h = int(x), int(y), int(w), int(h)
    im.alpha_composite(soft_shadow(im.size, [x - 1, y + 1, x + w + 1, y + h + 3], radius + 2, 170, 3))
    d = BlendDraw(im)
    d.rounded_rectangle([x - 2, y - 2, x + w + 1, y + h + 1], radius=radius + 2, fill=rgba((44, 44, 48)), outline=rgba((8, 8, 10)), width=1)
    d.line([(x + radius, y - 1), (x + w - radius, y - 1)], fill=rgba(PRINT, 40), width=1)
    gx, gy, gw, gh = x + bezel - 2, y + bezel - 2, w - 2 * bezel + 4, h - 2 * bezel + 4
    yy, xx = np.mgrid[0:gh, 0:gw].astype(np.float32)
    t = np.clip(np.hypot((xx - gw / 2) / (gw * 0.62), (yy - gh / 2) / (gh * 0.75)), 0, 1)[..., None]
    mid = np.asarray(mix(GLASS, PHOS_DIM, 0.30), np.float32)
    edge = np.asarray((2, 6, 4), np.float32)
    glass = np.uint8(mid * (1 - t) + edge * t)
    glass[::3, :, :] = (glass[::3, :, :].astype(np.float32) * 0.62).astype(np.uint8)       # scanlines
    gl = Image.fromarray(glass, "RGB").convert("RGBA")
    m = Image.new("L", (gw, gh), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, gw - 1, gh - 1], radius=max(2, radius - 2), fill=255)
    gl.putalpha(m)
    im.alpha_composite(gl, (gx, gy))
    d = BlendDraw(im)
    d.rounded_rectangle([gx, gy, gx + gw - 1, gy + gh - 1], radius=max(2, radius - 2), outline=rgba((0, 0, 0), 200), width=2)
    # a soft glint across the top left of the glass
    gli = Image.new("RGBA", im.size, (0, 0, 0, 0))
    ImageDraw.Draw(gli).ellipse([gx - gw * 0.1, gy - gh * 0.9, gx + gw * 0.55, gy + gh * 0.28], fill=(255, 255, 255, 9))
    im.alpha_composite(gli.filter(ImageFilter.GaussianBlur(6)))
    return gx, gy, gw, gh


def inset(im, x, y, w, h, radius=8):
    return screen(im, x, y, w, h, radius=radius)


def glow_text(im, xy, text, fnt, colour=PHOS, anchor="lm", glow=110):
    """phosphor text: the letters over a soft halo of themselves"""
    layer = Image.new("RGBA", im.size, (0, 0, 0, 0))
    ImageDraw.Draw(layer).text(xy, text, font=fnt, fill=rgba(colour, glow), anchor=anchor)
    im.alpha_composite(layer.filter(ImageFilter.GaussianBlur(2.2)))
    BlendDraw(im).text(xy, text, font=fnt, fill=rgba(colour), anchor=anchor)


SEG = {"0": "abcdef", "1": "bc", "2": "abged", "3": "abgcd", "4": "fgbc", "5": "afgcd", "6": "afgedc", "7": "abc", "8": "abcdefg",
       "9": "abcdfg"}


def seven_seg(d, x, y, w, h, ch, on, off):
    """one seven-segment digit in a box w x h at (x, y)"""
    t = max(2, int(w * 0.2))
    segs = {"a": [(x + t, y), (x + w - t, y + t)], "g": [(x + t, y + h / 2 - t / 2), (x + w - t, y + h / 2 + t / 2)],
            "d": [(x + t, y + h - t), (x + w - t, y + h)], "f": [(x, y + t), (x + t, y + h / 2 - t / 2)],
            "b": [(x + w - t, y + t), (x + w, y + h / 2 - t / 2)], "e": [(x, y + h / 2 + t / 2), (x + t, y + h - t)],
            "c": [(x + w - t, y + h / 2 + t / 2), (x + w, y + h - t)]}
    for s, box in segs.items():
        d.rectangle(box, fill=on if s in SEG.get(ch, "") else off)


def led_window(im, x, y, w, h, digits):
    """the smoked red window at the left of the faceplate, with the page number in red segments"""
    d = BlendDraw(im)
    d.rounded_rectangle([x, y, x + w, y + h], radius=3, fill=rgba((34, 6, 8)), outline=rgba((6, 6, 8)), width=2)
    layer = Image.new("RGBA", im.size, (0, 0, 0, 0))
    ld = ImageDraw.Draw(layer)
    dw, dh = 11, h - 14
    x0 = x + (w - (len(digits) * dw + (len(digits) - 1) * 5)) / 2
    for k, ch in enumerate(digits):
        seven_seg(ld, x0 + k * (dw + 5), y + 7, dw, dh, ch, (255, 60, 48, 255), (70, 14, 14, 255))
    im.alpha_composite(layer.filter(ImageFilter.GaussianBlur(1.8)))
    im.alpha_composite(layer)
    d = BlendDraw(im)
    d.line([(x + 3, y + 3), (x + w - 3, y + 3)], fill=rgba((255, 255, 255), 30), width=1)


def wordmark(d, x, cy):
    """STRAIN with its letters pulled further apart one by one (a sample being stretched), a red band under it"""
    f = mont(25, "ExtraBold")
    gaps = [3, 5, 7, 9, 11]
    xx = x
    for i, ch in enumerate("STRAIN"):
        d.text((xx, cy), ch, font=f, fill=rgba(PRINT), anchor="lm")
        xx += d.textlength(ch, font=f) + (gaps[i] if i < len(gaps) else 0)
    d.line([(x + 1, cy + 16), (xx - 1, cy + 16)], fill=rgba(RED), width=2)
    for px in (x + 1, xx - 1):
        d.ellipse([px - 2.5, cy + 13.5, px + 2.5, cy + 18.5], fill=rgba(RED))
    return xx


def crate_icon(d, x, y, s, col):
    """A record crate: the GreasyCratez mark."""
    d.rounded_rectangle([x, y, x + s, y + s * 0.78], radius=3, outline=col, width=2)
    for k in range(1, 3):
        yy = y + s * 0.78 * k / 3
        d.line([x + 3, yy, x + s - 3, yy], fill=col, width=1)
    d.rounded_rectangle([x + s * 0.3, y + 4, x + s * 0.7, y + s * 0.2], radius=2, outline=col, width=1)
    d.ellipse([x + s * 0.18, y - s * 0.42, x + s * 0.82, y + s * 0.22], outline=col, width=2)
    d.ellipse([x + s * 0.45, y - s * 0.15, x + s * 0.55, y - s * 0.05], fill=col)


PAGE_NO = {"": 1, "SPECTRAL": 2, "MIXERS": 3, "FREE FILTER": 4, "PLAY": 5, "SAMPLE": 6}


def screw(d, cx, cy, r=5):
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=rgba((70, 70, 74)), outline=rgba((10, 10, 12)), width=1)
    d.line([(cx - r * 0.6, cy - r * 0.6), (cx + r * 0.6, cy + r * 0.6)], fill=rgba((16, 16, 18)), width=2)


def header(im, page, hint=""):
    """the faceplate's top strip: the red page window, the STRAIN wordmark, the maker, and the page on a little screen"""
    x, y, w, h = 10, 8, W - 20, 44
    d = BlendDraw(im)
    d.rectangle([x, y, x + w - 1, y + h - 1], fill=rgba((12, 12, 14)))
    d.line([(x, y + h - 1), (x + w - 1, y + h - 1)], fill=rgba(PRINT, 50), width=1)
    led_window(im, 20, y + 5, 44, h - 10, "%02d" % PAGE_NO.get(page, 1))
    d = BlendDraw(im)
    right = wordmark(d, 78, y + h / 2 - 2)
    tracked(d, (right + 16, y + h / 2 - 7), "SAMPLE STRETCHER", font(FONT_SEMI, 11), rgba(PRINT_SOFT), track=2.2, anchor="lm")
    tracked(d, (right + 16, y + h / 2 + 8), "GREASYCRATEZ", font(FONT_SEMI, 11), rgba(RED), track=2.4, anchor="lm")
    if page:
        sw_ = 236
        gx, gy, gw, gh = screen(im, W - 22 - sw_, y + 5, sw_, h - 10, radius=4, bezel=4)
        glow_text(im, (gx + 10, gy + gh / 2), "PAGE %d" % PAGE_NO[page], mono(13), PHOS_MID)
        glow_text(im, (gx + gw - 10, gy + gh / 2), page, mono(16, True), PHOS, anchor="rm")
        if hint:
            d = BlendDraw(im)
            tracked(d, (W - 22 - sw_ - 18, y + h / 2 + 1), hint.upper(), font(FONT_MED, 12), rgba(MUTED), track=1.4, anchor="rm")
    else:
        crate_icon(d, W - 62, y + 18, 26, rgba(PRINT_SOFT))


def name_under(d, wd, text, colour=PRINT):
    """a control's printed name, centred under it"""
    x0, y0, w, h = control_box(wd)
    tracked(d, (x0 + w / 2, y0 + h + NAME_DY), text.upper(), font(FONT_SEMI, 15), rgba(colour), track=1.6)


def notes(d, x, y, lines, colour=MUTED, size=14, step=19):
    f = font(FONT_MED, size)
    for i, t in enumerate(lines):
        d.text((x, y + i * step), t, font=f, fill=rgba(mix(colour, PRINT, 0.25)))


def value_pill(pw):
    """the little screen the MPC prints a value into"""
    im = Image.new("RGBA", (pw + 6, VAL_H + 6), (0, 0, 0, 0))
    screen(im, 3, 3, pw, VAL_H, radius=4, bezel=3)
    return im.crop((3, 3, 3 + pw, 3 + VAL_H))


def badge(d, x, y):
    """the GreasyCratez mark: a record crate, the name and the tag line"""
    crate_icon(d, x, y + 22, 40, rgba(PRINT_SOFT))
    tracked(d, (x + 56, y + 28), "GreasyCratez", font(FONT_SEMI, 26), rgba(PRINT), track=0.5, anchor="lm")
    tracked(d, (x + 57, y + 54), "CRATE-DUG FILTH  •  MADE FOR MPC", font(FONT_SEMI, 12), rgba(MUTED), track=1.8, anchor="lm")


# ------------------------------------------------------------------------------------------------------------------
# Layout: every live control of every page, shared by TUI.json and the previews.
#   knob   dict(param, cx, cy, size, cw)            a film-strip knob, its value under it, double-tap to type
#   fader  dict(param, cx, y, h, cw)                a vertical fader, its value under it
#   switch dict(param, x, y, w, h, img)             a touch switch (on / off images)
#   toggle dict(param, cx, cy, w, h)                a switch inside a bank of knobs (ON / OFF), its value under it
#   radio  dict(param, idx, n, x, y, w, h, img)     one button of a choice
#   key    dict(param, x, y, w, h, img)             every touch flips the parameter (the plugin acts on it)
#   lcd    dict(param, x, y, w, h, size, just)      a text display
#   bline  dict(param, pick, x, y, w, h, size)      a browser line with a touch area
#   wave   dict(x, y, colw, h, strip)               the waveform columns under a touch shield
# Each widget may carry "label" (printed under it) and "dark" (light text on a dark ground).
# ------------------------------------------------------------------------------------------------------------------
# Knob caps, by the bank they sit in (a sampler's panel colour-codes its sections)
CAP_OF = {"Stretch": "orange", "FFT Size": "orange", "Window": "orange", "Level": "cream",
          "Start": "green", "End": "green", "Playhead": "green", "Direction": "green",
          "Pitch Shift": "cream", "Freq Shift": "cream", "Spread": "cream", "Binaural": "cream",
          "Tonal/Noise": "green", "T/N Bandwidth": "green", "Compress": "green", "Smooth": "green",
          "Harm Count": "orange", "Harm Base": "orange", "Harm Bandwidth": "orange",
          "Low Cut": "green", "High Cut": "green", "Damp": "green",
          "Attack": "green", "Release": "green", "Velocity": "green", "Voices": "green",
          "Root Key": "cream", "Bend Range": "cream", "Width": "orange", "Glide": "orange", "Mod Depth": "orange",
          "Browse": "cream"}


def cap_of(wd):
    if wd["param"].startswith("Ratio "):
        return "cream"
    if wd["param"] == "Level" and wd.get("cw") == 150:
        return "orange"                                  # PLAY's OUTPUT bank is all orange
    return CAP_OF.get(wd["param"], "cream")


def knob_png(wd):
    return "knob_%d_%s.png" % (wd["size"], cap_of(wd))


def control_box(wd):
    """the control itself (knob face, fader, toggle), without its value line"""
    k = wd["kind"]
    if k == "knob":
        return wd["cx"] - wd["size"] // 2, wd["cy"] - wd["size"] // 2, wd["size"], wd["size"]
    if k == "fader":
        return wd["cx"] - FADER_W // 2, wd["y"], FADER_W, wd["h"]
    if k == "toggle":
        return wd["cx"] - wd["w"] // 2, wd["cy"] - wd["slot"] // 2, wd["w"], wd["slot"]
    return wd["x"], wd["y"], wd["w"], wd["h"]


def cell_box(wd):
    """the whole cell the TUI places (control + value pill)"""
    k = wd["kind"]
    if k == "knob":
        cw = wd["cw"]
        return wd["cx"] - cw // 2, wd["cy"] - wd["size"] // 2, cw, wd["size"] + PILL_DY + VAL_H
    if k == "fader":
        cw = wd["cw"]
        return wd["cx"] - cw // 2, wd["y"], cw, wd["h"] + PILL_DY + VAL_H
    if k == "toggle":
        cw = wd["cw"]
        return wd["cx"] - cw // 2, wd["cy"] - wd["slot"] // 2, cw, wd["slot"] + PILL_DY + VAL_H
    if k == "wave":
        return wd["x"], wd["y"], wd["colw"] * WAVE_COLS, wd["h"]
    return wd["x"], wd["y"], wd["w"], wd["h"]


def pill_w(wd):
    return min(96, wd["cw"] - 6)


def pill_xy(wd):
    x0, y0, w, h = control_box(wd)
    return int(x0 + w / 2 - pill_w(wd) // 2), int(y0 + h + PILL_DY)


def bank_x(x0, w, n, cw):
    """centres of n cells cw wide, spread evenly across x0 .. x0 + w"""
    gap = (w - n * cw) / (n + 1)
    return [int(x0 + gap + cw / 2 + k * (cw + gap)) for k in range(n)]


# --- MAIN ---------------------------------------------------------------------------------------------------------
HDR_Y, HDR_H = 8, 44
WV_X, WV_Y, WV_W, WV_H = 10, 60, 990, 210              # the waveform display
WAVE_COLW, WAVE_H = 8, 150
WAVE_X0, WAVE_Y0 = WV_X + (WV_W - WAVE_COLW * WAVE_COLS) // 2, WV_Y + 16
TR_X, TR_W = 1010, 260                                 # transport card
CH_Y, CH_H = 278, 72                                   # the chain
CHAIN = [("Harmonics On", "HARMONICS"), ("Tonal On", "TONAL/NOISE"), ("Octave On", "OCTAVES"), ("Ratio On", "RATIOS"),
         ("Spread On", "SPREAD"), ("Compress On", "COMPRESS"), ("Pitch On", "PITCH"), ("Shift On", "FREQ SHIFT"),
         ("Filter On", "FILTER"), ("Free Filter On", "FREE FILTER")]
CHIP_W, CHIP_H, CHIP_GAP = 108, 34, 13
CHIP_X0 = (W - (len(CHAIN) * CHIP_W + (len(CHAIN) - 1) * CHIP_GAP)) // 2
MK_Y = 358                                             # the two knob cards
MAIN_KNOB = 86


def main_widgets():
    wg = []
    # header: the sample, its status, PREV / NEXT
    wg.append(dict(kind="lcd", param="Sample", x=380, y=HDR_Y + 6, w=330, h=HDR_H - 12, size=20, just="centred"))
    wg.append(dict(kind="lcd", param="Status", x=716, y=HDR_Y + 6, w=230, h=HDR_H - 12, size=15, just="centred", colour=LINE))
    wg.append(dict(kind="key", param="Sample Prev", x=962, y=HDR_Y + 6, w=100, h=HDR_H - 12, img="key_prev_s.png", text="< PREV"))
    wg.append(dict(kind="key", param="Sample Next", x=1070, y=HDR_Y + 6, w=100, h=HDR_H - 12, img="key_next_s.png", text="NEXT >"))
    # the waveform and the line under it
    wg.append(dict(kind="wave", param="Wave 001", x=WAVE_X0, y=WAVE_Y0, colw=WAVE_COLW, h=WAVE_H, strip="wave_strip.png", defn="wavecol"))
    wg.append(dict(kind="lcd", param="Info", x=WAVE_X0, y=WV_Y + WV_H - 28, w=WAVE_COLW * WAVE_COLS, h=24, size=16, just="centred",
                   colour=LCD_TEXT))
    # transport
    bw, bh = 116, 78
    xs = [TR_X + 10, TR_X + TR_W - 10 - bw]
    ys = [WV_Y + BAND + 12, WV_Y + BAND + 12 + bh + 12]
    for (p, icon, t, kind), (x, y) in zip((("Play", "play", "PLAY", "switch"), ("Freeze", "freeze", "FREEZE", "switch"),
                                           ("Loop", "loop", "LOOP", "switch"), ("Rewind", "rewind", "REWIND", "key")),
                                          ((xs[0], ys[0]), (xs[1], ys[0]), (xs[0], ys[1]), (xs[1], ys[1]))):
        wg.append(dict(kind=kind, param=p, x=x, y=y, w=bw, h=bh, img="tr_%s" % icon, icon=icon, text=t))
    # the chain
    for k, (p, t) in enumerate(CHAIN):
        wg.append(dict(kind="switch", param=p, x=CHIP_X0 + k * (CHIP_W + CHIP_GAP), y=CH_Y + 30, w=CHIP_W, h=CHIP_H,
                       img="chip_%d" % k, text=t, csize=12))
    # STRETCH and RANGE
    for c, params in enumerate((("Stretch", "FFT Size", "Window", "Level"), ("Start", "End", "Playhead", "Direction"))):
        x0 = 10 + c * 636
        for x, p in zip(bank_x(x0, 624, 4, 140), params):
            wg.append(dict(kind="knob", param=p, cx=x, cy=MK_Y + BAND + 22 + MAIN_KNOB // 2, size=MAIN_KNOB, cw=140, label=p))
    return wg


def draw_main():
    im = panel()
    header(im, "")
    screen(im, 372, HDR_Y + 5, 578, HDR_H - 10, radius=4, bezel=4)
    # the waveform screen: the sample in phosphor green, a ruler under it, legends in the corners
    gx, gy, gw, gh = screen(im, WV_X, WV_Y, WV_W, WV_H)
    d = BlendDraw(im)
    mid = WAVE_Y0 + WAVE_H // 2
    x0, x1 = WAVE_X0, WAVE_X0 + WAVE_COLW * WAVE_COLS
    ry = WAVE_Y0 + WAVE_H + 3
    for k in range(41):
        x = x0 + k * (x1 - x0) / 40.0
        tall = 9 if k % 10 == 0 else (6 if k % 2 == 0 else 3)
        d.line([(x, ry), (x, ry + tall)], fill=rgba(PHOS_MID, 220 if k % 10 == 0 else 130), width=1)
        if k % 10 == 0:
            d.line([(x, WAVE_Y0 - 4), (x, WAVE_Y0 + WAVE_H)], fill=rgba(PHOS, 22), width=1)
            lab = "%d%%" % (k * 10 // 4)
            if k < 40:
                d.text((x + 4, ry + 7), lab, font=mono(10), fill=rgba(PHOS_MID), anchor="lm")
            else:
                d.text((x - 4, ry + 7), lab, font=mono(10), fill=rgba(PHOS_MID), anchor="rm")
    d.line([(x0, ry), (x1, ry)], fill=rgba(PHOS_MID, 150), width=1)
    d.line([(x0, mid), (x1, mid)], fill=rgba(PHOS, 34), width=1)
    glow_text(im, (x0, WV_Y + WV_H - 16), "WAVEFORM DISPLAY", mono(11), PHOS_MID, glow=70)
    d = BlendDraw(im)
    lx = x1 - 4
    d.text((lx, WV_Y + WV_H - 16), "OUT", font=mono(11), fill=rgba(PHOS_MID), anchor="rm")
    lx -= 30
    d.rectangle([lx - 8, WV_Y + WV_H - 21, lx, WV_Y + WV_H - 11], fill=rgba(PHOS_DIM))
    lx -= 16
    d.text((lx, WV_Y + WV_H - 16), "RANGE", font=mono(11), fill=rgba(PHOS_MID), anchor="rm")
    lx -= 46
    d.rectangle([lx - 8, WV_Y + WV_H - 21, lx, WV_Y + WV_H - 11], fill=rgba(PHOS))
    # transport
    card(im, TR_X, WV_Y, TR_W, WV_H, "TRANSPORT")
    # the chain
    card(im, 10, CH_Y, W - 20, CH_H)
    d = BlendDraw(im)
    split = CHIP_X0 + 6 * (CHIP_W + CHIP_GAP) - CHIP_GAP // 2
    tracked(d, ((CHIP_X0 + split) / 2, CH_Y + 15), "SHARED SPECTRUM  (ONCE FOR EVERY VOICE)", font(FONT_SEMI, 13), rgba(PRINT), track=2.2)
    tracked(d, ((split + W - CHIP_X0) / 2, CH_Y + 15), "PER VOICE", font(FONT_SEMI, 13), rgba(PRINT), track=2.2)
    for k in range(len(CHAIN) - 1):
        x = CHIP_X0 + (k + 1) * (CHIP_W + CHIP_GAP) - CHIP_GAP / 2
        y = CH_Y + 30 + CHIP_H / 2
        if k == 5:
            d.line([(x, CH_Y + 8), (x, CH_Y + CH_H - 8)], fill=rgba(RED, 200), width=2)
        else:
            d.line([(x - 5, y), (x + 3, y)], fill=rgba(PRINT, 170), width=2)
            d.line([(x, y - 4), (x + 4, y), (x, y + 4)], fill=rgba(PRINT, 170), width=2)
    # STRETCH and RANGE cards
    card(im, 10, MK_Y, 624, HT - 8 - MK_Y, "STRETCH", "how slow, how smeared")
    card(im, 646, MK_Y, 624, HT - 8 - MK_Y, "RANGE", "where it plays, how it crawls")
    d = BlendDraw(im)
    notes(d, 30, HT - 58, ["1x plays at the sample's own speed, 1000x makes a second last 17 minutes.",
                           "FFT: bigger is smoother and more smeared. WINDOW: the analysis window."], size=14)
    notes(d, 666, HT - 58, ["START and END set the range, bright on the waveform. PLAYHEAD: Free",
                            "always moves, Held only while notes sound, Retrig starts again at START."], size=14)
    return im


# --- SPECTRAL -----------------------------------------------------------------------------------------------------
SP_CARDS = [  # title, sub, params, card switches
    ("PITCH", "per voice", ("Pitch Shift", "Freq Shift", "Spread", "Binaural"),
     (("Pitch On", "PITCH"), ("Shift On", "SHIFT"), ("Spread On", "SPREAD"))),
    ("TONAL  &  DYNAMICS", "", ("Tonal/Noise", "T/N Bandwidth", "Compress", "Smooth"),
     (("Tonal On", "TONAL"), ("Compress On", "COMPRESS"))),
    ("HARMONICS", "", ("Harm Count", "Harm Base", "Harm Bandwidth", "Harm Gauss"), (("Harmonics On", "HARMONICS"),)),
    ("FILTER", "per voice", ("Low Cut", "High Cut", "Damp", "Stop Band"), (("Filter On", "FILTER"),)),
]
SP_LABELS = {"Pitch Shift": "Pitch", "Freq Shift": "Freq Shift", "Spread": "Spread", "Binaural": "Binaural",
             "Tonal/Noise": "Tonal / Noise", "T/N Bandwidth": "T/N Band", "Compress": "Compress", "Smooth": "Smooth",
             "Harm Count": "Count", "Harm Base": "Base", "Harm Bandwidth": "Bandwidth", "Harm Gauss": "Gauss",
             "Low Cut": "Low Cut", "High Cut": "High Cut", "Damp": "Damp", "Stop Band": "Stop Band"}
SP_NOTES = [
    ["PITCH moves every voice (cents fine); FREQ SHIFT adds Hz, so", "harmonics turn inharmonic. BINAURAL: left and right apart."],
    ["Right of centre keeps the tones, left keeps the noise. BAND is the", "width it compares against. SMOOTH slows the spectrum down."],
    ["Keeps only the first COUNT harmonics of BASE (Hz). BANDWIDTH:", "how wide each one is. GAUSS: soft bells, off: hard edges."],
    ["LOW / HIGH CUT shape the sound, DAMP darkens the top.", "STOP BAND cuts between LOW and HIGH instead of keeping it."],
]
SP_KNOB = 90   # (a frame over 90 x 90 x 4 bytes outgrows PNG's 32 KB match window: 10x the file)
SP_CW = 140
SP_TOG_W, SP_TOG_H = 108, 48


def sp_card_rect(i):
    return 10 + (i % 2) * 636, 60 + (i // 2) * 284, 624, 276


def spectral_widgets():
    wg = []
    for i, (_, _, params, sws) in enumerate(SP_CARDS):
        x0, y0, w, h = sp_card_rect(i)
        cy = y0 + BAND + 16 + SP_KNOB // 2
        for x, p in zip(bank_x(x0, w, 4, SP_CW), params):
            if p in BOOLS:
                wg.append(dict(kind="toggle", param=p, cx=x, cy=cy, w=SP_TOG_W, h=SP_TOG_H, cw=SP_CW, slot=SP_KNOB, label=SP_LABELS[p]))
            else:
                wg.append(dict(kind="knob", param=p, cx=x, cy=cy, size=SP_KNOB, cw=SP_CW, label=SP_LABELS[p]))
        sx = x0 + w - 10
        for p, t in reversed(sws):
            cwid = 112 if len(t) > 7 else 92
            sx -= cwid
            wg.append(dict(kind="switch", param=p, x=sx, y=y0 + 3, w=cwid, h=BAND - 6, img="chip_%s" % t.lower(), text=t, csize=12))
            sx -= 6
    return wg


def draw_spectral():
    im = panel()
    header(im, "SPECTRAL", "the processing stages")
    for i, (title, sub, _, _) in enumerate(SP_CARDS):
        x0, y0, w, h = sp_card_rect(i)
        card(im, x0, y0, w, h, title, sub)
        notes(BlendDraw(im), x0 + 22, y0 + h - 54, SP_NOTES[i], size=15, step=20)
    return im


# --- MIXERS -------------------------------------------------------------------------------------------------------
OCT_LABELS = ["-3", "-2", "-1", "0", "+1", "+1.5", "+2", "+3"]
MX_FADER_H = 290
MX_CW = 76


def oct_x():
    x0 = 10 + 36
    a = [x0 + 40 + 80 * k for k in range(4)]
    b = [x0 + 320 + 56 + 40 + 80 * k for k in range(4)]
    return a + b


RT_X0, RT_W = 772, 498
RT_KNOB = 72
RT_CW = 112


def mixers_widgets():
    wg = []
    for x, p, t in zip(oct_x(), OCT_NAMES, OCT_LABELS):
        wg.append(dict(kind="fader", param=p, cx=x, y=124, h=MX_FADER_H, cw=MX_CW, label=t))
    xs = bank_x(RT_X0, RT_W, 4, RT_CW)
    for k, x in enumerate(xs):
        wg.append(dict(kind="knob", param="Ratio %d" % (k + 1), cx=x, cy=60 + BAND + 24 + RT_KNOB // 2, size=RT_KNOB, cw=RT_CW,
                       label="Ratio %d" % (k + 1)))
        wg.append(dict(kind="fader", param="Ratio Level %d" % (k + 1), cx=x, y=290, h=200, cw=RT_CW - 8, label="Level %d" % (k + 1)))
    wg.append(dict(kind="switch", param="Octave On", x=10 + 750 - 10 - 112, y=63, w=112, h=BAND - 6, img="chip_octaves", text="OCTAVES",
                   csize=12))
    wg.append(dict(kind="switch", param="Ratio On", x=RT_X0 + RT_W - 10 - 112, y=63, w=112, h=BAND - 6, img="chip_ratios", text="RATIOS",
                   csize=12))
    return wg


def draw_mixers():
    im = panel()
    header(im, "MIXERS", "copies of the spectrum, moved and mixed")
    card(im, 10, 60, 750, HT - 68, "OCTAVE MIXER")
    card(im, RT_X0, 60, RT_W, HT - 68, "RATIO MIX")
    d = BlendDraw(im)
    xs = oct_x()
    tracked(d, ((xs[0] + xs[3]) / 2, 108), "DOWN", font(FONT_SEMI, 13), rgba(PRINT, 230), track=3)
    tracked(d, ((xs[4] + xs[7]) / 2, 108), "UP", font(FONT_SEMI, 13), rgba(PRINT, 230), track=3)
    d.line([((xs[3] + xs[4]) / 2, 120), ((xs[3] + xs[4]) / 2, 124 + MX_FADER_H)], fill=rgba(RED, 190), width=2)
    notes(d, 34, HT - 70, ["Each fader adds the spectrum moved by that many octaves (+1.5 is", "an octave and a fifth). 0 is the sample itself."],
          size=14)
    notes(d, RT_X0 + 22, HT - 70, ["Each LEVEL adds the spectrum moved by its RATIO", "(x1.5 = a fifth up, x0.5 = an octave down)."], size=14)
    return im


# --- FREE FILTER --------------------------------------------------------------------------------------------------
FF_LABELS = ["62 Hz", "125 Hz", "250 Hz", "500 Hz", "1 kHz", "2 kHz", "4 kHz", "8 kHz"]
FF_Y, FF_H = 112, 300
FF_CW = 92
SHAPES = ["FLAT", "DARK", "BRIGHT", "HOLLOW", "AIR"]


def ff_x():
    a = [190 + 50 + 100 * k for k in range(4)]
    b = [190 + 400 + 100 + 50 + 100 * k for k in range(4)]
    return a + b


def ff_level_y(db):
    t, b = fader_geom(FF_H)
    v = (db + 30.0) / 36.0
    return FF_Y + b - (b - t) * v


def freefilter_widgets():
    wg = []
    for x, p, t in zip(ff_x(), BAND_NAMES, FF_LABELS):
        wg.append(dict(kind="fader", param=p, cx=x, y=FF_Y, h=FF_H, cw=FF_CW, label=t))
    bw, gap = 136, 14
    x0 = (W - (5 * bw + 4 * gap)) // 2 + 40
    for k, t in enumerate(SHAPES):
        wg.append(dict(kind="radio", param="FF Shape", idx=k + 1, n=6, x=x0 + k * (bw + gap), y=528, w=bw, h=44, img="shape_%d" % k, text=t))
    wg.append(dict(kind="switch", param="Free Filter On", x=W - 20 - 130, y=63, w=130, h=BAND - 6, img="chip_freefilter", text="FREE FILTER",
                   csize=12))
    return wg


def draw_freefilter():
    im = panel()
    header(im, "FREE FILTER", "eight bands, per voice")
    card(im, 10, 60, W - 20, HT - 68, "FREE FILTER", "-30 .. +6 dB, an octave apart")
    d = BlendDraw(im)
    xs = ff_x()
    f = font(FONT_MED, 13)
    for db in (6, 0, -10, -20, -30):
        y = ff_level_y(db)
        d.line([(xs[0] - 52, y), (xs[-1] + 52, y)], fill=rgba(RED if db == 0 else PRINT, 170 if db == 0 else 40), width=2 if db == 0 else 1)
        d.text((xs[0] - 62, y), ("%+d dB" % db) if db else "0 dB", font=f, fill=rgba(PRINT, 220), anchor="rm")
        d.text((xs[-1] + 62, y), ("%+d dB" % db) if db else "0 dB", font=f, fill=rgba(PRINT, 220), anchor="lm")
    tracked(d, (250, 550), "SHAPE", font(FONT_SEMI, 16), rgba(PRINT), track=3)
    notes(d, 30, HT - 36, ["A shape writes its curve into the bands and switches the free filter on; then shape it further by hand."],
          size=14)
    return im


# --- PLAY ---------------------------------------------------------------------------------------------------------
PL_CARDS = [("ENVELOPE", ("Attack", "Release", "Velocity", "Voices")), ("KEYS", ("Root Key", "Bend Range", "Keytrack", "Mono")),
            ("OUTPUT", ("Width", "Glide", "Mod Depth", "Level"))]
PL_KNOB, PL_CW = 70, 150
PL_TOG_W, PL_TOG_H = 100, 42


def pl_card_rect(i):
    return 10, 60 + i * 188, 760, 180


def play_widgets():
    wg = []
    for i, (_, params) in enumerate(PL_CARDS):
        x0, y0, w, h = pl_card_rect(i)
        cy = y0 + BAND + 12 + PL_KNOB // 2
        for x, p in zip(bank_x(x0, w, 4, PL_CW), params):
            if p in BOOLS:
                wg.append(dict(kind="toggle", param=p, cx=x, cy=cy, w=PL_TOG_W, h=PL_TOG_H, cw=PL_CW, slot=PL_KNOB, label=p))
            else:
                wg.append(dict(kind="knob", param=p, cx=x, cy=cy, size=PL_KNOB, cw=PL_CW, label=p))
    return wg


def draw_play():
    im = panel()
    header(im, "PLAY", "the instrument")
    for i, (title, _) in enumerate(PL_CARDS):
        card(im, *pl_card_rect(i), title=title)
    # HOW TO STRAIN: an index page on the green screen, like a 1980s sampling computer's menu
    x0, w = 782, W - 10 - 782
    gx, gy, gw, gh = screen(im, x0, 60, w, HT - 68, radius=10, bezel=8)
    f, fb = mono(13), mono(13, True)
    lx = gx + 18
    glow_text(im, (lx, gy + 20), "INDEX  SAMPLE STRAIN", fb, PHOS)
    glow_text(im, (gx + gw - 18, gy + 20), "PAGE 5", f, PHOS_MID, anchor="rm")
    d = BlendDraw(im)
    d.line([(lx, gy + 33), (gx + gw - 18, gy + 33)], fill=rgba(PHOS_MID, 200), width=1)
    rows = [("KEYS", "each key plays the stretch at"), ("", "its pitch; ROOT KEY is the sample's own"),
            ("PLAY", "plays ROOT KEY with no key held,"), ("", "like a transport; keys play along"),
            ("VOICES", "up to 8; the oldest gives way"),
            ("FREEZE", "the playhead stops, the sound holds"),
            ("PLAYHEAD", "Free always moves, Held only while"), ("", "notes sound, Retrig restarts at START"),
            ("CC 64", "the sustain pedal holds notes"),
            ("MOD", "the mod wheel adds SPREAD (MOD DEPTH)"),
            ("FFT", "small = clear, big = smeared;"), ("", "a new size fades out and back in")]
    y = gy + 52
    for c, n in rows:
        if c:
            y += 8
            glow_text(im, (lx, y), (c + " ").ljust(10, "."), fb, PHOS, glow=80)
        BlendDraw(im).text((lx + 92, y), n, font=f, fill=rgba(PHOS_MID if not c else PHOS), anchor="lm")
        y += 21
    d = BlendDraw(im)
    yb = gy + gh - 52
    d.line([(lx, yb - 12), (gx + gw - 18, yb - 12)], fill=rgba(PHOS_MID, 160), width=1)
    glow_text(im, (lx, yb + 4), "USER NAME : GREASYCRATEZ", f, PHOS_MID, glow=70)
    glow_text(im, (lx, yb + 26), "COMMAND   :", fb, PHOS, glow=80)
    d = BlendDraw(im)
    cxp = lx + d.textlength("COMMAND   : ", font=fb)
    d.rectangle([cxp, yb + 19, cxp + 9, yb + 33], fill=rgba(PHOS))
    return im



# --- SAMPLE -------------------------------------------------------------------------------------------------------
LCD_X0, LCD_Y0, LCD_X1, LCD_Y1 = 26, 104, 784, 498
PATH_Y = 110
LINE_Y0, LINE_H = 150, 48
BR_BTN_Y = 528
BR_BTN_X = [130, 300, 470, 640]
SR_X0 = 812
SR_KNOB_Y, SR_KNOB, SR_CW = 488, 68, 86
SW_COLW, SW_H = 3, 70
SW_X0, SW_Y0 = SR_X0 + (W - 10 - SR_X0 - SW_COLW * WAVE_COLS) // 2, 166


def sample_widgets():
    wg = [dict(kind="lcd", param="Browse Path", x=LCD_X0 + 22, y=PATH_Y, w=LCD_X1 - LCD_X0 - 44, h=30, size=16, just="left", colour=LINE)]
    for k in range(7):
        y = LINE_Y0 + k * LINE_H
        wg.append(dict(kind="bline", param="Browse Line %d" % (k + 1), pick="Browse Pick %d" % (k + 1), x=LCD_X0 + 10, y=y + 3,
                       w=LCD_X1 - LCD_X0 - 20, h=LINE_H - 6, size=21 if k == 3 else 19))
    for x, p, t in zip(BR_BTN_X, ("Browse Back", "Browse Up", "Browse Down", "Browse Open"), ("BACK", "UP", "DOWN", "OPEN")):
        wg.append(dict(kind="key", param=p, x=x - 66, y=BR_BTN_Y + 4, w=132, h=46, img="key_%s.png" % t.lower(), text=t))
    wg.append(dict(kind="lcd", param="Sample", x=SR_X0 + 24, y=104, w=W - 34 - SR_X0 - 24, h=30, size=21, just="centred"))
    wg.append(dict(kind="lcd", param="Status", x=SR_X0 + 24, y=132, w=W - 34 - SR_X0 - 24, h=24, size=15, just="centred", colour=LINE))
    wg.append(dict(kind="wave", param="Wave 001", x=SW_X0, y=SW_Y0, colw=SW_COLW, h=SW_H, strip="wave_strip_s.png", defn="wavecol_s"))
    cx = (SR_X0 + W - 10) // 2
    wg.append(dict(kind="key", param="Sample Prev", x=cx - 116, y=254, w=108, h=40, img="key_prev.png", text="< PREV"))
    wg.append(dict(kind="key", param="Sample Next", x=cx + 8, y=254, w=108, h=40, img="key_next.png", text="NEXT >"))
    for x, p, t in zip([SR_X0 + 49 + 86 * k for k in range(4)] + [SR_X0 + 413], ("Bank", "Browse", "Start", "End", "Root Key"), ("Bank", "Browse", "Start", "End", "Root Key")):
        wg.append(dict(kind="knob", param=p, cx=x, cy=SR_KNOB_Y, size=SR_KNOB, cw=SR_CW, label=t))
    return wg


def draw_sample():
    im = panel()
    header(im, "SAMPLE", "any WAV on any drive")
    card(im, 10, 60, 790, HT - 68, "BROWSER")
    card(im, SR_X0, 60, W - 10 - SR_X0, HT - 68, "NOW PLAYING")
    screen(im, LCD_X0, LCD_Y0, LCD_X1 - LCD_X0, LCD_Y1 - LCD_Y0)
    d = BlendDraw(im)
    d.line([(LCD_X0 + 14, LINE_Y0 - 6), (LCD_X1 - 14, LINE_Y0 - 6)], fill=rgba(PHOS_MID, 150), width=1)
    yc = LINE_Y0 + 3 * LINE_H
    # the cursor line: an inverse-video bar, dimmed so the name on it still reads
    d.rectangle([LCD_X0 + 10, yc + 3, LCD_X1 - 10, yc + LINE_H - 3], fill=rgba(PHOS, 38), outline=rgba(PHOS, 210), width=1)
    d.rectangle([LCD_X0 + 16, yc + 10, LCD_X0 + 28, yc + LINE_H - 10], fill=rgba(PHOS))
    for k in range(6):
        if k not in (2, 3):
            y = LINE_Y0 + (k + 1) * LINE_H
            for xx in range(LCD_X0 + 40, LCD_X1 - 40, 6):
                d.point((xx, y), fill=rgba(PHOS_MID, 110))
    tracked(d, (405, HT - 26), "TOUCH A LINE TO OPEN THAT FOLDER OR LOAD THAT WAV  -  BACK GOES UP", font(FONT_MED, 13), rgba(PRINT, 210),
            track=1.4)
    screen(im, SR_X0 + 14, 98, W - 10 - SR_X0 - 28, 146)
    d = BlendDraw(im)
    d.line([(SW_X0, SW_Y0 + SW_H // 2), (SW_X0 + SW_COLW * WAVE_COLS, SW_Y0 + SW_H // 2)], fill=rgba(PHOS, 36), width=1)
    notes(d, SR_X0 + 22, 306, ["PLACES: Factory Samples, 'Strain Samples' and the",
                               "root of this plugin's drive, every USB / SD drive.",
                               "WAV only (AIFF / MP3 / FLAC are counted, not listed),",
                               "mono or stereo, up to 43 s (longer is cut).",
                               "A project keeps its sample's path and finds it",
                               "again on another drive with the same folders."], size=13, step=18)
    return im


# ------------------------------------------------------------------------------------------------------------------
# TUI
# ------------------------------------------------------------------------------------------------------------------
FONT_NAME = "Titillium Web"


def label(kind, colour, height, just="horizontallyCentred verticallyCentred", style="SemiBold", text=None, handle="Data"):
    pairs = [("version", 1),
             ("textStyle", obj(("version", 1),
                               ("font", obj(("version", 1), ("name", FONT_NAME), ("style", style), ("height", float(height)))),
                               ("colour", colour), ("justification", just), ("case", "Original"))),
             ("type", kind), ("handleName", handle)]
    if text is not None:
        pairs.append(("text", text))
    return Obj(pairs)


def focus_child(w, h, accent=(255, 255, 255)):
    return entry("focus", "Focus", obj(("version", 1), ("backgroundColour", "18ffffff"), ("outlineColour", argb(accent)),
                                       ("backgroundInset", 2.0), ("outlineThickness", 1.0)),
                 "0 0 %d %d" % (w, h), "No", "Show", "WhenFocussed")


def acts(overlay, qlink=True, double_click=True):
    a = []
    if qlink:
        a.append(action("Mouse Down", "Q-Link", "Data", ""))
    if double_click:
        a.append(action("Double Click", "Show Overlay", "Data", overlay))
    a.append(action("Enter Pressed", "Show Overlay", "Data", overlay))
    return a


def def_name(wd):
    k = wd["kind"]
    if k == "knob":
        return "knob_%d_%d_%s" % (wd["size"], wd["cw"], cap_of(wd))     # (the pill width follows cw)
    if k == "fader":
        return "fader_%d_%d" % (wd["h"], wd["cw"])
    if k == "toggle":
        return "toggle_%d_%d_%d_%d" % (wd["w"], wd["h"], wd["cw"], wd["slot"])
    return None


def cell_def(wd):
    """a knob, fader or toggle with its value under it (the name and the pill are printed in the background)"""
    x0, y0, w, h = cell_box(wd)
    k = wd["kind"]
    value_y = h - VAL_H
    if k == "knob":
        size = wd["size"]
        ctrl = entry("knob", "Knob", knob_filmstrip_data(knob_png(wd), 127), "%d 0 %d %d" % ((w - size) // 2, size, size),
                     "No", "Show", "Always")
        ov = "knob overlay"
    elif k == "fader":
        ctrl = entry("fader", "Knob", knob_filmstrip_data("fader_%d.png" % wd["h"], 101, drag="Vertical"),
                     "%d 0 %d %d" % ((w - FADER_W) // 2, FADER_W, wd["h"]), "No", "Show", "Always")
        ov = "knob overlay"
    else:
        ctrl = entry("toggle", "Button", button_data("toggle_on_%d.png" % wd["w"], "toggle_off_%d.png" % wd["w"], 1, 1),
                     "%d %d %d %d" % ((w - wd["w"]) // 2, (wd["slot"] - wd["h"]) // 2, wd["w"], wd["h"]), "No", "Show", "Always")
        ov = None
    children = [focus_child(w, h), ctrl,
                entry("value", "Label", label("Value", argb(PHOS), 20.0 if pill_w(wd) >= 90 else 18.0),
                      "%d %d %d %d" % ((w - pill_w(wd)) // 2, value_y, pill_w(wd), VAL_H),
                      "No", "Show", "Always")]
    return component_definition(acts(ov) if ov else [], children, "00000000")


def children_for(widgets):
    ch = []
    for i, wd in enumerate(widgets):
        p = wd["param"]
        remap = [("Data", H(p))]
        k = wd["kind"]
        nm = "%s %d" % (p, i)
        if k in ("knob", "fader", "toggle"):
            x, y, w, h = cell_box(wd)
            ch.append(entry(nm, def_name(wd), obj(("version", 1), ("handleName", "Data")), "%d %d %d %d" % (x, y, w, h),
                            "Yes" if k != "toggle" else "No", "Hide", "Always", remap=remap))
        elif k == "switch":
            ch.append(entry(nm, "Button", button_data(wd["img"] + "_on.png", wd["img"] + "_off.png", 1, 1),
                            "%d %d %d %d" % (wd["x"], wd["y"], wd["w"], wd["h"]), "No", "Hide", "Always", remap=remap))
        elif k == "radio":
            ch.append(entry(nm, "Button", button_data(wd["img"] + "_on.png", wd["img"] + "_off.png", wd["idx"], wd["n"]),
                            "%d %d %d %d" % (wd["x"], wd["y"], wd["w"], wd["h"]), "No", "Hide", "Always", remap=remap))
        elif k == "key":
            img = wd["img"] if wd["img"].endswith(".png") else wd["img"] + "_off.png"
            ch.append(entry(nm, "Button", button_data(img, img, 1, 1),
                            "%d %d %d %d" % (wd["x"], wd["y"], wd["w"], wd["h"]), "No", "Hide", "Always", remap=remap))
        elif k == "lcd":
            just = "horizontallyCentred verticallyCentred" if wd["just"] == "centred" else "left verticallyCentred"
            ch.append(entry(nm, "Label", label("Value", argb(wd.get("colour", LCD_TEXT)), float(wd["size"]), just),
                            "%d %d %d %d" % (wd["x"], wd["y"], wd["w"], wd["h"]), "No", "Show", "Always", remap=remap))
        elif k == "bline":
            ch.append(entry(nm, "Label", label("Value", argb(LCD_TEXT), float(wd["size"]), "left verticallyCentred"),
                            "%d %d %d %d" % (wd["x"] + 34, wd["y"], wd["w"] - 44, wd["h"]), "No", "Show", "Always", remap=remap))
            ch.append(entry(nm + " pick", "Button", button_data("pick.png", "pick.png", 1, 1),
                            "%d %d %d %d" % (wd["x"], wd["y"], wd["w"], wd["h"]), "No", "Hide", "Always", remap=[("Data", H(wd["pick"]))]))
        elif k == "wave":
            for c in range(WAVE_COLS):
                ch.append(entry("wave %03d" % (c + 1), wd["defn"], obj(("version", 1), ("handleName", "Data")),
                                "%d %d %d %d" % (wd["x"] + c * wd["colw"], wd["y"], wd["colw"], wd["h"]), "No", "Hide", "Always",
                                remap=[("Data", H("Wave %03d" % (c + 1)))]))
            # nothing under here is for touching: the shield swallows it, so no column is ever dragged
            x, y, w, h = cell_box(wd)
            ch.append(entry("wave shield", "touchShield", obj(("version", 1), ("handleName", "Data")),
                            "%d %d %d %d" % (x - 4, y - 4, w + 8, h + 8), "No", "Show", "Always"))
    return ch


def bounds_of(wd):
    return cell_box(wd)


def fit_qrect(widgets, margin=8):
    """the rectangle around these controls, the same gap on every side"""
    bs = [bounds_of(wd) for wd in widgets]
    x0 = min(b[0] for b in bs) - margin
    y0 = min(b[1] for b in bs) - margin
    x1 = max(b[0] + b[2] for b in bs) + margin
    y1 = max(b[1] + b[3] for b in bs) + margin
    return "%d %d %d %d" % (x0, y0, x1 - x0, y1 - y0)


# The pages: name, F-key, background, widgets, Q-Link banks (rows of four, top-down)
def bank_rects(widgets, banks):
    return [fit_qrect([wd for wd in widgets if wd["param"] in b and wd["kind"] in ("knob", "fader", "toggle")]) for b in banks]


BANKS = {
    "MAIN": [["Stretch", "FFT Size", "Window", "Level"], ["Start", "End", "Playhead", "Direction"]],
    "SPECTRAL": [list(c[2]) for c in SP_CARDS],
    "MIXERS": [OCT_NAMES[:4], OCT_NAMES[4:], ["Ratio %d" % k for k in range(1, 5)], ["Ratio Level %d" % k for k in range(1, 5)]],
    "FREE FILTER": [BAND_NAMES[:4], BAND_NAMES[4:]],
    "PLAY": [list(c[1]) for c in PL_CARDS],
    "SAMPLE": [["Bank", "Browse", "Start", "End"], ["Root Key"]],
}


def tab_specs():
    pages = [("MAIN", "bg_main.png", main_widgets()), ("SPECTRAL", "bg_spectral.png", spectral_widgets()),
             ("MIXERS", "bg_mixers.png", mixers_widgets()), ("FREE FILTER", "bg_freefilter.png", freefilter_widgets()),
             ("PLAY", "bg_play.png", play_widgets()), ("SAMPLE", "bg_sample.png", sample_widgets())]
    return [(name, fk, bg, wg, bank_rects(wg, BANKS[name])) for fk, (name, bg, wg) in enumerate(pages)]


def build_tui(cell_defs):
    defs = list(cell_defs.items())
    bgc = "ff131314"
    defs.append(("knob overlay", overlay_component("KnobOverlay", knob_overlay_data(False), bgc)))
    for name, strip, colw, h in (("wavecol", "wave_strip.png", WAVE_COLW, WAVE_H), ("wavecol_s", "wave_strip_s.png", SW_COLW, SW_H)):
        defs.append((name, component_definition([], [entry("strip", "Knob", knob_filmstrip_data(strip, 3 * WAVE_LEVELS),
                                                            "0 0 %d %d" % (colw, h), "No", "Show", "Always")], "00000000")))
    defs.append(("touchShield", component_definition([], [], "00000000")))
    tabs = []
    for name, fk, bg, widgets, rects in tab_specs():
        tabs.append(obj(("version", 1), ("tabName", name), ("fnKeyIndex", fk), ("fnKeySubIndex", 0),
                        ("componentDefinition", component_definition([], children_for(widgets), bgc, bg_image=bg)),
                        ("qlinkBoundsData", rects)))
    replacements = []
    for n, ch in CHOICES.items():
        replacements.append(obj(("key", H(n)), ("value", list(ch))))
    for n in BOOLS:
        replacements.append(obj(("key", H(n)), ("value", ["Off", "On"])))
    page = obj(("version", 1),
               ("componentDefinitions", obj(("version", 2), ("importFiles", []),
                                            ("localComponentDefinitions", [obj(("key", k), ("value", v)) for k, v in defs]))),
               ("replacementStrings", replacements),
               ("info", obj(("version", 1), ("type", "CompleteDescription"))),
               ("tabs", tabs))
    return obj(("pageData", page))


def qmap_rows(rows):
    m = {}
    for r, params in enumerate(rows):
        for c, p in enumerate(params):
            m[13 + c - 4 * r] = P[p]
    return Obj(("Q-Link %d" % q, m.get(q, -1)) for q in range(1, 17))


def build_qlinks():
    entries = []
    for t, (name, _, _, _, _) in enumerate(tab_specs()):
        entries.append(obj(("Tab", t + 1), ("SubTab", 1), ("Bank Direction", "RowTopDown"), ("Q-Links", qmap_rows(BANKS[name]))))
    prog = qmap_rows([["Stretch", "FFT Size", "Start", "End"], ["Pitch Shift", "Spread", "Tonal/Noise", "Binaural"],
                      ["Octave -1", "Octave +1", "Freq Shift", "Compress"], ["Attack", "Release", "High Cut", "Level"]])
    return obj(("version", 4), ("info", obj(("version", 1), ("type", "CompleteDescription"))),
               ("Screen Mode Q-Links", obj(("version", 4), ("map", entries))),
               ("Program Mode Q-Links", prog))


# ------------------------------------------------------------------------------------------------------------------
# Previews: defaults from build/params.json, a few demo values, the factory sample's waveform
# ------------------------------------------------------------------------------------------------------------------
DEMO = {"Stretch": (0.42, "18x"), "Spread": (0.25, "25%"), "Octave +1": (0.55, "55%"), "Octave -1": (0.35, "35%"),
        "Start": (0.12, "12.0%"), "End": (0.74, "74.0%"), "Play": (1, ""), "Loop": (1, ""), "Tonal/Noise": (0.68, "Tonal 36%"),
        "Compress": (0.3, "30%"), "Ratio Level 2": (0.6, "60%"), "Harm Gauss": (1, "On"), "Band 4k": (0.72, "-4.0 dB"),
        "Band 8k": (0.6, "-8.4 dB"), "Band 62": (0.78, "-2.0 dB"), "Browse": (0.57, "5 / 8"),
        "Sample": (0, "Dusty Chords"), "Status": (0, "Stereo, 5.6 s"),
        "Info": (0, "Range 3.5 s  ->  plays 1:02 at 18x"),
        "Browse Path": (0, "..GreasyCratez - VST - Strain/Content/Samples"),
        "Browse Line 1": (0, "Bowed Steel"), "Browse Line 2": (0, "Breath"), "Browse Line 3": (0, "Crate Break"),
        "Browse Line 4": (0, "Dusty Chords"), "Browse Line 5": (0, "Felt Piano"), "Browse Line 6": (0, "Glass Choir"),
        "Browse Line 7": (0, "Music Box")}


def demo_waveform():
    path = os.path.join(PROJ, "Content", "Samples", "Dusty Chords.wav")
    try:
        w = wavemod.open(path, "rb")
        n, ch, sw = w.getnframes(), w.getnchannels(), w.getsampwidth()
        raw = w.readframes(n)
        w.close()
        if sw != 2:
            raise ValueError
        vals = struct.unpack("<%dh" % (len(raw) // 2), raw)
        mono = [abs(vals[i]) / 32768.0 for i in range(0, len(vals), ch)]
    except Exception:
        mono = [abs(math.sin(i * 0.01)) * math.sin(math.pi * i / 6000) for i in range(6000)]
    n = len(mono)
    peaks = [max(mono[c * n // WAVE_COLS:(c + 1) * n // WAVE_COLS] or [0]) for c in range(WAVE_COLS)]
    mx = max(peaks) or 1.0
    a, b = DEMO["Start"][0], DEMO["End"][0]
    ca, cb = int(a * WAVE_COLS), int(b * WAVE_COLS)
    out = []
    for c, pk in enumerate(peaks):
        lv = int((pk / mx) ** 0.6 * (WAVE_LEVELS - 1) + 0.5)
        mid = (c + 0.5) / WAVE_COLS
        shade = 0 if a <= mid < b else 1
        if c in (ca, cb):
            shade = 2
        out.append(lv + shade * WAVE_LEVELS)
    return out


def frame(img, k, frames):
    hh = img.height // frames
    return img.crop((0, k * hh, img.width, (k + 1) * hh))


def render_preview(bg, widgets, assets, info, qrects):
    im = bg.copy()
    d = BlendDraw(im)
    vf = font(FONT_SEMI, 17)

    def norm(p):
        return DEMO[p][0] if p in DEMO else info[p]["default"]

    def text(p):
        return DEMO[p][1] if p in DEMO else info[p]["display"]

    wavecols = demo_waveform()
    for wd in widgets:
        p, k = wd["param"], wd["kind"]
        if k in ("knob", "fader", "toggle"):
            x0, y0, w, h = control_box(wd)
            if k == "knob":
                im.alpha_composite(frame(assets[knob_png(wd)], int(round(norm(p) * 126)), 127), (x0, y0))
            elif k == "fader":
                im.alpha_composite(frame(assets["fader_%d.png" % wd["h"]], int(round(norm(p) * 100)), 101), (x0, y0))
            else:
                im.alpha_composite(assets["toggle_%s_%d.png" % ("on" if norm(p) >= 0.5 else "off", wd["w"])], (x0, wd["cy"] - wd["h"] // 2))
            px, py = pill_xy(wd)
            tracked(d, (px + pill_w(wd) / 2, py + VAL_H / 2), text(p) if k != "toggle" else ("On" if norm(p) >= 0.5 else "Off"), vf, rgba(PHOS), track=0.5)
        elif k == "switch":
            im.alpha_composite(assets[wd["img"] + ("_on.png" if norm(p) >= 0.5 else "_off.png")], (wd["x"], wd["y"]))
        elif k == "radio":
            on = int(round(norm(p) * (wd["n"] - 1))) == wd["idx"]
            im.alpha_composite(assets[wd["img"] + ("_on.png" if on else "_off.png")], (wd["x"], wd["y"]))
        elif k == "key":
            img = wd["img"] if wd["img"].endswith(".png") else wd["img"] + "_off.png"
            im.alpha_composite(assets[img], (wd["x"], wd["y"]))
        elif k == "wave":
            strip = assets[wd["strip"]]
            for c, v in enumerate(wavecols):
                im.alpha_composite(frame(strip, v, 3 * WAVE_LEVELS), (wd["x"] + c * wd["colw"], wd["y"]))
        elif k in ("lcd", "bline"):
            txt = text(p) if p in DEMO else ""
            f = font(FONT_SEMI, int(wd["size"] * 0.95))
            col = rgba(wd.get("colour", LCD_TEXT))
            if k == "bline":
                d.text((wd["x"] + 34, wd["y"] + wd["h"] / 2), txt, font=f, fill=col, anchor="lm")
            elif wd["just"] == "centred":
                d.text((wd["x"] + wd["w"] / 2, wd["y"] + wd["h"] / 2), txt, font=f, fill=col, anchor="mm")
            else:
                while txt and d.textlength(txt, font=f) > wd["w"]:
                    txt = ".." + txt[3:]
                d.text((wd["x"], wd["y"] + wd["h"] / 2), txt, font=f, fill=col, anchor="lm")
    for qi, qr in enumerate(qrects):
        x, y, w, h = map(int, qr.split())
        d.rounded_rectangle([x, y, x + w, y + h], radius=10, outline=(255, 162, 26, 255 if qi == 0 else 110), width=3 if qi == 0 else 2)
    return im


# ------------------------------------------------------------------------------------------------------------------
def check_params(params_json):
    with open(params_json, encoding="utf-8") as f:
        params = json.load(f)["params"]
    names = [p["name"] for p in params]
    if names != PARAMS:
        for i, (a, b) in enumerate(zip(names, PARAMS)):
            if a != b:
                sys.exit('make_skin: parameter %d is "%s", the skin expects "%s"' % (i, a, b))
        sys.exit("make_skin: the plugin has %d parameters, the skin expects %d" % (len(names), len(PARAMS)))
    for p in params:
        if p["name"] in CHOICES and len(p.get("choices") or []) != len(CHOICES[p["name"]]):
            sys.exit("make_skin: %s has %d choices, the skin expects %d" % (p["name"], len(p["choices"]), len(CHOICES[p["name"]])))
    return {p["name"]: p for p in params}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("params")
    ap.add_argument("out")
    ap.add_argument("--preview")
    ap.add_argument("--screenshot", help="also write the MAIN page as a 1280 x 640 catalog screenshot (needs --preview)")
    a = ap.parse_args()
    info = check_params(a.params)
    if os.path.isdir(a.out):
        shutil.rmtree(a.out)
    os.makedirs(a.out)
    assets = {}

    def save(name, im):
        if name in assets:
            return
        assets[name] = im
        im.save(os.path.join(a.out, name), optimize=True)

    specs = tab_specs()
    allw = [wd for s in specs for wd in s[3]]
    for wd in allw:
        k = wd["kind"]
        if k == "knob":
            if knob_png(wd) not in assets:
                save(knob_png(wd), knob_strip(wd["size"], cap_of(wd)))
        elif k == "fader":
            if "fader_%d.png" % wd["h"] not in assets:
                save("fader_%d.png" % wd["h"], fader_strip(wd["h"]))
        elif k == "toggle":
            save("toggle_on_%d.png" % wd["w"], toggle(True, wd["w"], wd["h"]))
            save("toggle_off_%d.png" % wd["w"], toggle(False, wd["w"], wd["h"]))
        elif k in ("switch", "key") and "icon" in wd:
            for on in (0, 1):
                save(wd["img"] + ("_on.png" if on else "_off.png"), transport_button(wd["icon"], wd["text"], on, wd["w"], wd["h"]))
        elif k == "switch":
            for on in (0, 1):
                save(wd["img"] + ("_on.png" if on else "_off.png"), chip(wd["text"], on, wd["w"], wd["h"], wd.get("csize", 13), seed=sum(map(ord, wd["text"]))))
        elif k == "radio":
            for on in (0, 1):
                save(wd["img"] + ("_on.png" if on else "_off.png"), radio(wd["text"], on, wd["w"], wd["h"]))
        elif k == "key":
            save(wd["img"], pill_key(wd["text"], wd["w"], wd["h"], 16 if wd["h"] < 40 else None))
        elif k == "wave":
            save(wd["strip"], wave_strip(wd["colw"], wd["h"]))
    save("pick.png", Image.new("RGBA", (8, 8), (255, 255, 255, 1)))      # an invisible touch area over each browser line
    pills = {}
    for wd in allw:
        if wd["kind"] in ("knob", "fader", "toggle") and pill_w(wd) not in pills:
            pw = pill_w(wd)
            pills[pw] = value_pill(pw)

    drawers = {"bg_main.png": draw_main, "bg_spectral.png": draw_spectral, "bg_mixers.png": draw_mixers,
               "bg_freefilter.png": draw_freefilter, "bg_play.png": draw_play, "bg_sample.png": draw_sample}
    bgs = {}
    for name, _, bg, widgets, _ in specs:
        im = drawers[bg]()
        d = BlendDraw(im)
        # value pills and printed names (an Image widget under a value label was not drawn on the MPC)
        for wd in widgets:
            if wd["kind"] in ("knob", "fader", "toggle"):
                im.alpha_composite(pills[pill_w(wd)], pill_xy(wd))
                name_under(d, wd, wd.get("label", wd["param"]))
        bgs[bg] = im
        im.convert("RGB").save(os.path.join(a.out, bg), optimize=True)

    cell_defs = {}
    for wd in allw:
        n = def_name(wd)
        if n and n not in cell_defs:
            cell_defs[n] = cell_def(wd)
    with open(os.path.join(a.out, "TUI.json"), "w", encoding="utf-8", newline="\n") as f:
        f.write(dump_json(build_tui(cell_defs)) + "\n")
    with open(os.path.join(a.out, "Q-Links.json"), "w", encoding="utf-8", newline="\n") as f:
        f.write(dump_json(build_qlinks()) + "\n")

    if a.preview:
        os.makedirs(a.preview, exist_ok=True)
        for old in os.listdir(a.preview):
            if old.startswith("Strain - ") and old.endswith(".png"):
                os.remove(os.path.join(a.preview, old))
        for name, _, bg, wg, rects in specs:
            im = render_preview(bgs[bg], wg, assets, info, rects).convert("RGB")
            im.save(os.path.join(a.preview, "Strain - %s.png" % name))
            if name == "MAIN" and a.screenshot:
                # the catalog card: 1280 x 640, the 1280 x 628 tab centred, the panel's own colours above and below
                shot = Image.new("RGB", (W, 640), BG_BOT)
                shot.paste(Image.new("RGB", (W, (640 - HT) // 2), BG_TOP), (0, 0))
                shot.paste(im, (0, (640 - HT) // 2))
                os.makedirs(os.path.dirname(a.screenshot), exist_ok=True)
                shot.save(a.screenshot, optimize=True)
    total = sum(os.path.getsize(os.path.join(a.out, n)) for n in os.listdir(a.out))
    print("make_skin: %d files, %.1f KB" % (len(os.listdir(a.out)), total / 1024))


if __name__ == "__main__":
    main()
