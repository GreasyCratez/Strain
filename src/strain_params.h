// strain_params.h - Strain's parameter list.
//
// SPDX-License-Identifier: MIT
//
// PARAMETER ORDER IS FROZEN once anyone has projects (saved projects, the skin, Q-Links and programs depend on it).
// Only ever append. tools/make_skin.py mirrors this list and checks it against build/params.json on every build.

#pragma once

namespace strp {

enum P
{
    // --- MAIN: stretch, play range, transport ----------------------------------------------------------------------
    kLevel,                                       // 0: master volume (parameter 0 is nudged by the host on load)
    kStretch, kFFTSize, kWinType,                 // how slow, how smeared, which analysis window
    kStart, kEnd, kPlayhead, kDirection,          // the play range and how the playhead moves through it
    kPlay, kFreeze, kLoop, kRewind,               // transport: PLAY (latch), FREEZE, LOOP, REWIND (key)
    // --- SPECTRAL: the processing stages ---------------------------------------------------------------------------
    kPitch, kFreqShift, kSpread, kBinaural,
    kTonalNoise, kTNBandwidth, kCompress, kSmooth,
    kHarmCount, kHarmBase, kHarmBw, kHarmGauss,
    kLowCut, kHighCut, kDamp, kStopBand,
    // --- MIXERS: octave mixer and ratio mix ------------------------------------------------------------------------
    kOctM3, kOctM2, kOctM1, kOct0, kOctP1, kOctP15, kOctP2, kOctP3,
    kRatio1, kRatio2, kRatio3, kRatio4,
    kRatioLvl1, kRatioLvl2, kRatioLvl3, kRatioLvl4,
    // --- FREE FILTER ----------------------------------------------------------------------------------------------
    kFF1, kFF2, kFF3, kFF4, kFF5, kFF6, kFF7, kFF8,
    kFFShape,                                     // a touch: the worker writes the shape into the bands, then "-"
    // --- stage switches (the chain on MAIN) ------------------------------------------------------------------------
    kHarmOn, kTonalOn, kOctaveOn, kRatioOn, kSpreadOn, kCompressOn, kPitchOn, kShiftOn, kFilterOn, kFFilterOn,
    // --- PLAY: the instrument ---------------------------------------------------------------------------------------
    kAttack, kRelease, kVelocity, kVoices,
    kRootKey, kBendRange, kKeytrack, kMono,
    kWidth, kGlide, kModDepth,
    // --- SAMPLE: the drive browser (worker thread) ------------------------------------------------------------------
    kBrowse, kBrUp, kBrDown, kBrOpen, kBrBack,
    kBrPath,
    kBrLine1, kBrLine2, kBrLine3, kBrLine4, kBrLine5, kBrLine6, kBrLine7,
    kBrPick1, kBrPick2, kBrPick3, kBrPick4, kBrPick5, kBrPick6, kBrPick7,
    kSamplePrev, kSampleNext,
    kSampleName, kStatus, kInfo,
    // --- the waveform on MAIN: one display parameter per column (worker thread) ------------------------------------
    kWave1,
    // --- 0.3.8: a file of the Banks folder on a knob, for hosts without a touch screen. 0 = none ------------------
    kBank = kWave1 + 120,
    kNumParams
};

constexpr int kBrowseLines = 7;
constexpr int kWaveCols = 120;
constexpr int kWaveLevels = 24;                   // a column's value: level + levels x (0 in range, 1 outside, 2 marker)

}  // namespace strp
