// stretch_engine.h - Strain's engine: Paulstretch-style extreme time stretching of a sample, played from the keys.
//
// SPDX-License-Identifier: MIT
//
// Written from scratch for Strain. The idea is Nasca Octavian Paul's Paulstretch (the public-domain
// paulstretch_python describes it): cut the sound into large overlapping windows, keep only each window's magnitude
// spectrum, give every bin a random phase, and overlap-add the results while the read position creeps forward at
// 1/stretch of normal speed. The processing stages (harmonics, tonal vs noise, octave mixer, ratio mix, spread,
// compressor, pitch and frequency shift, binaural beats, filter, free filter) are the set PaulXStretch made
// popular; they are re-implemented here from their descriptions, and none of PaulXStretch's (GPL) code is used.
//
// SIGNAL FLOW
//
//   sample ──► SHARED ANALYSIS (once per frame, for every voice)
//              gather N frames between START and END at the playhead (Hann, Hamming, Blackman, Blackman-Harris or
//              Paul window), stereo packed into one complex FFT, magnitudes |L| |R| ──► SMOOTH ──► HARMONICS
//              ──► TONAL / NOISE ──► OCTAVE MIXER + RATIO MIX ──► SPREAD ──► COMPRESS ──► spectrum slot S[frame]
//
//   per voice  S[frame] ──► PITCH (key, pitch shift, bend) and FREQ SHIFT by moving bins (BINAURAL: L +hz/2,
//              R -hz/2) ──► FILTER (low / high cut, damp, stop band) x FREE FILTER (8 bands) ──► random phases
//              (WIDTH: L/R phase relation) ──► one complex IFFT gives L and R ──► sine synthesis window, 50 %
//              overlap-add ──► envelope x velocity ──► sum
//
//   master     LEVEL ──► soft limiter
//
// Every stage has its own switch (as in PaulXStretch), and a stage at its neutral setting costs nothing.
//
// SCHEDULING (why there are "jobs")
//
//   Frames are N = 1K .. 64K samples with a hop H = N/2. Computing a frame all at once would put an FFT of up to
//   64K points into a single audio block. Instead every FFT is split into steps (gather / one slice of a butterfly
//   stage each / one slice of a spectral pass) of at most 4096 elements, and each job's steps are spread evenly from
//   its start to its deadline:
//     during hop k   the shared job builds S[k+2]; every voice builds its frame k+1 from S[k+1]
//     at boundary    frames rotate (frame k becomes "previous", k+1 "current"), new jobs start
//   A new note computes frame k (the current one) within N/8 samples if there is time, else it starts at the next
//   boundary. So a note is heard after a few ms (1K .. 16K windows) up to about 0.2 s (64K), and the window's own
//   rise shapes its attack: Paulstretch smears everything, transients included.
//
// No allocation, locks, I/O or logging in process(): everything is allocated in the constructor at the largest
// window size. Per-bin transcendental functions run only when their inputs change (the harmonics mask, computed a
// slice at a time) or never (the filter masks interpolate between a few precomputed gains).

#pragma once

#include "dsp/adsr.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace strn {

constexpr int kMinLog2 = 10;
constexpr int kMaxLog2 = 16;
constexpr int kNumWindows = kMaxLog2 - kMinLog2 + 1;   // FFT sizes 1K 2K 4K 8K 16K 32K 64K
constexpr int kMaxN = 1 << kMaxLog2;
constexpr int kMaxBins = kMaxN / 2 + 1;
constexpr int kMaxVoices = 8;
constexpr int kPhaseBits = 12;
constexpr int kPhaseSize = 1 << kPhaseBits;
constexpr int kChunk = 4096;                            // the most elements one scheduled step touches
constexpr int kMaxChunks = kMaxBins / kChunk + 2;
constexpr int kMaxSampleFrames = 1 << 21;               // 43.7 s at 48 kHz; longer files are cut
constexpr int kOctaves = 8;                             // octave mixer: -3 -2 -1 0 +1 +1.5 +2 +3
constexpr int kRatios = 4;                              // ratio mix
constexpr int kFFBands = 8;                             // free filter: 62.5 Hz .. 8 kHz, an octave apart
constexpr double kPi = 3.14159265358979323846;

constexpr float kOctaveRatio[kOctaves] = { 0.125f, 0.25f, 0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 8.0f };
inline float ffCentreHz(int b) { return 62.5f * (float)(1 << b); }

struct Cpx { float re, im; };

inline uint32_t xrand(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
inline float urand(uint32_t& s) { return (float)(xrand(s) >> 8) * (1.0f / 16777216.0f); }
template <typename T> inline T clampv(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }

// A loaded sample (stereo float at its own rate). Built by the worker thread, handed over whole.
struct SampleData
{
    std::vector<float> L, R;
    int frames = 0;
    float rate = 44100.0f;
    std::string name, path;
};

enum Direction { kFwd = 0, kPing, kRev };
enum WindowType { kWinHann = 0, kWinHamming, kWinBlackman, kWinBlackmanHarris, kWinPaul, kNumWinTypes };
enum WidthMode { kMono = 0, kWide, kHuge };
enum PlayheadMode { kFree = 0, kHeld, kRetrig };
enum VelMode { kVelOff = 0, kVelSoft, kVelFull };

inline int windowSize(int idx) { return 1 << (kMinLog2 + clampv(idx, 0, kNumWindows - 1)); }

// Everything the engine reads from the parameters, in plain units (set once per block).
struct Settings
{
    // stretch and play range
    float stretch = 8.0f;          // 1 .. 1000
    int window = 4;                // FFT size, 0..6 = 1K..64K
    int windowType = kWinHann;
    float start = 0.0f, end = 1.0f;   // the play range, 0..1 of the sample (either order)
    int playhead = kHeld;
    int direction = kFwd;
    bool freeze = false, loop = true;
    // spectral stages (shared analysis)
    float smooth = 0.0f;           // 0..1
    bool harmOn = false;
    int harmCount = 12;
    float harmBaseHz = 261.63f, harmBwCents = 25.0f;
    bool harmGauss = true;
    bool tonalOn = true;
    float tonalNoise = 0.0f;       // -1 (noise only) .. +1 (tones only)
    float tnBandwidth = 0.5f;      // 0..1: the local average spans 1/12 .. 1 octave each way
    bool octaveOn = true;
    float octLevel[kOctaves] = { 0, 0, 0, 1, 0, 0, 0, 0 };
    bool ratioOn = false;
    float ratio[kRatios] = { 0.5f, 1.5f, 2.0f, 3.0f };
    float ratioLevel[kRatios] = { 0, 0, 0, 0 };
    bool spreadOn = true;
    float spread = 0.0f;           // 0..1
    bool compressOn = true;
    float compress = 0.0f;         // 0..1
    // per-voice stages
    bool pitchOn = true;
    float pitchSemis = 0.0f;       // PITCH SHIFT, semitones
    bool shiftOn = true;
    float freqShiftHz = 0.0f;
    float binauralHz = 0.0f;       // 0 = off
    bool filterOn = true;
    float lowCutHz = 20.0f, highCutHz = 20000.0f;
    float damp = 0.0f;             // 0..1
    bool stopBand = false;
    bool ffOn = false;
    float ffDb[kFFBands] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    // the instrument
    float attackMs = 250.0f, releaseMs = 1500.0f;
    int velocity = kVelSoft;
    int voices = kMaxVoices;
    float rootNote = 60.0f;        // the key that plays the sample at its own pitch
    float bendRange = 2.0f;        // semitones
    bool keytrack = true, mono = false;
    int width = kWide;
    float glideMs = 0.0f;
    float level = 1.0f;            // linear output gain
};

// ------------------------------------------------------------------------------------------------------------------
// Radix-2 complex FFT that can be run one stage at a time (so its work can be spread over many audio blocks).
// ------------------------------------------------------------------------------------------------------------------
class SteppedFFT
{
public:
    void init()
    {
        tw_.resize(kMaxN / 2);
        for (int j = 0; j < kMaxN / 2; ++j)
        {
            const double a = -2.0 * kPi * (double)j / (double)kMaxN;
            tw_[(size_t)j] = { (float)std::cos(a), (float)std::sin(a) };
        }
        rev_.resize(kMaxN);
        for (uint32_t i = 0; i < (uint32_t)kMaxN; ++i)
        {
            uint32_t r = 0;
            for (int b = 0; b < kMaxLog2; ++b) r |= ((i >> b) & 1u) << (kMaxLog2 - 1 - b);
            rev_[i] = r;
        }
    }

    // part of the bit-reversal permutation of an n = 2^l2 array: elements i0 .. i1-1 (and their partners)
    void bitReverseRange(Cpx* x, int l2, int i0, int i1) const
    {
        const int sh = kMaxLog2 - l2;
        const uint32_t* rv = rev_.data();
        for (int i = i0; i < i1; ++i)
        {
            const int j = (int)(rv[i] >> sh);
            if (i < j) std::swap(x[i], x[j]);
        }
    }

    // part of butterfly stage s: butterflies q0 .. q1-1 of the n/2 in the stage
    void stageRange(Cpx* x, int s, int q0, int q1, bool inverse) const
    {
        if (inverse) stageRangeT<true>(x, s, q0, q1); else stageRangeT<false>(x, s, q0, q1);
    }

    static void bitReverse(Cpx* x, int n)
    {
        for (int i = 0, j = 0; i < n - 1; ++i)
        {
            if (i < j) std::swap(x[i], x[j]);
            int m = n >> 1;
            while (m >= 1 && j >= m) { j -= m; m >>= 1; }
            j += m;
        }
    }

    // butterfly stage s (1 .. log2 n) on bit-reversed data; inverse = conjugate twiddles, no 1/n scaling
    void stage(Cpx* x, int n, int s, bool inverse) const
    {
        if (inverse) stageT<true>(x, n, s); else stageT<false>(x, n, s);
    }

    void transform(Cpx* x, int n, bool inverse) const   // all at once (tests, priming)
    {
        bitReverse(x, n);
        int l2 = 0;
        while ((1 << l2) < n) ++l2;
        for (int s = 1; s <= l2; ++s) stage(x, n, s, inverse);
    }

private:
    template <bool INV>
    void stageT(Cpx* x, int n, int s) const
    {
        const int half = 1 << (s - 1), len = half << 1, stride = kMaxN / len;
        const Cpx* tw = tw_.data();
        for (int b = 0; b < n; b += len)
        {
            Cpx* a = x + b;
            Cpx* c = a + half;
            for (int j = 0; j < half; ++j)
            {
                const Cpx w = tw[(size_t)j * (size_t)stride];
                const float wi = INV ? -w.im : w.im;
                const float tr = c[j].re * w.re - c[j].im * wi;
                const float ti = c[j].re * wi + c[j].im * w.re;
                c[j].re = a[j].re - tr; c[j].im = a[j].im - ti;
                a[j].re += tr; a[j].im += ti;
            }
        }
    }

    template <bool INV>
    void stageRangeT(Cpx* x, int s, int q0, int q1) const
    {
        const int half = 1 << (s - 1), len = half << 1, stride = kMaxN / len;
        const Cpx* tw = tw_.data();
        int q = q0;
        while (q < q1)
        {
            const int b = q / half, j0 = q - b * half;
            const int j1 = std::min(half, j0 + (q1 - q));
            Cpx* a = x + (size_t)b * (size_t)len;
            Cpx* c = a + half;
            for (int j = j0; j < j1; ++j)
            {
                const Cpx w = tw[(size_t)j * (size_t)stride];
                const float wi = INV ? -w.im : w.im;
                const float tr = c[j].re * w.re - c[j].im * wi;
                const float ti = c[j].re * wi + c[j].im * w.re;
                c[j].re = a[j].re - tr; c[j].im = a[j].im - ti;
                a[j].re += tr; a[j].im += ti;
            }
            q += j1 - j0;
        }
    }

    std::vector<Cpx> tw_;
    std::vector<uint32_t> rev_;
};

// A piece of work spread evenly between t0 and t1 (sample clock).
struct Job
{
    int64_t t0 = 0, t1 = 1;
    int total = 0, done = 0;
    bool active = false;
    int due(int64_t now) const
    {
        if (!active) return 0;
        if (now >= t1) return total;
        if (now <= t0) return 0;
        const int d = (int)((double)total * (double)(now - t0) / (double)(t1 - t0)) + 1;
        return d > total ? total : d;
    }
};

// out[i] = in at source bin (i - shift) / r. Up to an octave down (r >= 0.5): linear interpolation (exact pitch).
// Further down: the largest bin of the source range that lands on i, so narrow peaks survive the squeeze.
inline void moveBinsRange(const float* in, float* out, int nb, float r, float shift, int i0, int i1)
{
    if (r > 0.9999f && r < 1.0001f && std::fabs(shift) < 1e-4f) { std::memcpy(out + i0, in + i0, sizeof(float) * (size_t)(i1 - i0)); return; }
    const float inv = 1.0f / r;
    const float lim = (float)nb;
    if (r >= 0.5f)
    {
        for (int i = i0; i < i1; ++i)
        {
            const float x = ((float)i - shift) * inv;
            if (x < 0.0f || x >= lim) { out[i] = 0.0f; continue; }
            const int k = (int)x;
            const float f = x - (float)k;
            out[i] = in[k] + (in[k + 1] - in[k]) * f;
        }
    }
    else
    {
        for (int i = i0; i < i1; ++i)
        {
            const float x0 = ((float)i - shift) * inv, x1 = x0 + inv;
            if (x1 <= 0.0f || x0 >= lim) { out[i] = 0.0f; continue; }
            const int k0 = x0 < 0.0f ? 0 : (int)x0;
            const int k1 = x1 > lim ? nb : (int)x1;
            float m = in[k0];
            for (int k = k0 + 1; k <= k1; ++k) m = in[k] > m ? in[k] : m;
            out[i] = m;
        }
    }
}
inline void moveBins(const float* in, float* out, int nb, float r, float shift) { moveBinsRange(in, out, nb, r, shift, 0, nb + 1); }

// A short original tone used when no sample can be found (a soft C major 9 pad, 3 s, stereo).
inline SampleData* makeFallbackSample()
{
    SampleData* s = new SampleData();
    const int rate = 44100, n = rate * 3;
    s->L.assign((size_t)n, 0.0f);
    s->R.assign((size_t)n, 0.0f);
    const double notes[5] = { 48, 55, 59, 62, 64 };   // C3 G3 B3 D4 E4
    for (int v = 0; v < 5; ++v)
    {
        const double f = 440.0 * std::pow(2.0, (notes[v] - 69.0) / 12.0);
        for (int h = 1; h <= 6; ++h)
        {
            const double amp = 0.12 / (double)(h * h) * (v == 0 ? 1.3 : 1.0);
            const double dl = 1.0 + 0.0011 * h, dr = 1.0 - 0.0009 * h;
            for (int i = 0; i < n; ++i)
            {
                const double t = (double)i / rate;
                const double env = std::sin(kPi * (double)i / (double)n);
                s->L[(size_t)i] += (float)(amp * env * std::sin(2.0 * kPi * f * h * dl * t));
                s->R[(size_t)i] += (float)(amp * env * std::sin(2.0 * kPi * f * h * dr * t + 0.7 * h));
            }
        }
    }
    s->frames = n;
    s->rate = (float)rate;
    s->name = "Strain Tone";
    return s;
}


// ------------------------------------------------------------------------------------------------------------------
class Engine
{
public:
    Engine()
    {
        fft_.init();
        buildWindows();
        for (int i = 0; i < kPhaseSize; ++i)
        {
            const double a = 2.0 * kPi * (double)i / (double)kPhaseSize;
            phase_[i] = { (float)std::cos(a), (float)std::sin(a) };
        }
        ana_.assign((size_t)kMaxN, Cpx{ 0, 0 });
        for (Spec& s : spec_) { s.L.assign((size_t)kMaxBins, 0.0f); s.R.assign((size_t)kMaxBins, 0.0f); }
        prevL_.assign((size_t)kMaxBins, 0.0f); prevR_.assign((size_t)kMaxBins, 0.0f);
        tmpA_.assign((size_t)kMaxBins, 0.0f); tmpB_.assign((size_t)kMaxBins, 0.0f);
        tmpM_.assign((size_t)kMaxBins, 0.0f); acc_.assign((size_t)kMaxBins, 0.0f);
        prefix_.assign((size_t)kMaxBins + 1, 0.0);
        harmMask_.assign((size_t)kMaxBins, 1.0f); outMask_.assign((size_t)kMaxBins, 1.0f);
        voiceMem_.assign((size_t)kMaxVoices * 3 * (size_t)kMaxN, Cpx{ 0, 0 });
        for (int v = 0; v < kMaxVoices; ++v)
        {
            for (int b = 0; b < 3; ++b) voices_[v].buf[b] = voiceMem_.data() + ((size_t)v * 3 + (size_t)b) * (size_t)kMaxN;
            voices_[v].rng = 0x9E3779B9u * (uint32_t)(v + 1) + 12345u;
        }
        for (int& g : maskChunkGen_) g = -1;
    }

    // ----- control (audio thread, between blocks) -----------------------------------------------------------------
    void setHostRate(double fs)
    {
        if (fs < 8000.0 || fs > 400000.0) fs = 48000.0;
        if (fs != fs_ || !fsSet_) { fs_ = fs; fsSet_ = true; needPrime_ = true; for (Voice& v : voices_) v.env.setSampleRate(fs); }
    }

    void setSample(const SampleData* s)
    {
        if (s == sample_) return;
        if (sample_ && s && sample_->frames > 0) travel_ *= (double)s->frames / (double)sample_->frames;
        sample_ = s;
        // a gather half done reads the old sample, which is about to be freed: gather again from the new one
        if (anaJob_.active && anaJob_.done > 0 && anaJob_.done < chunksN()) { anaJob_.done = 0; anaSilent_ = false; }
    }
    const SampleData* sample() const { return sample_; }

    void set(const Settings& s)
    {
        cur_ = s;
        cur_.stretch = clampv(cur_.stretch, 1.0f, 1000.0f);
        cur_.start = clampv(cur_.start, 0.0f, 1.0f);
        cur_.end = clampv(cur_.end, 0.0f, 1.0f);
        cur_.voices = clampv(cur_.voices, 1, kMaxVoices);
        cur_.windowType = clampv(cur_.windowType, 0, kNumWinTypes - 1);
        if (cur_.attackMs != envA_ || cur_.releaseMs != envR_)
        {
            envA_ = cur_.attackMs; envR_ = cur_.releaseMs;
            for (Voice& v : voices_) v.env.set(envA_, 20.0f, 1.0f, envR_);
        }
    }

    void reset()   // all voices off, pipeline restarted (audio thread)
    {
        for (Voice& v : voices_) killVoice(v);
        monoCount_ = 0;
        needPrime_ = true;
    }

    void rewind()   // back to the start of the range: the pipeline restarts there (after a short fade if sounding)
    {
        setTravelToStart();
        restartReq_ = true;
    }

    // PLAY: like PaulXStretch's play button. A voice of its own (the last one) holds `note` while `on` is true,
    // whatever the keys do; call it every block.
    void setPlay(bool on, int note)
    {
        Voice& v = voices_[kMaxVoices - 1];
        playOn_ = on;
        if (on)
        {
            if (v.active && v.play) { if (v.note != note) v.note = note; return; }
            startVoice(v, note, 1.0f);
            v.glide = (float)note;
            v.play = true; v.key = false; v.latched = true;
        }
        else if (v.active && v.play)
        {
            v.play = false;
            if (!v.key) { v.latched = false; v.env.noteOff(); }
        }
    }

    // ----- MIDI ---------------------------------------------------------------------------------------------------
    void noteOn(int note, int velocity)
    {
        const float v01 = clampv((float)velocity / 127.0f, 0.0f, 1.0f);
        float vg = 1.0f;
        if (cur_.velocity == kVelSoft) vg = 0.35f + 0.65f * v01;
        else if (cur_.velocity == kVelFull) vg = v01 * std::sqrt(v01);
        if (!anyKeyDown() && cur_.playhead == kRetrig) rewind();

        if (cur_.mono)
        {
            pushMono(note);
            Voice& v = voices_[0];
            for (int i = 1; i < kMaxVoices; ++i) if (voices_[i].active && !voices_[i].play) voices_[i].env.noteOff();
            if (v.active && (v.key || v.latched))
            {
                v.note = note; v.key = true; v.latched = false; v.vel = vg;   // legato: glide, no new attack
                return;
            }
            startVoice(v, note, vg);
            v.glide = (float)note;
            return;
        }
        // the first VOICES voices play the keys (the last one is PLAY's while it is on)
        const int lim = std::min(cur_.voices, playOn_ ? kMaxVoices - 1 : kMaxVoices);
        Voice* pick = nullptr;
        for (int i = 0; i < lim && !pick; ++i) if (voices_[i].active && voices_[i].note == note && !voices_[i].play) pick = &voices_[i];   // same key: retrigger
        for (int i = 0; i < lim && !pick; ++i) if (!voices_[i].active) pick = &voices_[i];
        if (!pick)
        {
            float best = 2.0f;                                            // a releasing voice, quietest first
            for (int i = 0; i < lim; ++i)
            {
                Voice& v = voices_[i];
                if (!v.key && !v.latched && v.env.level() < best) { best = v.env.level(); pick = &v; }
            }
        }
        if (!pick)
        {
            pick = &voices_[0];                                           // the oldest
            for (int i = 0; i < lim; ++i) if (voices_[i].age < pick->age) pick = &voices_[i];
        }
        startVoice(*pick, note, vg);
        pick->glide = (float)note;
    }

    void noteOff(int note)
    {
        if (cur_.mono)
        {
            popMono(note);
            Voice& v = voices_[0];
            if (v.active && v.note == note && monoCount_ > 0) { v.note = monoStack_[monoCount_ - 1]; return; }
        }
        for (Voice& v : voices_)
        {
            if (!v.active || v.note != note || !v.key) continue;
            v.key = false;
            if (v.play || sustainPedal_) v.latched = true;
            else v.env.noteOff();
        }
    }

    void setSustainPedal(bool on)
    {
        if (sustainPedal_ && !on) { sustainPedal_ = false; releaseLatched(); }
        sustainPedal_ = on;
    }
    void setBend(float bipolar) { bend_ = clampv(bipolar, -1.0f, 1.0f); }
    void allNotesOff()   // the keys' notes; PLAY keeps playing (it is a transport, not a key)
    {
        monoCount_ = 0;
        for (Voice& v : voices_) if (v.active && !v.play) { v.key = false; v.latched = false; v.env.noteOff(); }
    }

    int activeVoices() const { int n = 0; for (const Voice& v : voices_) n += v.active ? 1 : 0; return n; }
    int currentWindow() const { return N_; }
    // where the playhead reads, 0..1 of the sample (for displays; any thread may read a slightly stale value)
    float playheadFrac() const { return playFrac_; }

    // ----- audio --------------------------------------------------------------------------------------------------
    void process(float* outL, float* outR, int n)
    {
        std::memset(outL, 0, sizeof(float) * (size_t)n);
        std::memset(outR, 0, sizeof(float) * (size_t)n);
        if (needPrime_ || wIdx_ < 0) { beginRestart(cur_.window); fade_ = 0.0f; needPrime_ = false; restartReq_ = false; }
        else if ((restartReq_ || cur_.window != wIdx_) && (fade_ <= 0.0f || !anyAudible())) { beginRestart(cur_.window); restartReq_ = false; }
        const bool reconfiguring = restartReq_ || cur_.window != wIdx_;
        const float fadeStep = (float)(1.0 / (0.012 * fs_));
        // glide: the pitch every new frame uses moves towards the voice's key
        const float gk = cur_.glideMs < 0.5f ? 1.0f : 1.0f - std::exp(-(float)n / (float)(cur_.glideMs * 0.001 * fs_));
        for (Voice& v : voices_) if (v.active) v.glide += ((float)v.note - v.glide) * gk;

        int pos = 0;
        while (pos < n)
        {
            if (restartStage_ > 0)      // rebuilding the first spectra: silent, the hop clock waits
            {
                clock_ += n - pos;
                runRestart(clock_);
                break;
            }
            const int seg = std::min(n - pos, H_ - hopPos_);
            runJobs(clock_ + seg);
            render(outL + pos, outR + pos, seg);
            clock_ += seg; hopPos_ += seg; pos += seg;
            if (hopPos_ >= H_) boundary();
        }
        // master: level, the window-change fade, a soft limiter
        float f = fade_;
        const float lvl = cur_.level;
        for (int i = 0; i < n; ++i)
        {
            f = reconfiguring ? std::max(0.0f, f - fadeStep) : std::min(1.0f, f + fadeStep);
            const float g = lvl * f;
            outL[i] = soft(outL[i] * g);
            outR[i] = soft(outR[i] * g);
        }
        fade_ = f;
    }

private:
    struct Spec { std::vector<float> L, R; bool silent = true; };

    struct Voice
    {
        int note = -1;
        float vel = 1.0f, glide = 60.0f;
        bool key = false, latched = false, active = false, play = false;
        mpc::dsp::ADSR env;
        int64_t age = 0;
        Cpx* buf[3] = { nullptr, nullptr, nullptr };
        int pi = 0, ci = 1, wi = 2;            // previous frame, current frame, work (next frame)
        bool prevOk = false, curOk = false, nextOk = false;
        Job job;
        int64_t jobFrame = -1;
        bool jobSilent = false, waiting = false;
        float pr = 1.0f, psh = 0.0f, pbeat = 0.0f;   // this frame's pitch ratio, shift and beat (in bins)
        uint32_t rng = 1;
    };

    // ----- tables ------------------------------------------------------------------------------------------------
    // Analysis windows at the largest size (smaller sizes read every (64K / N)th point), the energy of each window
    // at each size, and the synthesis sine window of each size.
    void buildWindows()
    {
        for (int t = 0; t < kNumWinTypes; ++t)
        {
            std::vector<float>& a = winA_[t];
            a.resize((size_t)kMaxN);
            for (int i = 0; i < kMaxN; ++i)
            {
                const double x = 2.0 * kPi * (double)i / (double)kMaxN;
                double w;
                switch (t)
                {
                    case kWinHamming: w = 0.54 - 0.46 * std::cos(x); break;
                    case kWinBlackman: w = 0.42 - 0.5 * std::cos(x) + 0.08 * std::cos(2.0 * x); break;
                    case kWinBlackmanHarris: w = 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2.0 * x) - 0.01168 * std::cos(3.0 * x); break;
                    case kWinPaul: { const double u = -1.0 + 2.0 * (double)i / (double)kMaxN; w = std::pow(std::max(0.0, 1.0 - u * u), 1.25); break; }
                    default: w = 0.5 - 0.5 * std::cos(x); break;
                }
                a[(size_t)i] = (float)std::max(0.0, w);
            }
            for (int s = 0; s < kNumWindows; ++s)
            {
                const int n = windowSize(s), stride = kMaxN / n;
                double e = 0.0;
                for (int i = 0; i < n; ++i) { const double w = a[(size_t)i * (size_t)stride]; e += w * w; }
                // Frames have random phases, so they add in power: sqrt(N / sum(wa^2)) gives back the input's level
                magGain_[t][s] = (float)std::sqrt((double)n / std::max(1e-9, e));
            }
        }
        for (int s = 0; s < kNumWindows; ++s)
        {
            const int n = windowSize(s);
            winS_[s].resize((size_t)n);
            // a sine window: sin^2 + cos^2 = 1 across the 50 % overlap; 1/N undoes the unscaled inverse FFT
            for (int i = 0; i < n; ++i) winS_[s][(size_t)i] = (float)(std::sin(kPi * ((double)i + 0.5) / (double)n) / (double)n);
        }
    }

    static float soft(float x)
    {
        const float a = std::fabs(x);
        if (a <= 0.8f) return x;
        const float t = (a - 0.8f) * 5.0f;                       // 0.8 .. 1.0 knee, rational tanh
        const float y = 0.8f + 0.2f * (t * (27.0f + t * t) / (27.0f + 9.0f * t * t));
        return x < 0.0f ? -std::min(y, 1.0f) : std::min(y, 1.0f);
    }

    double srcRate() const { return sample_ ? (double)sample_->rate : fs_; }
    int slot(int64_t frame) const { return (int)(frame % 3); }
    bool anyKeyDown() const { for (const Voice& v : voices_) if (v.active && !v.play && (v.key || v.latched)) return true; return false; }
    bool anyActive() const { for (const Voice& v : voices_) if (v.active) return true; return false; }

    void releaseLatched()
    {
        for (Voice& v : voices_) if (v.active && v.latched && !v.key && !v.play) { v.latched = false; v.env.noteOff(); }
    }
    void pushMono(int note)
    {
        popMono(note);
        if (monoCount_ == 16) { std::memmove(monoStack_, monoStack_ + 1, sizeof(int) * 15); --monoCount_; }
        monoStack_[monoCount_++] = note;
    }
    void popMono(int note)
    {
        for (int i = 0; i < monoCount_; ++i)
            if (monoStack_[i] == note) { std::memmove(monoStack_ + i, monoStack_ + i + 1, sizeof(int) * (size_t)(monoCount_ - i - 1)); --monoCount_; return; }
    }

    void killVoice(Voice& v)
    {
        v.active = false; v.key = false; v.latched = false; v.play = false; v.note = -1;
        v.env.reset(); v.job.active = false; v.waiting = false; v.prevOk = v.curOk = v.nextOk = false;
    }

    // ----- (re)starting the pipeline ------------------------------------------------------------------------------
    // On load, an FFT size change or a jump of the playhead, the spectra of frames k and k+1 are rebuilt before any
    // voice sounds. That work is spread over a short span (N/8 samples each, 23 .. 186 ms) like every other job,
    // so a 64K window never lands in one audio block: no CPU spike, only a short silence.
    int quickSpan() const { return clampv(N_ / 8, 256, 8192); }

    void beginRestart(int w)
    {
        wIdx_ = clampv(w, 0, kNumWindows - 1);
        N_ = windowSize(wIdx_); H_ = N_ / 2; nb_ = N_ / 2;
        L2_ = kMinLog2 + wIdx_;
        hopPos_ = 0;
        prevValid_ = false;
        harmKey_[0] = -1.0f;
        maskKey_[0] = -1.0f;
        for (Voice& v : voices_) { v.prevOk = v.curOk = v.nextOk = false; v.job.active = false; v.waiting = false; }
        startAnalysis(frame_, clock_, clock_ + quickSpan());
        restartStage_ = 1;
    }

    void runRestart(int64_t now)
    {
        runAnalysisTo(anaJob_.due(now));
        if (anaJob_.active) return;
        if (restartStage_ == 1) { startAnalysis(frame_ + 1, now, now + quickSpan()); restartStage_ = 2; return; }
        restartStage_ = 0;
        hopPos_ = 0;
        startAnalysis(frame_ + 2, now, now + H_);
        clock_ = now;
        for (Voice& v : voices_) if (v.active) startFrames(v);     // sound from frame k (staggered)
    }

    bool anyAudible() const
    {
        for (const Voice& v : voices_) if (v.active && (v.prevOk || v.curOk) && v.env.level() > 1e-4f) return true;
        return false;
    }

    // ----- playhead -----------------------------------------------------------------------------------------------
    // START and END in either order; the range is at least 16 frames
    void rangeFrames(double& rs, double& rl) const
    {
        const double len = sample_ ? (double)sample_->frames : 1.0;
        const double a = (double)std::min(cur_.start, cur_.end), b = (double)std::max(cur_.start, cur_.end);
        rs = std::floor(a * len);
        if (rs > len - 16.0) rs = std::max(0.0, len - 16.0);
        rl = std::max(16.0, std::floor((b - a) * len));
    }

    void setTravelToStart()
    {
        double rs, rl;
        rangeFrames(rs, rl);
        travel_ = cur_.direction == kRev ? std::max(0.0, rl - (double)N_) : 0.0;
        pingDir_ = 1;
    }

    void advancePlayhead()
    {
        if (cur_.freeze || !sample_) return;
        if (cur_.playhead != kFree && !anyActive()) return;
        double rs, rl;
        rangeFrames(rs, rl);
        const double adv = (double)H_ * (srcRate() / fs_) / (double)cur_.stretch;
        const double nwin = (double)N_;                     // a window reads N source frames
        switch (cur_.direction)
        {
            case kFwd:
                travel_ += adv;
                if (cur_.loop) travel_ = std::fmod(travel_, rl);
                else travel_ = std::min(travel_, rl);         // runs out at END, then silence until a rewind
                break;
            case kRev:
                travel_ -= adv;
                if (cur_.loop) { travel_ = std::fmod(travel_, rl); if (travel_ < 0.0) travel_ += rl; }
                else travel_ = std::max(travel_, -nwin);
                break;
            default:
            {
                const double lim = std::max(0.0, rl - nwin);
                travel_ += adv * (double)pingDir_;
                if (travel_ > lim) { travel_ = 2.0 * lim - travel_; pingDir_ = -1; }
                if (travel_ < 0.0) { travel_ = -travel_; pingDir_ = 1; }
                travel_ = clampv(travel_, 0.0, lim);
                break;
            }
        }
    }

    // ----- shared analysis job --------------------------------------------------------------------------------------
    void startAnalysis(int64_t frame, int64_t t0, int64_t t1)
    {
        anaFrame_ = frame;
        double rs, rl;
        rangeFrames(rs, rl);
        anaStart_ = rs; anaLen_ = rl; anaPos_ = rs + travel_;
        anaLoop_ = cur_.loop || cur_.direction == kPing;
        anaJob_ = Job{ t0, std::max(t1, t0 + 1), anaUnits(), 0, true };
        anaSilent_ = false;
        if (sample_ && sample_->frames > 0)
        {
            double c = anaPos_ + 0.5 * (double)N_;
            if (anaLoop_) c = rs + std::fmod(std::max(0.0, c - rs), rl);
            playFrac_ = (float)clampv(c / (double)sample_->frames, 0.0, 1.0);
        }
        advancePlayhead();
    }

    void runAnalysisTo(int target)
    {
        while (anaJob_.active && anaJob_.done < target)
        {
            if (anaSilent_) { anaJob_.done = anaJob_.total; break; }
            anaStep(anaJob_.done++);
        }
        if (anaJob_.active && anaJob_.done >= anaJob_.total) anaJob_.active = false;
    }

    // Work units, each at most kChunk elements (a 64K window never lands in one audio block):
    //   gather (N/C) | bit reverse (N/C) | FFT stages (log2 N x N/2C) | magnitudes + smooth + harmonics (N/2C)
    //   | per channel: tonal (1 + N/2C), mixers (N/2C + 1), spread (1 + N/2C) | compress + finish (1)
    int chunksN() const { return std::max(1, N_ / kChunk); }
    int chunksB() const { return std::max(1, nb_ / kChunk); }
    int stageUnits() const { return 3 * chunksB() + 3; }
    int anaUnits() const { return 2 * chunksN() + (L2_ + 1) * chunksB() + 2 * stageUnits() + 1; }
    int voiceUnits() const { return chunksB() + chunksN() + L2_ * chunksB(); }
    void binRange(int c, int cB, int& b0, int& b1) const { b0 = (nb_ + 1) * c / cB; b1 = (nb_ + 1) * (c + 1) / cB; }

    void anaStep(int u)
    {
        Spec& S = spec_[slot(anaFrame_)];
        const int cN = chunksN(), cB = chunksB();
        if (u < cN)
        {
            if (u == 0) { gatherBegin(); if (anaSilent_) { S.silent = true; return; } }
            gatherRange(N_ * u / cN, N_ * (u + 1) / cN);
            return;
        }
        u -= cN;
        if (u < cN) { fft_.bitReverseRange(ana_.data(), L2_, N_ * u / cN, N_ * (u + 1) / cN); return; }
        u -= cN;
        if (u < L2_ * cB) { const int c = u % cB; fft_.stageRange(ana_.data(), 1 + u / cB, nb_ * c / cB, nb_ * (c + 1) / cB, false); return; }
        u -= L2_ * cB;
        if (u < cB) { magnitudesRange(S, u, cB); return; }
        u -= cB;
        const int per = stageUnits();
        if (u < 2 * per)
        {
            float* m = u < per ? S.L.data() : S.R.data();
            int w = u % per;
            if (w == 0) { if (fTonal_) prefixSum(m, false); return; }
            w -= 1;
            if (w < cB) { if (fTonal_) tonalChunk(m, w, cB); return; }
            w -= cB;
            if (w < cB) { if (!fMixIdentity_) mixChunk(m, w, cB); return; }
            w -= cB;
            if (w == 0) { if (!fMixIdentity_) mixCopy(m); return; }
            if (w == 1) { if (fSpread_) prefixSum(m, true); return; }
            w -= 2;
            if (fSpread_) spreadChunk(m, w, cB);
            return;
        }
        compressor(S);
        finish(S);
    }

    void gatherBegin()
    {
        const SampleData* s = sample_;
        gSample_ = s;
        if (!s || s->frames < 16) { anaSilent_ = true; return; }
        gLen_ = s->frames;
        gRs_ = (int64_t)anaStart_;
        gRl_ = std::max<int64_t>(16, (int64_t)anaLen_);
        gP_ = (int64_t)std::floor(anaPos_);
        gType_ = cur_.windowType;
        if (!anaLoop_)
        {
            const int64_t end = std::min(gLen_, gRs_ + gRl_);
            if (gP_ >= end || gP_ + N_ <= gRs_) anaSilent_ = true;
        }
    }

    void gatherRange(int i0, int i1)
    {
        const SampleData* s = gSample_;
        const float* wa = winA_[gType_].data();
        const size_t st = (size_t)(kMaxN / N_);
        const float* L = s->L.data();
        const float* R = s->R.empty() ? L : s->R.data();
        const int64_t len = gLen_, rs = gRs_, rl = gRl_;
        Cpx* z = ana_.data();
        if (anaLoop_)
        {
            int64_t r = (gP_ - rs + i0) % rl;
            if (r < 0) r += rl;
            for (int i = i0; i < i1; ++i)
            {
                int64_t idx = rs + r;
                if (idx >= len) idx -= len;
                const float w = wa[(size_t)i * st];
                z[i].re = L[idx] * w; z[i].im = R[idx] * w;
                if (++r == rl) r = 0;
            }
        }
        else
        {
            const int64_t end = std::min(len, rs + rl);
            for (int i = i0; i < i1; ++i)
            {
                const int64_t idx = gP_ + i;
                if (idx < rs || idx >= end) { z[i].re = z[i].im = 0.0f; continue; }
                const float w = wa[(size_t)i * st];
                z[i].re = L[idx] * w; z[i].im = R[idx] * w;
            }
        }
    }

    // The settings one frame's spectral passes use, taken once when its magnitudes begin (a knob moving half-way
    // through a frame must not mix two settings in one pass).
    void captureFrameSettings()
    {
        fGain_ = magGain_[gType_][wIdx_];
        fSmooth_ = prevValid_ ? 0.9f * clampv(cur_.smooth, 0.0f, 1.0f) : 0.0f;
        fHarm_ = cur_.harmOn;
        if (fHarm_) harmPrepare();
        const float tn = clampv(cur_.tonalNoise, -1.0f, 1.0f);
        fTonal_ = cur_.tonalOn && std::fabs(tn) >= 0.005f;
        if (fTonal_)
        {
            const float bw = std::pow(2.0f, -3.585f + 3.585f * clampv(cur_.tnBandwidth, 0.0f, 1.0f));   // 1/12 .. 1 octave
            fTnAbove_ = std::pow(2.0f, bw);
            fTnBelow_ = 1.0f / fTnAbove_;
            fTnTonal_ = tn > 0.0f;
            const float a = std::fabs(tn);
            fTnG_ = fTnTonal_ ? 2.5f * a : 1.0f + 8.0f * (1.0f - a) * (1.0f - a);
        }
        // octave mixer and ratio mix: one weighted sum of moved copies, levelled by sqrt(sum of w^2)
        nMix_ = 0;
        float sw2 = 0.0f;
        auto add = [&](float r, float w) { if (w > 0.001f && nMix_ < kOctaves + kRatios) { mixR_[nMix_] = r; mixW_[nMix_] = w; ++nMix_; sw2 += w * w; } };
        if (cur_.octaveOn) for (int j = 0; j < kOctaves; ++j) add(kOctaveRatio[j], clampv(cur_.octLevel[j], 0.0f, 1.0f));
        else add(1.0f, 1.0f);
        if (cur_.ratioOn) for (int j = 0; j < kRatios; ++j) add(clampv(cur_.ratio[j], 0.125f, 8.0f), clampv(cur_.ratioLevel[j], 0.0f, 1.0f));
        fMixIdentity_ = nMix_ == 1 && mixR_[0] == 1.0f && mixW_[0] >= 0.999f;
        fMixG_ = 1.0f / std::sqrt(std::max(1.0f, sw2));
        const float s = clampv(cur_.spread, 0.0f, 1.0f);
        fSpread_ = cur_.spreadOn && s >= 0.003f;
        fSpreadF_ = std::pow(2.0f, 2.0f * s * s);           // the band reaches up to 2 octaves each way
        fCompress_ = cur_.compressOn ? clampv(cur_.compress, 0.0f, 1.0f) : 0.0f;
    }

    // magnitudes of bins b0 .. b1-1 (chunk c of cB), with SMOOTH and HARMONICS
    void magnitudesRange(Spec& S, int c, int cB)
    {
        if (c == 0) captureFrameSettings();
        int b0, b1;
        binRange(c, cB, b0, b1);
        const bool last = c == cB - 1;
        const Cpx* z = ana_.data();
        float* L = S.L.data();
        float* R = S.R.data();
        const float g = 0.5f * fGain_;
        for (int k = b0; k < b1; ++k)
        {
            if (k == 0 || k == nb_) { L[k] = R[k] = 0.0f; continue; }
            const Cpx a = z[k], b = z[N_ - k];
            const float lr = a.re + b.re, li = a.im - b.im, rr = a.re - b.re, ri = a.im + b.im;
            L[k] = g * std::sqrt(lr * lr + li * li);
            R[k] = g * std::sqrt(rr * rr + ri * ri);
        }
        // SMOOTH: each frame moves only part of the way from the last one (slower, softer spectral motion)
        float* pl = prevL_.data();
        float* pr = prevR_.data();
        const float a = fSmooth_;
        for (int k = b0; k < b1; ++k)
        {
            if (a > 0.0f) { L[k] += (pl[k] - L[k]) * a; R[k] += (pr[k] - R[k]) * a; }
            pl[k] = L[k]; pr[k] = R[k];
        }
        if (fHarm_)
        {
            if (harmDirty_) harmRange(b0, b1);
            const float* m = harmMask_.data();
            for (int k = b0; k < b1; ++k) { L[k] *= m[k]; R[k] *= m[k]; }
        }
        if (last) { prevValid_ = true; harmDirty_ = false; }
    }

    // HARMONICS: keep only the bins near the first COUNT harmonics of BASE (in the sample's own frequencies, so
    // the comb follows the keys after the pitch shift). GAUSS: soft bell-shaped bands; off: hard on / off.
    void harmPrepare()
    {
        const float key[6] = { (float)N_, (float)srcRate(), cur_.harmBaseHz, (float)cur_.harmCount, cur_.harmBwCents, cur_.harmGauss ? 1.0f : 0.0f };
        if (std::memcmp(key, harmKey_, sizeof key) == 0) return;
        std::memcpy(harmKey_, key, sizeof key);
        harmDirty_ = true;
        hF0_ = clampv((double)cur_.harmBaseHz, 10.0, 5000.0);
        hBinHz_ = srcRate() / (double)N_;
        hBwRel_ = std::pow(2.0, clampv((double)cur_.harmBwCents, 1.0, 1200.0) / 1200.0) - 1.0;
        hCount_ = std::max(1, cur_.harmCount);
        hGauss_ = cur_.harmGauss;
    }

    void harmRange(int b0, int b1)
    {
        for (int k = b0; k < b1; ++k)
        {
            const double f = (double)k * hBinHz_;
            const int h = clampv((int)std::lround(f / hF0_), 1, hCount_);   // the nearest of the COUNT harmonics
            const double d = std::fabs(f - (double)h * hF0_);
            const double bw = std::max(hBinHz_ * 0.75, hBwRel_ * (double)h * hF0_);
            harmMask_[(size_t)k] = hGauss_ ? (float)std::exp(-(d / bw) * (d / bw)) : (d <= bw ? 1.0f : 0.0f);
        }
    }

    // a running sum of m (or of m^2) for the local averages below
    void prefixSum(const float* m, bool squares)
    {
        double* P = prefix_.data();
        P[0] = 0.0;
        if (squares) for (int k = 0; k <= nb_; ++k) P[k + 1] = P[k] + (double)m[k] * (double)m[k];
        else for (int k = 0; k <= nb_; ++k) P[k + 1] = P[k] + (double)m[k];
    }

    // TONAL / NOISE: against the local average of the band around each bin (T/N BANDWIDTH), the tones side lifts the
    // peaks out of it (keeps the partials), the noise side caps the peaks at it (keeps the breath, the bow, the room)
    void tonalChunk(float* m, int c, int cB)
    {
        int b0, b1;
        binRange(c, cB, b0, b1);
        const double* P = prefix_.data();
        const float g = fTnG_, lo_ = fTnBelow_, hi_ = fTnAbove_;
        for (int k = std::max(1, b0); k < std::min(nb_, b1); ++k)
        {
            const int lo = std::max(1, (int)((float)k * lo_));
            const int hi = std::min(nb_, (int)((float)k * hi_) + 2);
            const float e = (float)((P[hi] - P[lo]) / (double)(hi - lo));
            if (fTnTonal_) { const float v = m[k] - g * e; m[k] = v > 0.0f ? v : 0.0f; }
            else { const float cap = g * e; m[k] = m[k] < cap ? m[k] : cap; }
        }
    }

    // OCTAVE MIXER + RATIO MIX: the sum of the spectrum moved by each ratio, at its level (into acc_, a chunk at a
    // time, then copied back: every chunk reads the unmoved spectrum)
    void mixChunk(const float* m, int c, int cB)
    {
        int b0, b1;
        binRange(c, cB, b0, b1);
        float* acc = acc_.data();
        float* tmp = tmpM_.data();
        for (int k = b0; k < b1; ++k) acc[k] = 0.0f;
        for (int j = 0; j < nMix_; ++j)
        {
            moveBinsRange(m, tmp, nb_, mixR_[j], 0.0f, b0, b1);
            const float w = mixW_[j];
            for (int k = b0; k < b1; ++k) acc[k] += w * tmp[k];
        }
    }
    void mixCopy(float* m)
    {
        const float g = fMixG_;
        const float* acc = acc_.data();
        for (int k = 0; k <= nb_; ++k) m[k] = acc[k] * g;
    }

    // SPREAD: every bin becomes the power average of a band around it whose width grows with the knob: tones turn
    // into choirs, then into coloured noise
    void spreadChunk(float* m, int c, int cB)
    {
        int b0, b1;
        binRange(c, cB, b0, b1);
        const double* P = prefix_.data();
        const float f = fSpreadF_, inv = 1.0f / f;
        for (int k = std::max(1, b0); k < std::min(nb_, b1); ++k)
        {
            const int lo = std::max(1, (int)((float)k * inv));
            int hi = std::min(nb_, (int)((float)k * f) + 1);
            if (hi <= lo) hi = lo + 1;
            m[k] = (float)std::sqrt((P[hi] - P[lo]) / (double)(hi - lo));
        }
    }

    // COMPRESS: each frame's level pulled towards the running average (quiet passages come up, loud ones down)
    void compressor(Spec& S)
    {
        if (fCompress_ < 0.01f) return;
        double sum = 0.0;
        const float* L = S.L.data();
        const float* R = S.R.data();
        for (int k = 1; k < nb_; ++k) sum += (double)L[k] * L[k] + (double)R[k] * R[k];
        const double rms = std::sqrt(sum / (2.0 * nb_));
        if (rms < 1e-9) return;
        compAvg_ = compAvg_ <= 0.0 ? rms : 0.93 * compAvg_ + 0.07 * rms;
        if (rms < compAvg_ * 1e-4) return;
        const float g = clampv((float)std::pow(compAvg_ / rms, (double)fCompress_), 0.1f, 10.0f);
        for (int k = 0; k <= nb_; ++k) { S.L[(size_t)k] *= g; S.R[(size_t)k] *= g; }
    }

    void finish(Spec& S)
    {
        float mx = 0.0f;
        for (int k = 1; k < nb_; ++k) mx = std::max(mx, std::max(S.L[(size_t)k], S.R[(size_t)k]));
        S.silent = !(mx > 1e-7f);
    }

    // ----- voices ---------------------------------------------------------------------------------------------------
    void startVoice(Voice& v, int note, float vel)
    {
        const bool fresh = !v.active;
        v.note = note; v.vel = vel; v.key = true; v.latched = false; v.play = false; v.age = ++ageCounter_;
        if (fresh) { v.env.reset(); v.active = true; v.prevOk = v.curOk = v.nextOk = false; v.job.active = false; if (wIdx_ >= 0 && restartStage_ == 0) startFrames(v); }
        v.env.noteOn();
    }

    // A voice that was silent: build the current frame quickly if the hop leaves time (case A), else the next one
    // (case B), else wait for the next boundary. Voices starting together are staggered by half a span each.
    void startFrames(Voice& v)
    {
        const int d = quickSpan();
        int busy = 0;
        for (const Voice& o : voices_) if (&o != &v && o.active && o.job.active && o.jobFrame == frame_) ++busy;
        const int start = busy * d / 2;
        const int remaining = H_ - hopPos_;
        v.waiting = false;
        if (remaining >= start + d + d / 2) startVoiceJob(v, frame_, clock_ + start, clock_ + start + d);
        else if (remaining >= d) startVoiceJob(v, frame_ + 1, clock_, clock_ + remaining);
        else { v.job.active = false; v.waiting = true; }
    }

    void startVoiceJob(Voice& v, int64_t frame, int64_t t0, int64_t t1)
    {
        v.jobFrame = frame;
        v.job = Job{ t0, std::max(t1, t0 + 1), voiceUnits(), 0, true };
        v.jobSilent = false;
    }

    void runVoiceTo(Voice& v, int target)
    {
        while (v.job.active && v.job.done < target)
        {
            if (v.jobSilent) { v.job.done = v.job.total; break; }
            voiceStep(v, v.job.done++);
        }
        if (v.job.active && v.job.done >= v.job.total)
        {
            v.job.active = false;
            if (v.jobFrame == frame_)          // a new voice's current frame: sound from now on
            {
                std::swap(v.ci, v.wi);
                v.curOk = !v.jobSilent;
                v.prevOk = false;
                startVoiceJob(v, frame_ + 1, clock_, clock_ + (H_ - hopPos_));
            }
            else v.nextOk = !v.jobSilent;       // frame k+1: rotates in at the boundary
        }
    }

    // Work units: spectrum prep (N/2C: pitch, shift, masks, random phases) | bit reverse (N/C) | inverse stages
    void voiceStep(Voice& v, int u)
    {
        Cpx* z = v.buf[v.wi];
        const int cN = chunksN(), cB = chunksB();
        if (u < cB)
        {
            if (u == 0 && !voiceBegin(v, z)) return;
            voicePrep(v, z, u, std::max(1, nb_ * u / cB), std::min(nb_, nb_ * (u + 1) / cB));
            return;
        }
        u -= cB;
        if (u < cN) { fft_.bitReverseRange(z, L2_, N_ * u / cN, N_ * (u + 1) / cN); return; }
        u -= cN;
        const int c = u % cB;
        fft_.stageRange(z, 1 + u / cB, nb_ * c / cB, nb_ * (c + 1) / cB, true);
    }

    bool voiceBegin(Voice& v, Cpx* z)
    {
        const Spec& S = spec_[slot(v.jobFrame)];
        if (S.silent) { v.jobSilent = true; return false; }
        // pitch: the key against ROOT KEY (KEYTRACK), PITCH SHIFT, bend; the sample's rate against the host's
        const float semis = (cur_.keytrack ? v.glide - cur_.rootNote : 0.0f) + (cur_.pitchOn ? cur_.pitchSemis : 0.0f) + bend_ * cur_.bendRange;
        v.pr = clampv((float)(std::pow(2.0, (double)semis / 12.0) * srcRate() / fs_), 1.0f / 64.0f, 64.0f);
        const float binHz = (float)(fs_ / (double)N_);
        v.psh = cur_.shiftOn ? cur_.freqShiftHz / binHz : 0.0f;
        v.pbeat = 0.5f * clampv(cur_.binauralHz, 0.0f, 50.0f) / binHz;
        updateMaskKey();
        z[0] = { 0.0f, 0.0f };
        z[nb_] = { 0.0f, 0.0f };
        return true;
    }

    // bins k0 .. k1-1 of the voice's next frame: moved, filtered, given random phases, packed for the inverse FFT
    void voicePrep(Voice& v, Cpx* z, int chunk, int k0, int k1)
    {
        const Spec& S = spec_[slot(v.jobFrame)];
        float* A = tmpA_.data();
        float* B = tmpB_.data();
        moveBinsRange(S.L.data(), A, nb_, v.pr, v.psh + v.pbeat, k0, k1);
        moveBinsRange(S.R.data(), B, nb_, v.pr, v.psh - v.pbeat, k0, k1);
        if (!maskIdentity_)
        {
            if (maskChunkGen_[chunk] != maskGen_) { maskRange(k0, k1); maskChunkGen_[chunk] = maskGen_; }
            const float* fm = outMask_.data();
            for (int k = k0; k < k1; ++k) { A[k] *= fm[k]; B[k] *= fm[k]; }
        }
        // random phases; WIDTH sets how the right channel's phase relates to the left one's
        const int wmode = cur_.width;
        const uint32_t mask = kPhaseSize - 1;
        uint32_t rs = v.rng;
        for (int k = k0; k < k1; ++k)
        {
            const uint32_t x = xrand(rs);
            const uint32_t iL = x & mask;
            const uint32_t iR = wmode == kMono ? iL : (wmode == kWide ? ((iL + ((x >> 12) & 1023u) + kPhaseSize - 512u) & mask) : ((x >> 18) & mask));
            const Cpx pl = phase_[iL], pr = phase_[iR];
            const float al = A[k], ar = B[k];
            z[k].re = al * pl.re - ar * pr.im;
            z[k].im = al * pl.im + ar * pr.re;
            z[N_ - k].re = al * pl.re + ar * pr.im;
            z[N_ - k].im = -al * pl.im + ar * pr.re;
        }
        v.rng = rs;
    }

    // FILTER (low / high cut with 48 dB / octave shoulders, DAMP, STOP BAND) x FREE FILTER on the output
    // frequencies. When a setting changes the mask is rebuilt a chunk at a time, as the voices reach each chunk.
    void updateMaskKey()
    {
        float key[8 + kFFBands];
        key[0] = (float)N_; key[1] = (float)fs_;
        key[2] = cur_.filterOn ? 1.0f : 0.0f; key[3] = cur_.lowCutHz; key[4] = cur_.highCutHz; key[5] = cur_.damp;
        key[6] = cur_.stopBand ? 1.0f : 0.0f; key[7] = cur_.ffOn ? 1.0f : 0.0f;
        for (int b = 0; b < kFFBands; ++b) key[8 + b] = cur_.ffDb[b];
        if (std::memcmp(key, maskKey_, sizeof key) == 0) return;
        std::memcpy(maskKey_, key, sizeof key);
        mFilt_ = cur_.filterOn && (cur_.lowCutHz > 20.5f || cur_.highCutHz < 19999.0f || cur_.damp > 0.001f || cur_.stopBand);
        mFF_ = false;
        if (cur_.ffOn)
            for (int b = 0; b < kFFBands; ++b)
            {
                const float db = clampv(cur_.ffDb[b], -60.0f, 24.0f);
                mFFg_[b] = std::pow(10.0f, db / 20.0f);
                if (std::fabs(db) > 0.05f) mFF_ = true;
            }
        mLc_ = std::max(1.0f, cur_.lowCutHz); mHc_ = std::max(1.0f, cur_.highCutHz);
        mDamp_ = 30.0f * clampv(cur_.damp, 0.0f, 1.0f);
        mStop_ = cur_.stopBand;
        maskIdentity_ = !mFilt_ && !mFF_;
        ++maskGen_;
    }

    void maskRange(int k0, int k1)
    {
        const float binHz = (float)(fs_ / (double)N_), invNyq = (float)(2.0 / fs_);
        float* out = outMask_.data();
        int j = 0;
        for (int k = k0; k < k1; ++k)
        {
            const float f = std::max(1.0f, (float)k * binHz);
            float g = 1.0f;
            if (mFilt_)
            {
                const float a = mLc_ / f, b = f / mHc_;
                const float a2 = a * a, b2 = b * b, a4 = a2 * a2, b4 = b2 * b2;
                float bp = 1.0f / ((1.0f + a4 * a4) * (1.0f + b4 * b4));
                if (mStop_) bp = 1.0f - bp;
                const float q = f * invNyq;
                g = bp / (1.0f + mDamp_ * q * q);
            }
            if (mFF_)
            {
                while (j < kFFBands - 1 && f >= ffCentreHz(j + 1)) ++j;
                float fg;
                if (f <= ffCentreHz(0)) fg = mFFg_[0];
                else if (j >= kFFBands - 1) fg = mFFg_[kFFBands - 1];
                else { const float c0 = ffCentreHz(j), c1 = ffCentreHz(j + 1); fg = mFFg_[j] + (mFFg_[j + 1] - mFFg_[j]) * ((f - c0) / (c1 - c0)); }
                g *= fg;
            }
            out[k] = g;
        }
    }

    // ----- scheduling ----------------------------------------------------------------------------------------------
    void runJobs(int64_t now)
    {
        runAnalysisTo(anaJob_.due(now));
        for (Voice& v : voices_)
        {
            if (!v.active) continue;
            for (int guard = 0; guard < 3 && v.job.active; ++guard)
            {
                const int64_t f = v.jobFrame;
                runVoiceTo(v, v.job.due(now));
                if (v.jobFrame == f) break;                     // no follow-on job was started
            }
        }
    }

    void boundary()
    {
        // everything due at this boundary must be finished
        runAnalysisTo(anaJob_.total);
        for (Voice& v : voices_)
        {
            if (!v.active) continue;
            for (int guard = 0; guard < 3 && v.job.active; ++guard) runVoiceTo(v, v.job.total);
        }
        ++frame_;
        hopPos_ = 0;
        startAnalysis(frame_ + 2, clock_, clock_ + H_);
        for (Voice& v : voices_)
        {
            if (!v.active) continue;
            if (v.waiting) { v.prevOk = v.curOk = false; startFrames(v); continue; }
            if (v.jobFrame == frame_)          // frame k+1 (now k) is ready: rotate
            {
                const int oldPrev = v.pi;
                v.pi = v.ci; v.prevOk = v.curOk;
                v.ci = v.wi; v.curOk = v.nextOk;
                v.wi = oldPrev;
                v.nextOk = false;
            }
            else { v.prevOk = v.curOk = false; }
            // voices start their frames at staggered times, so their heavy first steps never share an audio block
            const int vi = (int)(&v - voices_);
            startVoiceJob(v, frame_ + 1, clock_ + (int64_t)H_ * (vi + 1) / (2 * kMaxVoices), clock_ + H_);
        }
    }

    void render(float* L, float* R, int n)
    {
        const float* ws = winS_[wIdx_].data();
        for (Voice& v : voices_)
        {
            if (!v.active) continue;
            const Cpx* prev = v.prevOk ? v.buf[v.pi] + H_ : nullptr;
            const Cpx* cur = v.curOk ? v.buf[v.ci] : nullptr;
            const float* wp = ws + H_;
            for (int i = 0; i < n; ++i)
            {
                const int t = hopPos_ + i;
                float l = 0.0f, r = 0.0f;
                if (prev) { const float w = wp[t]; l += prev[t].re * w; r += prev[t].im * w; }
                if (cur) { const float w = ws[t]; l += cur[t].re * w; r += cur[t].im * w; }
                const float g = v.env.process() * v.vel;
                L[i] += l * g;
                R[i] += r * g;
            }
            if (!v.env.isActive()) killVoice(v);
        }
    }

    // ----- state ----------------------------------------------------------------------------------------------------
    SteppedFFT fft_;
    std::vector<float> winA_[kNumWinTypes], winS_[kNumWindows];
    float magGain_[kNumWinTypes][kNumWindows] = {};
    Cpx phase_[kPhaseSize];
    double fs_ = 48000.0;
    bool fsSet_ = false, needPrime_ = true, restartReq_ = false, playOn_ = false;
    int restartStage_ = 0;
    float envA_ = -1.0f, envR_ = -1.0f;
    int wIdx_ = -1, N_ = 1024, H_ = 512, nb_ = 512, L2_ = 10;
    int64_t clock_ = 0, frame_ = 0;
    int hopPos_ = 0;
    float fade_ = 0.0f;
    Settings cur_;
    const SampleData* sample_ = nullptr;

    Spec spec_[3];
    std::vector<float> prevL_, prevR_;
    bool prevValid_ = false;
    std::vector<Cpx> ana_;
    Job anaJob_;
    int64_t anaFrame_ = 0;
    double anaStart_ = 0.0, anaLen_ = 1.0, anaPos_ = 0.0;
    bool anaLoop_ = true, anaSilent_ = false;
    float playFrac_ = 0.0f;
    const SampleData* gSample_ = nullptr;
    int64_t gLen_ = 0, gRs_ = 0, gRl_ = 16, gP_ = 0;
    int gType_ = 0;
    // this frame's spectral settings (captureFrameSettings)
    float fGain_ = 1.0f, fSmooth_ = 0.0f;
    bool fHarm_ = false, fTonal_ = false, fTnTonal_ = true, fMixIdentity_ = true, fSpread_ = false;
    float fTnG_ = 1.0f, fTnBelow_ = 0.84f, fTnAbove_ = 1.19f, fMixG_ = 1.0f, fSpreadF_ = 1.0f, fCompress_ = 0.0f;
    float mixR_[kOctaves + kRatios] = {}, mixW_[kOctaves + kRatios] = {};
    int nMix_ = 0;
    // harmonics mask
    float harmKey_[6] = { -1.0f };
    bool harmDirty_ = false, hGauss_ = true;
    double hF0_ = 261.63, hBinHz_ = 1.0, hBwRel_ = 0.02;
    int hCount_ = 12;
    // output mask (filter x free filter)
    float maskKey_[8 + kFFBands] = { -1.0f };
    int maskGen_ = 0, maskChunkGen_[kMaxChunks];
    bool maskIdentity_ = true, mFilt_ = false, mFF_ = false, mStop_ = false;
    float mLc_ = 20.0f, mHc_ = 20000.0f, mDamp_ = 0.0f, mFFg_[kFFBands] = { 1, 1, 1, 1, 1, 1, 1, 1 };

    std::vector<float> tmpA_, tmpB_, tmpM_, acc_;
    std::vector<double> prefix_;
    std::vector<float> harmMask_, outMask_;
    double compAvg_ = 0.0;

    double travel_ = 0.0;
    int pingDir_ = 1;

    Voice voices_[kMaxVoices];
    std::vector<Cpx> voiceMem_;
    int64_t ageCounter_ = 0;
    int monoStack_[16] = {};
    int monoCount_ = 0;
    bool sustainPedal_ = false;
    float bend_ = 0.0f;
};

}  // namespace strn
