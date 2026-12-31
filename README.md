# Strain for MPC

Strain is a time-stretch sample instrument for standalone MPCs. It uses a Paulstretch-style spectral engine: it
stretches a WAV 1x to 1000x, and you play the result from the pads or a keyboard.

![Strain, MAIN page](docs/screenshots/strain.png)

* **Stretch:** STRETCH sets the speed (1x to 1000x). FFT SIZE (1K to 64K) sets the smear. WINDOW sets the analysis
  window (Hann, Hamming, Blackman, Blackman-Harris, Paul).
* **Voices:** up to 8. Each key plays the stretch at its own pitch. All voices read the same moment of the sample.
* **Stages:** harmonics, tonal/noise, octave mixer, ratio mix, spread, compressor (shared), then pitch shift,
  frequency shift, filter and an 8-band free filter (per voice). Each stage has an on/off switch.
* **Samples:** a browser for the MPC's drives on the SAMPLE page, and eight factory samples.
* **Programs:** 12 factory programs.

The full manual is in [docs/MANUAL.md](docs/MANUAL.md).

## Requirements

* MPC OS 3.10.1 or later.
* On the MPC, open **Menu > Preferences > Enhancements (Beta)**. Turn on **Enable Enhancements** and
  **External Plugin Support**. Accept the warning, then restart the MPC.
* Does not run on the MPC Sample. The MPC Sample loads effects only, and Strain is an instrument.

## Install

**With the OpenMPC Plugin Manager:** the [OpenMPC catalog](https://open-mpc.github.io/) lists Strain (id `strain`).

1. Install the Plugin Manager on the MPC. Follow [Install the Plugin Manager](https://open-mpc.github.io/install.html).
2. Open the Plugin Manager. Find Strain, select it and press **Apply**.
3. Let the MPC restart.

**By hand:**

1. Download `Strain-<version>-mpc-sdk.zip` from the [Releases](../../releases) page and unzip it.
2. Copy the folder `GreasyCratez - VST - Strain` into a folder `VST2 Plugins` at the root of an MPC drive.
3. Restart the MPC.
4. Add a Plugin track. Select **External VST Plugins > GreasyCratez > Strain**.

The same folder works on 32-bit and 64-bit MPCs. To remove Strain, delete the folder.

Put your own samples in a folder `Strain Samples` at the root of a drive. The browser shows that folder near the top.

**Or without a touch screen:** put the WAV files in `Content/Banks` inside the plugin folder. On SAMPLE, turn **Bank** (the first
Q-Link) to a file, and it loads at once. Added files? Turn the knob back to None and it looks again. Updating the plugin replaces
that folder, so keep a copy of your files.

## Pages and Q-Links

Each page has its Q-Link banks in horizontal rows of four controls. Each row is one bank, read left to right. The
orange frame shows the selected bank. Touch a control to select its bank. Double-tap a knob or fader to type a value.

**MAIN:** the waveform with the play range, the transport (PLAY, FREEZE, LOOP, REWIND) and one switch for each stage.

| Bank | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| STRETCH | Stretch | FFT Size | Window | Level |
| RANGE | Start | End | Playhead | Direction |

**SPECTRAL:** one card for each group of stages. The stage switches are in the card headers.

| Bank | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| PITCH | Pitch Shift | Freq Shift | Spread | Binaural |
| TONAL & DYNAMICS | Tonal/Noise | T/N Bandwidth | Compress | Smooth |
| HARMONICS | Count | Base | Bandwidth | Gauss (switch) |
| FILTER | Low Cut | High Cut | Damp | Stop Band (switch) |

**MIXERS:** the octave mixer (eight faders) and the ratio mix (four ratio knobs, four level faders).

| Bank | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| OCTAVES DOWN | -3 | -2 | -1 | 0 |
| OCTAVES UP | +1 | +1.5 | +2 | +3 |
| RATIOS | Ratio 1 | Ratio 2 | Ratio 3 | Ratio 4 |
| LEVELS | Level 1 | Level 2 | Level 3 | Level 4 |

**FREE FILTER:** eight band faders and five shapes (FLAT, DARK, BRIGHT, HOLLOW, AIR).

| Bank | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| LOW BANDS | 62 Hz | 125 Hz | 250 Hz | 500 Hz |
| HIGH BANDS | 1 kHz | 2 kHz | 4 kHz | 8 kHz |

**PLAY:** envelope, keys and output, and a short guide.

| Bank | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| ENVELOPE | Attack | Release | Velocity | Voices |
| KEYS | Root Key | Bend Range | Keytrack (switch) | Mono (switch) |
| OUTPUT | Width | Glide | Mod Depth | Level |

**SAMPLE:** the browser, NOW PLAYING with a small waveform, and PREV / NEXT.

| Bank | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| SAMPLE | Bank | Browse | Start | End |
| KEY | Root Key | | | |

**Program mode:**

| Row | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| 1 | Stretch | FFT Size | Start | End |
| 2 | Pitch Shift | Spread | Tonal/Noise | Binaural |
| 3 | Octave -1 | Octave +1 | Freq Shift | Compress |
| 4 | Attack | Release | High Cut | Level |

| MAIN | SPECTRAL | MIXERS |
|---|---|---|
| ![MAIN](docs/skin-preview/Strain%20-%20MAIN.png) | ![SPECTRAL](docs/skin-preview/Strain%20-%20SPECTRAL.png) | ![MIXERS](docs/skin-preview/Strain%20-%20MIXERS.png) |
| **FREE FILTER** | **PLAY** | **SAMPLE** |
| ![FREE FILTER](docs/skin-preview/Strain%20-%20FREE%20FILTER.png) | ![PLAY](docs/skin-preview/Strain%20-%20PLAY.png) | ![SAMPLE](docs/skin-preview/Strain%20-%20SAMPLE.png) |

## Tested on

From [tested.json](tested.json):

| Version | Device | MPC OS | Date |
|---|---|---|---|
| 0.3.6 | MPC Key 61 | 3.11.0.12 | 2026-12-17 |
| 0.3.5 | MPC Key 61 | 3.10.1.12 | 2026-12-14 |
| 0.3.3 | MPC Key 61 | 3.10.1.12 | 2026-12-05 |
| 0.3.2 | MPC Key 61 | 3.10.1.12 | 2026-12-05 |

0.3.7 only adds the Sounds mode tile and Track Edit icon to 0.3.6 and has not been on an MPC itself.

## Build from source

Clone [Akai's MPC Plugin SDK](https://github.com/inmusic-software/mpc-plugin-builder-sdk), then clone this repo into
its `plugins/Strain` folder. With a Python that has numpy and Pillow, run `python tools/build_all.py`.

## Factory samples

All eight factory samples are our own. `tools/make_content.py` synthesizes them from code: no recordings and no
third-party samples. They are MIT, as the rest of Strain.

## Contact

Found a bug? Open an issue here with the plugin version, your MPC model and MPC OS version.
Anything else: [support@greasy.wtf](mailto:support@greasy.wtf). New releases and announcements:
[Discord](https://greasy.wtf/discord). Made something with it? We love being tagged:
[X @GreasyCratez](https://x.com/GreasyCratez) · [Instagram @greasy.wtf](https://instagram.com/greasy.wtf),
or post it in #show-and-tell on [Discord](https://greasy.wtf/discord).
All GreasyCratez plugins: [greasy.wtf/cratez](https://greasy.wtf/cratez) and [mpcplug.com](https://mpcplug.com).
The plugins are free. [Leave a tip](https://ko-fi.com/greazy).

## Licence and credits

* Strain's code, skin and samples: MIT ([LICENSE](LICENSE)), Copyright (c) 2026 GreasyCratez.
* The algorithm is **Paulstretch** by Nasca Octavian Paul. Strain is our own implementation of the published
  algorithm. The Paul window follows the public-domain `paulstretch_python`. No code is copied from Paulstretch or
  from PaulXStretch (GPL v3). PaulXStretch was a reference only for the list of stages.
* Not affiliated with or endorsed by the authors of Paulstretch or PaulXStretch.
* Fonts in `tools/fonts`: Barlow Semi Condensed ([OFL](tools/fonts/OFL.txt)), Montserrat
  ([OFL](tools/fonts/OFL-Montserrat.txt)), Silkscreen ([OFL](tools/fonts/OFL-Silkscreen.txt)) and DejaVu Sans Mono
  ([Bitstream Vera / DejaVu licence](tools/fonts/LICENSE-DejaVu.txt)). The skin tool uses them to draw the images. The plugin does not contain
  the font files.
* No files from MPC firmware or from Steinberg's VST SDK. Strain uses the MPC Plugin SDK framework.

## Changes

* **0.3.8** A `Banks` folder inside the plugin folder, with a Bank knob on SAMPLE, so your files load without a touch screen.
  Tested on the MPC Key 61 (MPC OS 3.11.0.12).
* **0.3.7** (2026-12-21) Sounds mode tile and Track Edit icon added. Sound, parameters and Q-Links unchanged. 0.3.7 only adds the tile and icon to 0.3.6, which was tested on the MPC Key 61.
* **0.3.6** (2026-12-16) Broken Choir and Last Breath no longer lean left (they were +2.4 dB and +1.7 dB louder on the left, measured
  with the built-in samples). A small balance trim by program number is applied after the engine; their sound and all
  parameters are unchanged.
* **0.3.5** (2026-12-12) Picking a preset in the MPC's PRESET menu now moves the knobs on the screen to the preset's
  values. Before, the sound changed but the knobs kept showing the old settings. Sound and parameters unchanged.
* **0.3.3** New defaults that play the sample: STRETCH 1x, FFT SIZE 2K, PLAYHEAD Retrig, ATTACK 5 ms, RELEASE
  300 ms. A pad hit now plays a loaded drum break from START, with its hits; turn STRETCH up to slow it down.
  The old defaults (8x, 16K, Held, 250 ms) smeared every sample into a pad, so a break sounded like the factory
  chords, and STRETCH was hard to hear on short hits. The factory programs other than Init keep their old sound.
* **0.3.2** Clean skin: graphite cards, bone print, red accent. New factory samples that move in time: Dusty Chords
  (the default), Crate Break and Arp Run.
* **0.3.1** The browser reads every entry of a folder. The status line counts the AIFF, MP3 and FLAC files that it
  skips. The WAV reader accepts RF64 files.
* **0.3.0** First version with the name Strain.
