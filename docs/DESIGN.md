# Strain: engineering notes

## The algorithm

Paulstretch, as Paul Nasca described it, with a PaulXStretch-style set of stages:

1. **Read one window.** Take N samples of the sample at the playhead and weight them with the chosen window (Hann,
   Hamming, Blackman, Blackman-Harris, or Paulstretch's own (1 − x²)^1.25). The tables are built once at 64K and read
   with a stride for smaller sizes. Strain packs left and right into one complex FFT.
2. **Keep the magnitudes only,** scaled by sqrt(N / Σ wa²) for the window in use (so a change of window type needs no
   restart). The shared stages run here, in this order, each with its own switch:
   * SMOOTH (each frame moves only part of the way from the last)
   * HARMONICS: a comb on the first COUNT harmonics of BASE, Gaussian or hard-edged
   * TONAL / NOISE, against a local mean whose band is T/N BANDWIDTH (1/12 to 1 octave each way)
   * OCTAVE MIXER + RATIO MIX: one weighted sum of moved copies, levelled by sqrt(Σ w²)
   * SPREAD (the power average of a band, up to 2 octaves each way)
   * COMPRESS
3. **Resynthesise each voice.** Shift the bins for the key's pitch (KEYTRACK), PITCH SHIFT and bend, add FREQ SHIFT,
   split left and right by BINAURAL, apply FILTER (low / high cut with 48 dB / octave shoulders, DAMP, STOP BAND) times
   FREE FILTER, give every bin a random phase (WIDTH sets the right channel's phase against the left's), then inverse
   FFT.
4. **Overlap-add at 50 %** with a sine window. Frames have random phases, so they add in power, and
   sin² + cos² = 1 keeps the level steady.
5. **Advance the playhead** by H · (sample rate / host rate) / STRETCH per hop, where H = N/2, between START and END.

## Scheduling: no CPU spikes

A 64K FFT is far too much work for one audio block on an MPC. So every piece of work is a **job** with a start
time and a deadline on the sample clock. Its steps are spread evenly between those two times. Each step is at most
4096 elements: gather, bit-reverse, one slice of one butterfly stage, one slice of magnitudes, one slice of a
spectral stage. The stages that need the whole spectrum (tonal / noise and spread need a running sum, the mixers read
every bin) are split into a whole-spectrum prefix step and slice steps. During hop k:

* the shared analysis builds the spectrum S[k+2], due at the next boundary;
* each voice builds frame k+1 from S[k+1], also due at the next boundary. The voices start at staggered times, so
  their first steps never share a block;
* three spectrum slots rotate (k, k+1, k+2), and each voice has three frame buffers (previous, current, next).

A frame's spectral settings are taken once, when its magnitudes begin, so a knob that moves halfway through a frame
never mixes two settings in one pass. The per-voice filter mask is rebuilt a slice at a time, as voices reach each
slice, only when a filter setting changes. It uses no per-bin transcendental functions (the free filter interpolates
between eight precomputed band gains).

**A new note** (case A): if the hop has time left, the voice builds frame k from S[k] within N/8 samples (at least
256 and at most 8192). It sounds from then on. Notes that start together are staggered by half of that span each.
Otherwise (case B) the voice builds frame k+1 and sounds from the next boundary. If even that is too short, it
waits for the boundary.

**A restart** happens at load, on an FFT size change, on REWIND and on a Retrig phrase. It fades out over 12 ms if
anything is sounding. Then it rebuilds S[k] and S[k+1] as two N/8-sample jobs while the hop clock waits, and starts
the voices again. The result is a short silence instead of a spike.

The DSP test also checks STRETCH: a staircase of eight tones, 0.5 s each, rendered at 1x and 4x; the steps must
come 4x further apart (measured: 4.01). The factory samples that move in time (Dusty Chords, Crate Break, Arp Run)
exist because a single held note sounds almost the same at any stretch.

**Defaults (0.3.3).** With 0.3.2's defaults (8x, 16K, 250 ms attack, Held) a drum break came out as a pad: its
envelope matched the source at -0.11, so a user heard "the factory sound" and no stretch. The defaults are now a
sample player (1x, 2K, 5 ms / 300 ms, Retrig): the break's hits survive (0.87 at 1x, 0.85 at 2x, a DSP test checks
> 0.7). The factory programs except Init are built from the old values, so they still sound as they did.

The DSP test (`tests/dsp_test.cpp`) checks every window size with eight voices, every stage on, random block sizes
from 32 to 512 frames, and a rewind in the middle. It reports the worst single block next to the average. It also
checks each stage does what it says and that its switch takes it out.

## Threads

| Thread | Does | Never |
|---|---|---|
| Audio | parameters → engine, MIDI split at event offsets, PLAY, takes a new sample (atomic pointer swap), REWIND | allocates, locks, reads files, calls the host |
| Worker (~30 ms) | reads WAVs, lists folders, browser keys, PREV / NEXT, free filter shapes, waveform columns, frees retired samples, tells the host a display changed | calls the host within 2 s of opening or loading a project |
| UI | `formatValue` (texts under a mutex shared only with the worker), state | |

**Sample hand-over.** The worker places a new sample in `pending_`. The audio thread exchanges it for its current
one and puts the old one in `retired_`, and the worker deletes it. If the analysis is in the middle of reading the
old sample when this happens, it starts that read again on the new one. Before handing a sample over, the worker
keeps a 1200-point peak summary of it for the waveform.

**Keys** (REWIND, PREV, NEXT, BACK, UP, DOWN, OPEN and the seven line picks) flip their parameter on every touch, and
every flip is one press. Nothing is reset, so no host call is needed.
FF SHAPE is a choice: the worker writes the shape into the eight bands, then sets it back to "-" and tells the host,
but only after a user action.

**The waveform** is 120 display parameters: each column's value is a level plus a state (inside
the range, outside it, START / END). The worker recomputes them when START, END or the sample change, and sends
at most 32 changes per tick. A touch shield over the columns keeps them from being dragged. There is no moving
playhead: that would mean notifying the host continuously from a background thread.

## The panel

`tools/make_skin.py` draws every page from one layout table per page, so TUI.json and the previews share the same
geometry. Since the 90's sampler reskin (2026-12-14) it is drawn as a rack sampler: a black faceplate with white
silkscreen and white legend labels, coloured knob caps on knurled skirts (orange, green, cream by bank: `CAP_OF`),
rubber keys with red LEDs (a lit key also turns red), a red seven-segment page number, and every display a green
phosphor screen (`screen()`: bezel, glass, scanlines). The layout and every display are the same as the 0.3 skin.
Translucent ink is drawn through `BlendDraw`, which composites a layer: PIL's own draw on an RGBA image replaces
pixels instead of blending, so a faint line comes out solid once flattened.

Every page has its Q-Link banks in rows of four (`"Bank Direction": "RowTopDown"`): row r, left to right, is
Q-Links 13-4r .. 16-4r. Each row is one set of controls (knobs and faders first, then switches). The Q-Link frame of
each row is fitted around its controls with the same gap on every side.

Choices are knobs (Q-Link friendly, double-tap to type), never the MPC's menu overlay, which shows empty rows for
third-party plugins. Value pills and printed names are baked into the backgrounds. Knob film strips are kept at
90 px or less: a larger frame outgrows PNG's 32 KB match window and the file grows tenfold.

## Identity (permanent once released)

The `uid` is `Strn` and the library is `strain`. The parameter ids and their order are in `src/strain_params.h`,
mirrored in `tools/make_skin.py`, which checks itself against `build/params.json`. Append new parameters at the end.
Parameter 0 is Level, which the MPC nudges on every load. The extra state (the sample path) starts with the magic
`STR1`.
