// dsp_test.cpp - offline checks for Strain's engine (FFT, level, pitch, every window size, every stage, stability,
// CPU). Built and run by tools/run_tests.py.
#include "../src/stretch_engine.h"

#include <chrono>
#include <cstdio>
#include <random>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

using namespace strn;

static double goertzel(const std::vector<float>& x, size_t from, size_t n, double f, double fs)
{
    const double w = 2.0 * kPi * f / fs, c = 2.0 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (size_t i = from; i < from + n && i < x.size(); ++i) { const double s = x[i] + c * s1 - s2; s2 = s1; s1 = s; }
    return std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - c * s1 * s2)) / (double)n;
}

static double rms(const std::vector<float>& x, size_t from, size_t n)
{
    double s = 0;
    for (size_t i = from; i < from + n && i < x.size(); ++i) s += (double)x[i] * x[i];
    return std::sqrt(s / (double)n);
}

static SampleData* sineSample(double f, double fs, double sec, double amp = 0.5)
{
    SampleData* s = new SampleData();
    const int n = (int)(fs * sec);
    s->L.resize((size_t)n); s->R.resize((size_t)n);
    for (int i = 0; i < n; ++i) { const float v = (float)(amp * std::sin(2.0 * kPi * f * i / fs)); s->L[(size_t)i] = v; s->R[(size_t)i] = v; }
    s->frames = n; s->rate = (float)fs; s->name = "sine";
    return s;
}

static SampleData* noiseSample(double fs, double sec, double amp)
{
    SampleData* s = new SampleData();
    const int n = (int)(fs * sec);
    std::mt19937 rng(7);
    std::normal_distribution<float> nd(0.0f, (float)amp);
    s->L.resize((size_t)n); s->R.resize((size_t)n);
    for (int i = 0; i < n; ++i) { s->L[(size_t)i] = nd(rng); s->R[(size_t)i] = nd(rng); }
    s->frames = n; s->rate = (float)fs; s->name = "noise";
    return s;
}

struct Render { std::vector<float> L, R; double sec = 0; };

// render `sec` seconds; note on at 0 (if note >= 0), off at offSec; random block sizes 32..512
static Render run(Engine& e, double fs, double sec, int note, double offSec, unsigned seed = 1, bool randomBlocks = true)
{
    Render r;
    const size_t n = (size_t)(fs * sec);
    r.L.assign(n, 0.0f); r.R.assign(n, 0.0f);
    std::mt19937 rng(seed);
    size_t pos = 0;
    bool on = false, off = false;
    const auto t0 = std::chrono::steady_clock::now();
    while (pos < n)
    {
        if (note >= 0 && !on) { e.noteOn(note, 100); on = true; }
        if (note >= 0 && !off && (double)pos >= offSec * fs) { e.noteOff(note); off = true; }
        int bs = randomBlocks ? 32 + (int)(rng() % 481) : 256;
        bs = (int)std::min<size_t>((size_t)bs, n - pos);
        e.process(r.L.data() + pos, r.R.data() + pos, bs);
        pos += (size_t)bs;
    }
    r.sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return r;
}

static bool finiteAndBounded(const Render& r)
{
    for (size_t i = 0; i < r.L.size(); ++i)
        if (!std::isfinite(r.L[i]) || !std::isfinite(r.R[i]) || std::fabs(r.L[i]) > 1.0001f || std::fabs(r.R[i]) > 1.0001f) return false;
    return true;
}

int main()
{
    // --- FFT against a direct DFT ----------------------------------------------------------------------------------
    {
        SteppedFFT fft; fft.init();
        for (int n : { 16, 1024 })
        {
            std::vector<Cpx> x((size_t)n), y;
            std::mt19937 rng(3);
            std::uniform_real_distribution<float> u(-1, 1);
            for (auto& c : x) c = { u(rng), u(rng) };
            y = x;
            fft.transform(y.data(), n, false);
            double err = 0;
            for (int k = 0; k < n; k += (n > 64 ? 37 : 1))
            {
                double re = 0, im = 0;
                for (int t = 0; t < n; ++t)
                {
                    const double a = -2.0 * kPi * (double)k * t / n;
                    re += x[(size_t)t].re * std::cos(a) - x[(size_t)t].im * std::sin(a);
                    im += x[(size_t)t].re * std::sin(a) + x[(size_t)t].im * std::cos(a);
                }
                err = std::max(err, std::hypot(re - y[(size_t)k].re, im - y[(size_t)k].im));
            }
            CHECK(err < 1e-3 * n, "FFT n=%d error %g", n, err);
            fft.transform(y.data(), n, true);
            double e2 = 0;
            for (int t = 0; t < n; ++t) e2 = std::max(e2, (double)std::hypot(y[(size_t)t].re / n - x[(size_t)t].re, y[(size_t)t].im / n - x[(size_t)t].im));
            CHECK(e2 < 1e-4, "inverse FFT n=%d error %g", n, e2);
        }
    }

    const double fs = 48000.0;
    Engine* e = new Engine();
    e->setHostRate(fs);

    // --- level and pitch: a 440 Hz sine played at its root (A4 = 69) -------------------------------------------------
    {
        SampleData* s = sineSample(440.0, fs, 4.0);
        e->setSample(s);
        Settings st; st.rootNote = 69; st.attackMs = 5; st.releaseMs = 50; st.velocity = kVelOff; st.window = 3;
        e->set(st);
        Render r = run(*e, fs, 3.0, 69, 2.5);
        CHECK(finiteAndBounded(r), "sine render finite");
        const double g440 = goertzel(r.L, 48000, 48000, 440.0, fs), g466 = goertzel(r.L, 48000, 48000, 466.2, fs);
        const double lev = rms(r.L, 48000, 48000);
        std::printf("  sine 440 @ root: rms %.3f (input %.3f), 440 Hz %.4f vs 466 Hz %.4f\n", lev, 0.5 / std::sqrt(2.0), g440, g466);
        CHECK(g440 > 10.0 * g466, "pitch stays at 440 Hz");
        CHECK(lev > 0.15 && lev < 0.6, "level near the input's (%.3f)", lev);
        CHECK(rms(r.L, (size_t)(2.95 * fs), 2000) < 1e-3, "silent after release (%.5f)", rms(r.L, (size_t)(2.95 * fs), 2000));
        // an octave up from the key
        Render r2 = run(*e, fs, 2.0, 81, 1.8);
        const double g880 = goertzel(r2.L, 48000, 24000, 880.0, fs), g440b = goertzel(r2.L, 48000, 24000, 440.0, fs);
        CHECK(g880 > 10.0 * g440b, "key +12 plays 880 Hz (%.4f vs %.4f)", g880, g440b);
        // sample at 44.1 kHz on a 48 kHz host: still 440 Hz
        SampleData* s441 = sineSample(440.0, 44100.0, 4.0);
        e->setSample(s441);
        Render r3 = run(*e, fs, 3.0, 69, 2.8);
        {
            double num = 0, den = 0;
            for (double f = 400; f <= 480; f += 1) { const double g = goertzel(r3.L, 24000, 96000, f, fs); num += f * g * g; den += g * g; }
            const double centroid = num / den;
            std::printf("  44.1 kHz sample on a 48 kHz host: centroid %.1f Hz\n", centroid);
            CHECK(std::fabs(centroid - 440.0) < 3.0, "44.1 kHz sample stays at pitch (%.1f Hz)", centroid);
        }
        e->setSample(s);
        delete s441;
        // KEYTRACK off: every key at the root's pitch
        st.keytrack = false; e->set(st);
        Render r4 = run(*e, fs, 2.0, 60, 1.8);
        CHECK(goertzel(r4.L, 48000, 24000, 440.0, fs) > 10.0 * goertzel(r4.L, 48000, 24000, 261.6, fs), "KEYTRACK off plays the root pitch");
        st.keytrack = true; e->set(st);
        // PITCH SHIFT +12, and its stage switch
        st.pitchSemis = 12.0f; e->set(st);
        Render rp = run(*e, fs, 2.0, 69, 1.8);
        CHECK(goertzel(rp.L, 48000, 24000, 880.0, fs) > 10.0 * goertzel(rp.L, 48000, 24000, 440.0, fs), "PITCH SHIFT +12 plays 880 Hz");
        st.pitchOn = false; e->set(st);
        Render rp2 = run(*e, fs, 2.0, 69, 1.8);
        CHECK(goertzel(rp2.L, 48000, 24000, 440.0, fs) > 10.0 * goertzel(rp2.L, 48000, 24000, 880.0, fs), "PITCH switched off: back at 440 Hz");
        st.pitchOn = true; st.pitchSemis = 0.0f; e->set(st);
        // BINAURAL 8 Hz: left 444, right 436
        st.binauralHz = 8.0f; st.window = 5; e->set(st);
        Render rb = run(*e, fs, 3.0, 69, 2.8);
        {
            auto cen = [&](const std::vector<float>& x) { double num = 0, den = 0; for (double f = 420; f <= 460; f += 0.5) { const double g = goertzel(x, 24000, 96000, f, fs); num += f * g * g; den += g * g; } return num / den; };
            const double cl = cen(rb.L), cr = cen(rb.R);
            std::printf("  binaural 8 Hz: left %.1f Hz, right %.1f Hz\n", cl, cr);
            CHECK(cl - cr > 5.0 && cl - cr < 11.0, "BINAURAL splits L and R by about 8 Hz (%.1f)", cl - cr);
        }
        st.binauralHz = 0.0f; st.window = 3; e->set(st);
        // FREQ SHIFT +200 Hz
        st.freqShiftHz = 200; e->set(st);
        Render r5 = run(*e, fs, 2.0, 69, 1.8);
        CHECK(goertzel(r5.L, 48000, 24000, 640.0, fs) > 5.0 * goertzel(r5.L, 48000, 24000, 440.0, fs), "FREQ SHIFT moves 440 to 640");
        st.freqShiftHz = 0; e->set(st);
        // OCTAVE MIXER: +1 adds 880, -1 adds 220, the switch takes them out
        st.octLevel[4] = 1.0f; e->set(st);
        Render r6 = run(*e, fs, 2.0, 69, 1.8);
        CHECK(goertzel(r6.L, 48000, 24000, 880.0, fs) > 0.2 * goertzel(r6.L, 48000, 24000, 440.0, fs), "OCTAVE +1 adds 880 Hz");
        st.octLevel[4] = 0.0f; st.octLevel[2] = 1.0f; e->set(st);
        Render r7 = run(*e, fs, 2.0, 69, 1.8);
        CHECK(goertzel(r7.L, 48000, 24000, 220.0, fs) > 0.2 * goertzel(r7.L, 48000, 24000, 440.0, fs), "OCTAVE -1 adds 220 Hz");
        st.octaveOn = false; e->set(st);
        Render r7b = run(*e, fs, 2.0, 69, 1.8);
        CHECK(goertzel(r7b.L, 48000, 24000, 220.0, fs) < 0.05 * goertzel(r7b.L, 48000, 24000, 440.0, fs), "OCTAVE switched off: no 220 Hz");
        st.octaveOn = true; st.octLevel[2] = 0.0f;
        // RATIO MIX: ratio 1.5 adds 660
        st.ratioOn = true; st.ratioLevel[1] = 1.0f; e->set(st);
        Render r8 = run(*e, fs, 2.0, 69, 1.8);
        CHECK(goertzel(r8.L, 48000, 24000, 660.0, fs) > 0.2 * goertzel(r8.L, 48000, 24000, 440.0, fs), "RATIO 1.5 adds 660 Hz");
        st.ratioOn = false; st.ratioLevel[1] = 0.0f;
        // FREE FILTER: -30 dB at 500 Hz (the bands around 440) takes most of it away
        Render r9a = run(*e, fs, 2.0, 69, 1.8);
        st.ffOn = true; st.ffDb[2] = -30.0f; st.ffDb[3] = -30.0f; e->set(st);
        Render r9 = run(*e, fs, 2.0, 69, 1.8);
        CHECK(rms(r9.L, 48000, 24000) < 0.1 * rms(r9a.L, 48000, 24000), "FREE FILTER cuts 440 Hz (%.4f vs %.4f)", rms(r9.L, 48000, 24000), rms(r9a.L, 48000, 24000));
        st.ffOn = false; st.ffDb[2] = st.ffDb[3] = 0.0f;
        // FILTER: STOP BAND around 440 removes it; LOW CUT at 2 kHz too
        st.lowCutHz = 300; st.highCutHz = 600; st.stopBand = true; e->set(st);
        Render r10 = run(*e, fs, 2.0, 69, 1.8);
        CHECK(rms(r10.L, 48000, 24000) < 0.2 * rms(r9a.L, 48000, 24000), "STOP BAND 300..600 Hz removes 440");
        st.stopBand = false; st.lowCutHz = 2000; st.highCutHz = 20000; e->set(st);
        Render r11 = run(*e, fs, 2.0, 69, 1.8);
        CHECK(rms(r11.L, 48000, 24000) < 0.05 * rms(r9a.L, 48000, 24000), "LOW CUT 2 kHz removes 440");
        st.filterOn = false; e->set(st);
        Render r12 = run(*e, fs, 2.0, 69, 1.8);
        CHECK(rms(r12.L, 48000, 24000) > 0.7 * rms(r9a.L, 48000, 24000), "FILTER switched off lets it through");
        st.filterOn = true; st.lowCutHz = 20; e->set(st);
        e->allNotesOff();
        run(*e, fs, 0.3, -1, 0);
        delete s;
    }

    // --- noise keeps its level through the stretch ----------------------------------------------------------------
    SampleData* noise = noiseSample(fs, 6.0, 0.2);
    {
        e->setSample(noise);
        Settings st; st.rootNote = 60; st.attackMs = 5; st.releaseMs = 50; st.velocity = kVelOff; st.window = 4;
        for (int t = 0; t < kNumWinTypes; ++t)
        {
            st.windowType = t;
            e->set(st);
            Render r = run(*e, fs, 3.0, 60, 2.8);
            const double lev = rms(r.L, 48000, 48000);
            std::printf("  window type %d: noise 0.200 rms -> %.3f\n", t, lev);
            CHECK(lev > 0.12 && lev < 0.3, "window type %d: noise level kept (%.3f)", t, lev);
            CHECK(finiteAndBounded(r), "noise render finite");
        }
    }

    // --- every window size, an 8-note chord, every stage on, random blocks: finite, bounded, CPU ------------------
    {
        Settings st; st.rootNote = 60; st.attackMs = 20; st.releaseMs = 300; st.window = 0;
        for (int w = 0; w < kNumWindows; ++w)
        {
            for (int variant = 0; variant < 3; ++variant)
            {
                st.window = w;
                st.windowType = (w + variant) % kNumWinTypes;
                st.tonalNoise = variant == 1 ? 0.6f : (variant == 2 ? -0.7f : 0.0f);
                st.tnBandwidth = 0.3f * variant;
                st.harmOn = variant != 0; st.harmGauss = variant == 1; st.harmCount = 20;
                for (int j = 0; j < kOctaves; ++j) st.octLevel[j] = (j == 3 || (j + variant) % 3 == 0) ? 0.8f : 0.0f;
                st.ratioOn = variant != 1; for (int j = 0; j < kRatios; ++j) st.ratioLevel[j] = 0.3f;
                st.spread = variant == 2 ? 0.8f : 0.2f;
                st.compress = 0.5f; st.smooth = variant == 1 ? 0.7f : 0.0f; st.binauralHz = variant == 2 ? 3.0f : 0.0f;
                st.lowCutHz = 80; st.highCutHz = 9000; st.damp = 0.3f; st.freqShiftHz = variant == 2 ? -150.0f : 30.0f;
                st.ffOn = variant != 0; for (int b = 0; b < kFFBands; ++b) st.ffDb[b] = (float)(b * 3 - 12);
                st.pitchSemis = variant == 1 ? 7.0f : 0.0f;
                st.width = variant; st.direction = variant; st.stretch = variant == 0 ? 3.0f : 200.0f;
                st.loop = variant != 2; st.mono = false;
                e->set(st);
                const double sec = 2.5;
                std::vector<float> L((size_t)(fs * sec)), R((size_t)(fs * sec));
                std::mt19937 rng((unsigned)(w * 10 + variant));
                size_t pos = 0;
                const auto t0 = std::chrono::steady_clock::now();
                int k = 0;
                bool rewound = false;
                double worst = 0.0;
                while (pos < L.size())
                {
                    if (k < 8 && pos >= (size_t)k * 2400) { e->noteOn(48 + 3 * k, 60 + 8 * k); ++k; }
                    if (pos >= (size_t)(2.0 * fs) && k == 8) { e->allNotesOff(); ++k; }
                    if (pos >= (size_t)(1.0 * fs) && !rewound) { e->rewind(); rewound = true; }
                    const int bs = (int)std::min<size_t>((size_t)(32 + rng() % 481), L.size() - pos);
                    const auto b0 = std::chrono::steady_clock::now();
                    e->process(L.data() + pos, R.data() + pos, bs);
                    const double bt = std::chrono::duration<double>(std::chrono::steady_clock::now() - b0).count();
                    worst = std::max(worst, bt / ((double)bs / fs) * 100.0);
                    pos += (size_t)bs;
                }
                const double cpu = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / sec * 100.0;
                Render r; r.L.swap(L); r.R.swap(R);
                CHECK(finiteAndBounded(r), "window %d variant %d finite", w, variant);
                CHECK(rms(r.L, (size_t)(0.6 * fs), (size_t)(1.2 * fs)) > 1e-3 || variant == 2, "window %d variant %d sounds", w, variant);
                if (variant == 0) std::printf("  window %5d: 8 voices %.2f %% of one x86 core, worst block %.1f %%\n", windowSize(w), cpu, worst);
                run(*e, fs, 0.5, -1, 0);
            }
        }
    }

    // --- held playhead does not move without notes; freeze; sample swap while playing ---------------------------
    {
        Settings st; st.rootNote = 60; st.window = 2; st.attackMs = 5; st.releaseMs = 20; st.playhead = kRetrig;
        e->set(st);
        SampleData* s2 = sineSample(330.0, fs, 2.0);
        e->noteOn(60, 100);
        std::vector<float> L(4800), R(4800);
        for (int i = 0; i < 20; ++i) { e->process(L.data(), R.data(), 240); if (i == 10) e->setSample(s2); }
        Render r = run(*e, fs, 1.0, -1, 0);
        CHECK(finiteAndBounded(r), "sample swap while playing");
        e->allNotesOff();
        run(*e, fs, 0.3, -1, 0);
        e->setSample(noise);
        delete s2;
        // the engine still runs after reset() and with no sample
        e->reset();
        e->setSample(nullptr);
        Render r2 = run(*e, fs, 0.5, 60, 0.3);
        CHECK(finiteAndBounded(r2) && rms(r2.L, 0, r2.L.size()) == 0.0, "no sample: silence");
    }

    // --- fallback tone, mono legato, sustain ------------------------------------------------------------------------
    {
        SampleData* fb = makeFallbackSample();
        e->setSample(fb);
        Settings st; st.window = 4; st.mono = true; st.attackMs = 10; st.releaseMs = 100;
        e->set(st);
        e->noteOn(60, 100); e->noteOn(64, 100); e->noteOff(64);
        Render r = run(*e, fs, 1.0, -1, 0);
        CHECK(rms(r.L, 24000, 24000) > 1e-3 && finiteAndBounded(r), "mono legato sounds");
        CHECK(e->activeVoices() == 1, "mono uses one voice (%d)", e->activeVoices());
        e->noteOff(60);
        st.mono = false; e->set(st);
        run(*e, fs, 0.5, -1, 0);
        // the sustain pedal holds a released note
        e->setSustainPedal(true);
        e->noteOn(62, 100); e->noteOff(62);
        run(*e, fs, 0.5, -1, 0);
        CHECK(e->activeVoices() >= 1, "sustain pedal holds a released note");
        e->setSustainPedal(false);
        run(*e, fs, 0.5, -1, 0);
        CHECK(e->activeVoices() == 0, "pedal up releases it (%d)", e->activeVoices());
        // PLAY: plays without a key, survives all-notes-off, stops when switched off
        e->setPlay(true, 60);
        Render rp = run(*e, fs, 1.0, -1, 0);
        CHECK(rms(rp.L, 24000, 24000) > 1e-3, "PLAY sounds without a key");
        e->allNotesOff();
        e->setPlay(true, 60);
        run(*e, fs, 0.3, -1, 0);
        CHECK(e->activeVoices() == 1, "PLAY survives all-notes-off (%d)", e->activeVoices());
        e->setPlay(false, 60);
        run(*e, fs, 0.5, -1, 0);
        CHECK(e->activeVoices() == 0, "PLAY off releases it (%d)", e->activeVoices());
        // VOICES 2: a third key steals
        st.voices = 2; e->set(st);
        e->noteOn(60, 100); e->noteOn(64, 100); e->noteOn(67, 100);
        run(*e, fs, 0.2, -1, 0);
        CHECK(e->activeVoices() == 2, "VOICES 2 keeps two voices (%d)", e->activeVoices());
        e->allNotesOff();
        run(*e, fs, 0.5, -1, 0);
        e->setSample(nullptr);
        delete fb;
    }

    // --- STRETCH really slows the sample down: a staircase of 8 tones, 0.5 s each ------------------------------------
    // At STRETCH x every step must last x times as long. The time each step first dominates is measured in the output.
    {
        const double steps[8] = { 330.0, 392.0, 466.2, 554.4, 659.3, 784.0, 932.3, 1108.7 };
        auto stair = [&]() {
            SampleData* s = new SampleData();
            const int n = (int)(fs * 4.0);
            s->L.resize((size_t)n); s->R.resize((size_t)n);
            double ph = 0.0;
            for (int i = 0; i < n; ++i)
            {
                ph += 2.0 * kPi * steps[std::min(7, (int)(i / (fs * 0.5)))] / fs;
                const float v = (float)(0.4 * std::sin(ph));
                s->L[(size_t)i] = v; s->R[(size_t)i] = v;
            }
            s->frames = n; s->rate = (float)fs; s->name = "stair";
            return s;
        };
        double firstAt[2][8];
        const float xs[2] = { 1.0f, 4.0f };
        for (int t = 0; t < 2; ++t)
        {
            e->setSample(stair());
            Settings st; st.stretch = xs[t]; st.window = 1; st.playhead = kFree; st.loop = false; st.rootNote = 60;
            st.attackMs = 5; st.releaseMs = 50; st.velocity = kVelOff;
            e->set(st);
            e->rewind();
            const double len = 4.0 * xs[t] + 0.5;
            Render r = run(*e, fs, len, 60, len + 1.0, 9);
            for (double& f : firstAt[t]) f = -1.0;
            const size_t win = (size_t)(0.05 * fs);
            for (size_t at = 0; at + win < r.L.size(); at += win / 2)
            {
                int best = -1; double bv = 0.0;
                for (int k = 0; k < 8; ++k) { const double g = goertzel(r.L, at, win, steps[k], fs); if (g > bv) { bv = g; best = k; } }
                if (best >= 0 && bv > 0.02 && firstAt[t][best] < 0.0) firstAt[t][best] = (double)at / fs;
            }
            std::printf("  stretch %gx: steps first heard at", xs[t]);
            for (double f : firstAt[t]) std::printf(" %.2f", f);
            std::printf(" s\n");
        }
        bool all = true;
        for (int t = 0; t < 2; ++t) for (int k = 2; k < 8; ++k) all = all && firstAt[t][k] > firstAt[t][k - 1];
        CHECK(all, "every step of the staircase is heard, in order, at 1x and 4x");
        // (step 2 is skipped: the very first window also catches the start of the sound)
        const double span1 = firstAt[0][7] - firstAt[0][2], span4 = firstAt[1][7] - firstAt[1][2];
        std::printf("  steps 3..8 span %.2f s at 1x, %.2f s at 4x (ratio %.2f, want 4)\n", span1, span4, span4 / span1);
        CHECK(span1 > 2.2 && span1 < 2.8, "at 1x the steps come every 0.5 s (span %.2f s, want 2.5)", span1);
        CHECK(span4 / span1 > 3.6 && span4 / span1 < 4.4, "STRETCH 4x makes the sample last 4x as long (ratio %.2f)", span4 / span1);
    }

    // --- the plugin's default patch (0.3.3) plays a drum break as a break -------------------------------------------
    // 0.3.2's defaults (8x, 16K, 250 ms attack, HELD) smeared a break into a pad: a user heard "a pad, not my break".
    // A beat of decaying noise hits, 4 a second, must come out with its hits where they were (1x) or 2x apart (2x).
    {
        std::printf("default patch keeps a break's hits:\n");
        auto beat = [&]() {
            SampleData* s = new SampleData();
            const int n = (int)(fs * 4.0);
            s->L.assign((size_t)n, 0.0f); s->R.assign((size_t)n, 0.0f);
            uint32_t rs = 99;
            for (int i = 0; i < n; ++i)
            {
                const double t = std::fmod((double)i / fs, 0.25);
                const float v = (float)(0.6 * std::exp(-t / 0.03)) * (urand(rs) * 2.0f - 1.0f);
                s->L[(size_t)i] = v; s->R[(size_t)i] = v;
            }
            s->frames = n; s->rate = (float)fs; s->name = "beat";
            return s;
        };
        auto envOf = [&](const std::vector<float>& x, double hop) {
            std::vector<double> o;
            const size_t w = (size_t)(hop * fs);
            for (size_t a = 0; a + w <= x.size(); a += w) o.push_back(rms(x, a, w));
            return o;
        };
        SampleData* b = beat();
        const std::vector<double> src = envOf(b->L, 0.02);
        for (float sx : { 1.0f, 2.0f })
        {
            Engine d;
            Settings st; st.stretch = sx; st.window = 1; st.attackMs = 5; st.releaseMs = 300; st.playhead = kRetrig;
            d.setHostRate(fs); d.set(st); d.setSample(b);
            Render r = run(d, fs, 3.0, 60, 10.0, 5);
            const std::vector<double> out = envOf(r.L, 0.02);
            double best = -1.0;
            for (int lag = 0; lag < 10; ++lag)
            {
                double ma = 0, mb = 0, sab = 0, saa = 0, sbb = 0;
                const size_t m = std::min(out.size() - (size_t)lag, (size_t)(src.size() * sx));
                for (size_t i = 0; i < m; ++i) { ma += out[i + (size_t)lag]; mb += src[(size_t)(i / sx)]; }
                ma /= (double)m; mb /= (double)m;
                for (size_t i = 0; i < m; ++i)
                {
                    const double a = out[i + (size_t)lag] - ma, c = src[(size_t)(i / sx)] - mb;
                    sab += a * c; saa += a * a; sbb += c * c;
                }
                best = std::max(best, sab / std::sqrt(saa * sbb + 1e-30));
            }
            std::printf("  %gx: envelope match %.2f\n", sx, best);
            CHECK(best > 0.7, "the default patch keeps the hits of a beat at %gx (match %.2f, want > 0.7)", sx, best);
        }
        delete b;
    }

    delete e;
    delete noise;
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
