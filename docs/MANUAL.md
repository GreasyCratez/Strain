# Strain manual

Strain is a time-stretch sample instrument for standalone MPCs. It reads a WAV file and plays it very slowly as a
smooth, smeared sound. You play the result from the pads or a keyboard.

This manual applies to Strain 0.3.3.

## 1. How Strain works

Strain uses the Paulstretch method:

1. Strain takes a window of the sample at the playhead (1K to 64K samples).
2. It keeps the level of each frequency and discards the phase.
3. It gives each frequency a random phase and adds the windows together, with 50 % overlap.
4. The playhead moves through the sample at 1/STRETCH of the normal speed.

The shared stages change the spectrum once for all voices. The per-voice stages change it in each voice:

```
sample -> window -> SMOOTH -> HARMONICS -> TONAL/NOISE -> OCTAVES + RATIOS -> SPREAD -> COMPRESS   (shared)
       -> PITCH, FREQ SHIFT, BINAURAL -> FILTER x FREE FILTER -> random phase -> overlap-add -> envelope (per voice)
       -> LEVEL -> soft limiter
```

Each stage has an on/off switch. A stage at its neutral setting has no effect and uses no CPU.

## 2. Q-Links

Each page has its Q-Link banks in horizontal rows. Each row is one bank of four controls, read left to right. Touch
a control to select its bank. The orange frame shows the selected bank.

* Double-tap a knob or fader to type a value.
* Touch a switch to turn it on or off.

The Q-Link tables for every page are in the [README](../README.md#pages-and-q-links).

## 3. MAIN page

The top bar shows the sample name, its format and length, and PREV / NEXT. The waveform shows the play range in
bright colour, with red lines at START and END. The line under the waveform shows the length of the range and its
play time at the current STRETCH.

### STRETCH (bank 1)

| Control | Range | Default | Function |
|---|---|---|---|
| Stretch | 1x to 1000x | 1x | Sets how much slower than the sample the playhead moves. At 1000x, 1 s of sample lasts about 17 min. |
| FFT Size | 1K, 2K, 4K, 8K, 16K, 32K, 64K | 2K | Sets the window size. A small window is clear: drums keep their hits. A big window (8K and up) is smooth and smeared: any sound, a drum break too, turns into a pad. |
| Window | Hann, Hamming, Blackman, B-Harris, Paul | Hann | Sets the analysis window shape. Paul is the Paulstretch window. |
| Level | 0 to 100 %, shown in dB | 60 % (-2.9 dB) | Sets the output level. 71 % is 0 dB, 100 % is +6 dB. |

### RANGE (bank 2)

| Control | Range | Default | Function |
|---|---|---|---|
| Start | 0 to 100 % | 0 % | Sets the start of the play range, as a percentage of the sample. |
| End | 0 to 100 % | 100 % | Sets the end of the play range. |
| Playhead | Free, Held, Retrig | Retrig | Free: the playhead always moves. Held: it moves only while notes sound. Retrig: as Held, and the first note after silence starts again at START. |
| Direction | Fwd, Ping, Rev | Fwd | Fwd: forward. Ping: forward, then backward. Rev: backward. |

### Stage switches

A row of switches turns each stage on and off. Left of the red line are the shared stages: HARMONICS, TONAL/NOISE,
OCTAVES, RATIOS, SPREAD, COMPRESS. Right of the red line are the per-voice stages: PITCH, FREQ SHIFT, FILTER,
FREE FILTER.

### TRANSPORT

| Control | Function |
|---|---|
| PLAY | Plays ROOT KEY on its own voice, with no key held. Touch it again to stop. All-notes-off does not stop it. |
| FREEZE | Stops the playhead. The sound holds still. |
| LOOP | On: the playhead goes back to START at END. Off: the playhead stops at END and the sound ends. |
| REWIND | Moves the playhead back to START. |

## 4. SPECTRAL page

### PITCH (bank 1, per voice)

| Control | Range | Default | Function |
|---|---|---|---|
| Pitch Shift | -24 to +24 st | 0 st | Moves every voice up or down, in semitones and cents. Switch: PITCH. |
| Freq Shift | -1000 to +1000 Hz | 0 Hz | Adds a fixed number of Hz to every partial. Harmonic sounds become inharmonic. Switch: SHIFT. |
| Spread | 0 to 100 % | 0 % | Averages each frequency over a band, up to 2 octaves each way. Tones become a choir, then noise. Switch: SPREAD (a shared stage). |
| Binaural | Off to 10 Hz | Off | Moves the left channel up and the right channel down by half of this value. The result is a slow beat between the ears. |

### TONAL & DYNAMICS (bank 2, shared)

| Control | Range | Default | Function |
|---|---|---|---|
| Tonal/Noise | Noise 100 % to Tonal 100 % | Both | Right of centre keeps the tones. Left of centre keeps the noise. Switch: TONAL. |
| T/N Bandwidth | 0.08 to 1 oct | 0.29 oct | Sets the width of the band that each frequency is compared to. |
| Compress | 0 to 100 % | 0 % | Pulls the level of each frame towards the average level. Quiet parts come up, loud parts go down. Switch: COMPRESS. |
| Smooth | 0 to 100 % | 0 % | Slows down changes in the spectrum. Each frame moves only part of the way from the last frame. |

### HARMONICS (bank 3, shared)

| Control | Range | Default | Function |
|---|---|---|---|
| Count | 1 to 100 | 12 | Keeps only the first COUNT harmonics of BASE. Switch: HARMONICS. |
| Base | 20 to 2000 Hz | 261.6 Hz (C3) | Sets the fundamental of the harmonics. The display also shows the note name. |
| Bandwidth | 1 to 400 ct | 25 ct | Sets the width of each harmonic. |
| Gauss | Off, On | On | On: each harmonic has a soft bell shape. Off: hard edges. |

### FILTER (bank 4, per voice)

| Control | Range | Default | Function |
|---|---|---|---|
| Low Cut | Off (20 Hz) to 2000 Hz | Off | Removes the spectrum below this frequency (48 dB/octave). Switch: FILTER. |
| High Cut | 500 Hz to Off (20 kHz) | Off | Removes the spectrum above this frequency (48 dB/octave). |
| Damp | 0 to 100 % | 0 % | Makes the top of the spectrum darker. |
| Stop Band | Off, On | Off | On: removes the band between LOW CUT and HIGH CUT, and keeps the rest. |

## 5. MIXERS page (shared)

Each mixer adds copies of the spectrum, moved in pitch. Strain adjusts the sum, so more copies do not make the sound
louder. The two mixers make one sum. They work before SPREAD and COMPRESS.

### OCTAVE MIXER (banks 1 and 2, faders)

| Control | Range | Default | Function |
|---|---|---|---|
| -3, -2, -1 | 0 to 100 % | 0 % | Adds a copy 3, 2 or 1 octaves down. |
| 0 | 0 to 100 % | 100 % | The sample at its own pitch. |
| +1, +1.5, +2, +3 | 0 to 100 % | 0 % | Adds a copy 1, 1.5 (an octave and a fifth), 2 or 3 octaves up. |

The OCTAVES switch turns the octave mixer on and off (default: on).

### RATIO MIX (bank 3: ratio knobs, bank 4: level faders)

| Control | Range | Default | Function |
|---|---|---|---|
| Ratio 1 to 4 | x0.125 to x8 | x0.5, x1.5, x2, x3 | Sets the frequency ratio of each copy. x1.5 is a fifth up. x0.5 is an octave down. |
| Level 1 to 4 | 0 to 100 % | 0 % | Sets the level of each copy. |

The RATIOS switch turns the ratio mix on and off (default: off).

## 6. FREE FILTER page (per voice)

Eight band faders, an octave apart: 62 Hz, 125 Hz, 250 Hz, 500 Hz, 1 kHz, 2 kHz, 4 kHz and 8 kHz. Bank 1 is the
four low bands, bank 2 the four high bands. The shape buttons are under the faders.

| Control | Range | Default | Function |
|---|---|---|---|
| 62 Hz to 8 kHz | -30 to +6 dB | 0 dB | Sets the gain of each band. Strain interpolates between the bands. |
| FREE FILTER (switch) | Off, On | Off | Turns the free filter on and off. |
| Shapes | FLAT, DARK, BRIGHT, HOLLOW, AIR | - | Writes a curve into the eight bands and turns the free filter on. |

| Shape | 62 | 125 | 250 | 500 | 1k | 2k | 4k | 8k (dB) |
|---|---|---|---|---|---|---|---|---|
| FLAT | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| DARK | 0 | 0 | 0 | -2 | -5 | -9 | -14 | -20 |
| BRIGHT | -8 | -5 | -3 | -1 | 0 | +2 | +4 | +5 |
| HOLLOW | 0 | -3 | -8 | -14 | -14 | -8 | -3 | 0 |
| AIR | -20 | -14 | -9 | -5 | -2 | 0 | +3 | +6 |

## 7. PLAY page

### ENVELOPE (bank 1)

| Control | Range | Default | Function |
|---|---|---|---|
| Attack | 2 ms to 10 s | 5 ms | Sets the fade-in time of a note. |
| Release | 20 ms to 20 s | 300 ms | Sets the fade-out time after the key is released. |
| Velocity | Off, Soft, Full | Soft | Off: every note at full level. Soft: velocity changes the level a little. Full: velocity changes the level fully. |
| Voices | 1 to 8 | 8 | Sets the maximum number of notes. When all voices are in use, the oldest note stops. |

### KEYS (bank 2)

| Control | Range | Default | Function |
|---|---|---|---|
| Root Key | C0 to C6 | C3 | The key that plays the sample at its own pitch. PLAY also uses this key. |
| Bend Range | 0 to 24 st | 2 st | Sets the pitch bend range. |
| Keytrack | Off, On | On | On: each key plays at its own pitch. Off: every key plays at the pitch of ROOT KEY. |
| Mono | Off, On | Off | On: one voice, legato. GLIDE moves the pitch between notes. |

### OUTPUT (bank 3)

| Control | Range | Default | Function |
|---|---|---|---|
| Width | Mono, Wide, Huge | Wide | Sets the phase relation between left and right. Mono: the same phase. Wide: close phases. Huge: independent phases. |
| Glide | Off to 2000 ms | Off | Sets the time for the pitch to move to a new note. |
| Mod Depth | 0 to 100 % | 50 % | Sets how much SPREAD the mod wheel adds. |
| Level | 0 to 100 % | 60 % | The same control as LEVEL on MAIN. |

### MIDI

| Message | Function |
|---|---|
| Note on / off | Plays and releases a voice. |
| Pitch bend | Moves the pitch by up to BEND RANGE. |
| CC 1 (mod wheel) | Adds SPREAD, scaled by MOD DEPTH. |
| CC 64 (sustain) | Holds the notes. |

## 8. SAMPLE page

### BROWSER

The browser shows a path line and seven lines. The middle line is the cursor.

| Control | Function |
|---|---|
| A line | Touch a line to open that folder or load that WAV. |
| UP, DOWN | Move the cursor. |
| OPEN | Opens the folder or loads the WAV on the middle line. |
| BACK | Goes up one folder. |

The first list shows the places: Factory Samples, `Strain Samples` and the root of the plugin's drive, then every
USB stick and SD card.

### NOW PLAYING

Shows the sample name, its format and length, and a small waveform. PREV and NEXT load the previous or next WAV in
the same folder.

### Q-Link bank (under NOW PLAYING)

| Control | Range | Function |
|---|---|---|
| Browse | 1 to the number of entries | Moves the browser cursor. |
| Start | 0 to 100 % | The same control as START on MAIN. |
| End | 0 to 100 % | The same control as END on MAIN. |
| Root Key | C0 to C6 | The same control as ROOT KEY on PLAY. |

## 9. Factory programs

A program sets the controls. It does not change the loaded sample.

| No. | Name | Settings (all other controls at default) |
|---|---|---|
| 1 | Init | All controls at default. |
| 2 | Slow Burn | Stretch 60x, FFT 32K, Spread 25 %, Smooth 50 %, Attack 900 ms, Release 5 s. |
| 3 | Rust Halo | Stretch 20x, +1 Oct 60 %, +2 Oct 30 %, Spread 15 %, Width Huge, Release 4 s. |
| 4 | Sub Basement | Stretch 40x, -1 Oct 70 %, -2 Oct 40 %, FFT 64K, High Cut 3.5 kHz, Attack 1.2 s, Release 6 s. |
| 5 | Broken Choir | Harmonics on, Count 16, Bandwidth 25 ct, Spread 10 %, Stretch 12x. |
| 6 | Last Breath | Tonal/Noise: Noise 70 %, Stretch 100x, Spread 30 %, Width Huge. |
| 7 | Gutter Tide | Direction Ping, Stretch 6x, Start 20 %, End 70 %, Playhead Free. |
| 8 | Head Wreck | Binaural 4 Hz, FFT 32K, Stretch 200x, Compress 50 %, Release 8 s. |
| 9 | Classic Paul | Window Paul, Stretch 8x, FFT 16K, Attack 100 ms. |
| 10 | Neon Smear | +1 Oct 40 %, Stretch 4x, FFT 8K, Attack 40 ms, Release 2.5 s, Tonal 35 %, Playhead Retrig. |
| 11 | Power Fifths | Ratios on, Level 2 60 %, Level 4 30 %, Stretch 16x, Spread 8 %. |
| 12 | Squat Hall | Free filter on (dark curve), Damp 40 %, Stretch 30x, FFT 32K, Release 7 s. |

## 10. Factory samples

All factory samples are synthesized by `tools/make_content.py`. They are 44.1 kHz, 16-bit stereo, 4 to 6 s long,
and centred on C3, so they play at their own pitch with the default ROOT KEY.

| Sample | Type |
|---|---|
| Dusty Chords (default) | Four chords. Changes over time. |
| Crate Break | A two-bar drum break. Changes over time. |
| Arp Run | An arpeggio. Changes over time. |
| Glass Choir, Bowed Steel, Felt Piano, Breath, Music Box | Single held notes. |

A sound that does not change over time sounds almost the same at any STRETCH. Use Dusty Chords, Crate Break or Arp
Run to hear STRETCH clearly. At 8x, each chord of Dusty Chords lasts about 10 s.

## 11. Procedures

### Load your own sample

1. Copy WAV files into a folder `Strain Samples` at the root of a USB stick, an SD card or the internal drive.
2. Open the SAMPLE page.
3. Touch `Strain Samples` to open the folder.
4. Touch the WAV to load it.

### Make a slow pad from a short sound

1. Load a sample that changes over time.
2. On MAIN, set STRETCH to 20x or more.
3. Set FFT SIZE to 32K.
4. On PLAY, set ATTACK to 1 s and RELEASE to 5 s.
5. Hold a chord on the keys.

### Play one part of a sample

1. On MAIN, set START and END. The range is bright on the waveform.
2. Set PLAYHEAD to Retrig.
3. Play a note. The playhead starts at START after each silence.

### Hold a moment of the sound

1. Play a note or turn on PLAY.
2. Touch FREEZE when you hear the moment you want.
3. Touch FREEZE again to release the playhead.

### Add an octave layer

1. Open the MIXERS page.
2. Make sure that the OCTAVES switch is on.
3. Move the +1 or -1 fader up.

## 12. Limits

* WAV only: PCM 8, 16, 24 or 32 bit, or 32-bit float. Strain uses the first two channels.
* Strain halves sample rates above 48 kHz. It cuts files after 2^21 frames (about 43 s at 48 kHz).
* No AIFF, MP3 or FLAC. The status line shows how many of these files a folder has.
* One sample for each instance. No recording from the MPC's inputs.
* The order of the stages is fixed.
* No transient detection.
* The waveform shows no moving playhead.
* A change of FFT SIZE fades out, rebuilds and fades back in. The gap is longer at 32K and 64K.
* A note starts after a few ms (1K to 16K) up to about 0.2 s (64K). The window shape is the attack.
* The browser shows folders and `.wav` files, up to 10,000 entries in a folder, sorted by name.
* A project keeps the path of its sample. If the drive is not there, Strain looks for the same path on the other
  drives, then for a factory sample with the same name. If it finds nothing, the status line shows "Missing: ...".
* On a computer, Strain builds for the SDK host simulator only. The browser lists drives only on the MPC.

## 13. CPU

Strain cuts each FFT into steps of at most 4096 elements. It spreads the steps evenly over each hop, so a 64K window
does not land in one audio block.

In the DSP test, 8 voices with every stage on use 2 % (1K window) to 3 % (64K window) of one desktop x86 core on
average. The worst single block uses up to 13 %. The MPC's ARM cores are many times slower. Expect about 10 to 25 % of
one core with 8 voices at big windows, and much less with few voices. This is an estimate, not a measurement on an
MPC.

If the MPC is overloaded:

1. Decrease VOICES on the PLAY page.
2. Decrease FFT SIZE on MAIN.
