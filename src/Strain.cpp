// Strain.cpp - Strain: an extreme time-stretch sample instrument for standalone MPCs, in the Paulstretch
// tradition, with the processing stages and controls of a PaulXStretch-style spectral stretcher, laid out for the
// MPC's touch screen and Q-Links.
//
// SPDX-License-Identifier: MIT
//
// The DSP is in stretch_engine.h (signal flow at its top), the frozen parameter list in strain_params.h, file and
// drive access in strain_files.h. This file maps parameters to the engine, splits each block at MIDI events, swaps
// samples in, and runs the worker thread for the SAMPLE browser, the waveform on MAIN and the free filter shapes.
//
// THREADS
//   audio   process(): reads parameters, runs the engine, adopts a newly loaded sample (lock-free pointer
//           hand-over), acts on PLAY and REWIND. Never allocates, locks, reads files or calls the host, with one
//           exception: after a preset pick it reports every parameter once (gc_preset_report.h).
//   worker  loads WAV files, lists folders for the browser, answers the browser keys, PREV / NEXT and the free
//           filter shapes, draws the waveform columns, frees old samples, and tells the host when a display
//           changed. It calls the host only after a user action and never in the 2 s after the plugin opens or a
//           project / state loads (host calls from a background thread during a load are not safe on the MPC).
//   UI      formatValue (texts, under a mutex shared only with the worker), state save / load.

#include "mpc_plugin.h"
#include "gc_preset_report.h"   // the MPC's knobs follow a preset pick
#include "mpc_resources.h"
#include "strain_files.h"
#include "strain_params.h"
#include "gc_banks.h"
#include "stretch_engine.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

using namespace strp;

namespace {
const char* const kNoteNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
std::string noteName(int n)   // MPC convention: 60 = C3
{
    char buf[16];
    std::snprintf(buf, sizeof buf, "%s%d", kNoteNames[((n % 12) + 12) % 12], n / 12 - 2);
    return buf;
}
void fmtTime(char* buf, size_t n, double ms)
{
    if (ms < 1000.0) std::snprintf(buf, n, "%.0f ms", ms);
    else if (ms < 10000.0) std::snprintf(buf, n, "%.2f s", ms * 0.001);
    else std::snprintf(buf, n, "%.1f s", ms * 0.001);
}
void fmtHz(char* buf, size_t n, double hz)
{
    if (hz >= 1000.0) std::snprintf(buf, n, "%.1f kHz", hz * 0.001);
    else std::snprintf(buf, n, "%.0f Hz", hz);
}
void fmtDuration(char* buf, size_t n, double sec)
{
    if (sec < 60.0) std::snprintf(buf, n, "%.1f s", sec);
    else if (sec < 3600.0) std::snprintf(buf, n, "%d:%02d", (int)(sec / 60.0), (int)std::fmod(sec, 60.0));
    else std::snprintf(buf, n, "%dh %02dm", (int)(sec / 3600.0), (int)std::fmod(sec / 60.0, 60.0));
}
int64_t nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// FREE FILTER shapes (dB for the bands 62 Hz .. 8 kHz); index 0 of the choice is "-" (no shape)
const float kShapes[5][8] = {
    { 0, 0, 0, 0, 0, 0, 0, 0 },              // Flat
    { 0, 0, 0, -2, -5, -9, -14, -20 },       // Dark
    { -8, -5, -3, -1, 0, 2, 4, 5 },          // Bright
    { 0, -3, -8, -14, -14, -8, -3, 0 },      // Hollow
    { -20, -14, -9, -5, -2, 0, 3, 6 },       // Air
};
constexpr int kPeakBins = 1200;              // the waveform's summary, made when a sample loads
}  // namespace

class Strain : public mpc::Plugin
{
public:
    Strain() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        auto pct = [&](const char* id, const char* name, float lo, float hi, float def) { addParam(floatParam(id, name, lo, hi, def, "%", 0)); };
        auto choice = [&](const char* id, const char* name, std::vector<std::string> c, int def) { addParam(choiceParam(id, name, std::move(c), def)); };
        auto key = [&](const char* id, const char* name) { Param p = boolParam(id, name, false); p.automatable = false; addParam(p); };
        auto display = [&](const char* id, const char* name, int hi = 1) { Param p = intParam(id, name, 0, hi, 0); p.automatable = false; addParam(p); };
        // MAIN: stretch and play range
        pct("level", "Level", 0, 100, 60);                                           // master volume (room for chords)
        // Defaults (0.3.3): a pad hit plays the sample, recognisably, from START; STRETCH then slows it down. Bigger FFT
        // sizes, slow attacks and HELD are the pad sounds (the factory programs keep them, see addPrograms).
        addParam(logParam("stretch", "Stretch", 1.0f, 1000.0f, 1.0f, "x", 1));       // how much slower than the sample
        choice("fftsize", "FFT Size", { "1K", "2K", "4K", "8K", "16K", "32K", "64K" }, 1);   // smear (time resolution)
        choice("wintype", "Window", { "Hann", "Hamming", "Blackman", "B-Harris", "Paul" }, 0);   // analysis window
        addParam(floatParam("start", "Start", 0.0f, 100.0f, 0.0f, "%", 1));          // the play range
        addParam(floatParam("end", "End", 0.0f, 100.0f, 100.0f, "%", 1));
        choice("playhead", "Playhead", { "Free", "Held", "Retrig" }, 2);             // when the playhead moves
        choice("direction", "Direction", { "Fwd", "Ping", "Rev" }, 0);
        addParam(boolParam("play", "Play", false));                                  // plays ROOT KEY with no key held
        addParam(boolParam("freeze", "Freeze", false));                              // the playhead stops
        addParam(boolParam("loop", "Loop", true));                                   // off: stops at END
        key("rewind", "Rewind");                                                     // back to START
        // SPECTRAL
        addParam(floatParam("pitch", "Pitch Shift", -24.0f, 24.0f, 0.0f, "st", 2));
        addParam(floatParam("freqshift", "Freq Shift", -1000.0f, 1000.0f, 0.0f, "Hz", 0));
        pct("spread", "Spread", 0, 100, 0);                                          // spectral blur
        addParam(floatParam("binaural", "Binaural", 0.0f, 10.0f, 0.0f, "Hz", 1));    // L and R apart by this much
        pct("tonalnoise", "Tonal/Noise", -100, 100, 0);                              // - keeps the noise, + the tones
        pct("tnbw", "T/N Bandwidth", 0, 100, 50);                                    // the band it compares against
        pct("compress", "Compress", 0, 100, 0);                                      // evens out the level
        pct("smooth", "Smooth", 0, 100, 0);                                          // slows spectral change
        addParam(intParam("harmcount", "Harm Count", 1, 100, 12));
        addParam(logParam("harmbase", "Harm Base", 20.0f, 2000.0f, 261.63f, "Hz", 1));
        addParam(logParam("harmbw", "Harm Bandwidth", 1.0f, 400.0f, 25.0f, "ct", 0));
        addParam(boolParam("harmgauss", "Harm Gauss", true));
        addParam(logParam("lowcut", "Low Cut", 20.0f, 2000.0f, 20.0f, "Hz", 0));
        addParam(logParam("highcut", "High Cut", 500.0f, 20000.0f, 20000.0f, "Hz", 0));
        pct("damp", "Damp", 0, 100, 0);                                              // high damping
        addParam(boolParam("stopband", "Stop Band", false));                         // cut between LOW and HIGH
        // MIXERS
        {
            static const char* ids[] = { "octm3", "octm2", "octm1", "oct0", "octp1", "octp15", "octp2", "octp3" };
            static const char* names[] = { "Octave -3", "Octave -2", "Octave -1", "Octave 0", "Octave +1", "Octave +1.5", "Octave +2", "Octave +3" };
            for (int j = 0; j < 8; ++j) pct(ids[j], names[j], 0, 100, j == 3 ? 100.0f : 0.0f);
        }
        {
            static const char* ids[] = { "ratio1", "ratio2", "ratio3", "ratio4" };
            static const char* names[] = { "Ratio 1", "Ratio 2", "Ratio 3", "Ratio 4" };
            static const float defs[] = { 0.5f, 1.5f, 2.0f, 3.0f };
            for (int j = 0; j < 4; ++j) addParam(logParam(ids[j], names[j], 0.125f, 8.0f, defs[j], "x", 3));
            static const char* lids[] = { "ratiolvl1", "ratiolvl2", "ratiolvl3", "ratiolvl4" };
            static const char* lnames[] = { "Ratio Level 1", "Ratio Level 2", "Ratio Level 3", "Ratio Level 4" };
            for (int j = 0; j < 4; ++j) pct(lids[j], lnames[j], 0, 100, 0);
        }
        // FREE FILTER
        {
            static const char* ids[] = { "ff1", "ff2", "ff3", "ff4", "ff5", "ff6", "ff7", "ff8" };
            static const char* names[] = { "Band 62", "Band 125", "Band 250", "Band 500", "Band 1k", "Band 2k", "Band 4k", "Band 8k" };
            for (int j = 0; j < 8; ++j) addParam(floatParam(ids[j], names[j], -30.0f, 6.0f, 0.0f, "dB", 1));
            Param p = choiceParam("ffshape", "FF Shape", { "-", "Flat", "Dark", "Bright", "Hollow", "Air" }, 0);
            p.automatable = false;
            addParam(p);
        }
        // stage switches
        addParam(boolParam("harmon", "Harmonics On", false));
        addParam(boolParam("tonalon", "Tonal On", true));
        addParam(boolParam("octon", "Octave On", true));
        addParam(boolParam("ratioon", "Ratio On", false));
        addParam(boolParam("spreadon", "Spread On", true));
        addParam(boolParam("compon", "Compress On", true));
        addParam(boolParam("pitchon", "Pitch On", true));
        addParam(boolParam("shifton", "Shift On", true));
        addParam(boolParam("filteron", "Filter On", true));
        addParam(boolParam("ffon", "Free Filter On", false));
        // PLAY
        addParam(logParam("attack", "Attack", 2.0f, 10000.0f, 5.0f, "ms", 0));
        addParam(logParam("release", "Release", 20.0f, 20000.0f, 300.0f, "ms", 0));
        choice("velocity", "Velocity", { "Off", "Soft", "Full" }, 1);
        addParam(intParam("voices", "Voices", 1, 8, 8));
        addParam(intParam("rootkey", "Root Key", 24, 96, 60));
        addParam(intParam("bendrange", "Bend Range", 0, 24, 2, "st"));
        addParam(boolParam("keytrack", "Keytrack", true));                           // off: every key at ROOT's pitch
        addParam(boolParam("mono", "Mono", false));                                  // one voice, legato
        choice("width", "Width", { "Mono", "Wide", "Huge" }, 1);                     // stereo phase relation
        { Param p = floatParam("glide", "Glide", 0.0f, 2000.0f, 0.0f, "ms", 0); p.skew = 0.35f; addParam(p); }
        pct("moddepth", "Mod Depth", 0, 100, 50);                                    // mod wheel -> spread
        // SAMPLE browser
        { Param p = intParam("browse", "Browse", 0, 999, 0); p.automatable = false; addParam(p); }
        key("brup", "Browse Up");
        key("brdown", "Browse Down");
        key("bropen", "Browse Open");
        key("brback", "Browse Back");
        display("brpath", "Browse Path");
        for (int k = 1; k <= kBrowseLines; ++k)
        {
            static const char* ids[] = { "brl1", "brl2", "brl3", "brl4", "brl5", "brl6", "brl7" };
            static const char* names[] = { "Browse Line 1", "Browse Line 2", "Browse Line 3", "Browse Line 4", "Browse Line 5", "Browse Line 6", "Browse Line 7" };
            display(ids[k - 1], names[k - 1]);
        }
        for (int k = 1; k <= kBrowseLines; ++k)
        {
            static const char* ids[] = { "brpk1", "brpk2", "brpk3", "brpk4", "brpk5", "brpk6", "brpk7" };
            static const char* names[] = { "Browse Pick 1", "Browse Pick 2", "Browse Pick 3", "Browse Pick 4", "Browse Pick 5", "Browse Pick 6", "Browse Pick 7" };
            key(ids[k - 1], names[k - 1]);
        }
        key("smpprev", "Sample Prev");
        key("smpnext", "Sample Next");
        display("samplename", "Sample");
        display("status", "Status");
        display("info", "Info");
        for (int c = 0; c < kWaveCols; ++c)
        {
            char id[16], name[16];
            std::snprintf(id, sizeof id, "wv%03d", c + 1);
            std::snprintf(name, sizeof name, "Wave %03d", c + 1);
            display(id, name, 3 * kWaveLevels - 1);
        }
        addParam(intParam("bank", "Bank", 0, 99, 0));                                // a file of the Banks folder
        if (numParams() != kNumParams) mpc::log("Strain: parameter count mismatch");

        addPrograms();
        pluginDir_ = mpc::detail::computePluginFolder();   // (not mpc::pluginFolder(): its static crashes at unload)
        quietUntil_.store(nowMs() + 2000);
        openFolder("", "");                                 // the places list, before anything is drawn
        shelf_.look(pluginDir_);                            // the Bank knob's names
        loadDefault();                                      // a sound from the first note; a project's sample replaces it
        waveTick(false);                                    // the waveform, before anything is drawn
        worker_ = std::thread([this] { workerLoop(); });
    }

    ~Strain() override
    {
        { std::lock_guard<std::mutex> lk(wakeMutex_); stop_.store(true); }
        wake_.notify_all();
        if (worker_.joinable()) worker_.join();
        delete pending_.exchange(nullptr);
        delete retired_.exchange(nullptr);
        delete current_;
    }

    void prepare(double, int) override {}
    void reset() override { resetReq_.store(true); }

    void process(mpc::ProcessContext& ctx) override
    {
        const int n = ctx.numFrames;
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : scratch_;
        if (ctx.numOutputs < 2 && n > kScratch) return;
        engine_.setHostRate(ctx.sampleRate);
        if (resetReq_.exchange(false)) engine_.reset();
        // a sample the worker loaded: take it, hand the old one back for freeing
        if (retired_.load(std::memory_order_acquire) == nullptr)
            if (strn::SampleData* s = pending_.exchange(nullptr, std::memory_order_acq_rel))
            {
                retired_.store(current_, std::memory_order_release);
                current_ = s;
            }
        engine_.setSample(current_);
        engine_.set(settings());
        const bool rw = getBool(kRewind);          // momentary: every touch flips it, every flip rewinds
        if (rw != rewindLast_) { rewindLast_ = rw; engine_.rewind(); }
        engine_.setPlay(getBool(kPlay), getInt(kRootKey));

        int pos = 0;
        for (int e = 0; e < ctx.numMidiEvents; ++e)
        {
            const mpc::MidiEvent& m = ctx.midi[e];
            const int off = std::clamp(m.sampleOffset, pos, n);
            if (off > pos) { engine_.process(outL + pos, outR + pos, off - pos); pos = off; }
            if (m.isNoteOn()) engine_.noteOn(m.note(), m.velocity());
            else if (m.isNoteOff()) engine_.noteOff(m.note());
            else if (m.isAllNotesOff()) engine_.allNotesOff();
            else if (m.isPitchBend()) engine_.setBend((float)m.pitchBend() / 8192.0f);
            else if (m.isController() && m.controller() == 64) engine_.setSustainPedal(m.controllerValue() >= 64);
            else if (m.isController() && m.controller() == 1) { modWheel_ = (float)m.controllerValue() / 127.0f; engine_.set(settings()); }
        }
        if (pos < n) engine_.process(outL + pos, outR + pos, n - pos);
        applyLeanTrim(outL, outR, n);
    }

    // 0.3.6: two factory programs leaned left (measured with the built-in samples: summed L/R RMS of notes 48/60/72,
    // 10log10(L/R) = +2.4 dB Broken Choir, +1.7 dB Last Breath). Their harmonics / noise stages keep the sample's own
    // channel balance, and there is no pan parameter (the parameter list is permanent), so a measured balance trim
    // by program index is applied last: the loud side comes down half the figure, the quiet side goes up half of it.
    // Only for the factory index, and only that program; everything else passes untouched.
    static float leanTrimDb(int prog)
    {
        static const float kLeanTrimDb[12] = { 0, 0, 0, 0, 2.4f, 1.7f, 0, 0, 0, 0, 0, 0 };   // + = left was louder
        return prog >= 0 && prog < 12 ? kLeanTrimDb[prog] : 0.0f;
    }
    void applyLeanTrim(float* outL, float* outR, int n)
    {
        const float t = leanTrimDb(currentProgram()) * 0.5f;
        const float tgtL = t == 0.0f ? 1.0f : std::pow(10.0f, -t / 20.0f);
        const float tgtR = t == 0.0f ? 1.0f : std::pow(10.0f, t / 20.0f);
        if (gL_ == tgtL && gR_ == tgtR) { if (tgtL == 1.0f && tgtR == 1.0f) return; }
        const float dL = (tgtL - gL_) / (float)n, dR = (tgtR - gR_) / (float)n;   // ramp over the block: no click
        float a = gL_, b = gR_;
        for (int i = 0; i < n; ++i) { a += dL; b += dR; outL[i] *= a; outR[i] *= b; }
        gL_ = tgtL; gR_ = tgtR;
    }
    float gL_ = 1.0f, gR_ = 1.0f;

    bool formatValue(int index, float v, std::string& out) override
    {
        char buf[64];
        switch (index)
        {
            case kLevel:
            {
                const double g = gainOf(v);
                if (g < 1e-4) out = "-inf dB";
                else { std::snprintf(buf, sizeof buf, "%+.1f dB", 20.0 * std::log10(g)); out = buf; }
                return true;
            }
            case kStretch: std::snprintf(buf, sizeof buf, v < 10.0f ? "%.1fx" : "%.0fx", (double)v); out = buf; return true;
            case kFFTSize:
            {
                const int n = strn::windowSize((int)std::lround(v));
                char t[24];
                fmtTime(t, sizeof t, 1000.0 * n / std::max(8000.0, sampleRate()));
                std::snprintf(buf, sizeof buf, "%dK %s", n / 1024, t); out = buf; return true;
            }
            case kStart: case kEnd: std::snprintf(buf, sizeof buf, "%.1f%%", (double)v); out = buf; return true;
            case kPitch:
                if (std::fabs(v) < 0.005f) out = "0 st";
                else { std::snprintf(buf, sizeof buf, "%+.2f st", (double)v); out = buf; }
                return true;
            case kFreqShift:
                if (std::fabs(v) < 0.5f) out = "0 Hz";
                else { std::snprintf(buf, sizeof buf, "%+.0f Hz", (double)v); out = buf; }
                return true;
            case kBinaural: if (v < 0.05f) { out = "Off"; return true; } std::snprintf(buf, sizeof buf, "%.1f Hz", (double)v); out = buf; return true;
            case kTonalNoise:
            {
                const int p = (int)std::lround(v);
                if (p == 0) out = "Both";
                else { std::snprintf(buf, sizeof buf, p > 0 ? "Tonal %d%%" : "Noise %d%%", std::abs(p)); out = buf; }
                return true;
            }
            case kTNBandwidth:
            {
                const double oct = std::pow(2.0, -3.585 + 3.585 * std::clamp((double)v, 0.0, 100.0) / 100.0);
                std::snprintf(buf, sizeof buf, "%.2f oct", oct); out = buf; return true;
            }
            case kHarmBase:
            {
                const double note = 69.0 + 12.0 * std::log2(std::max(1.0, (double)v) / 440.0);
                std::snprintf(buf, sizeof buf, "%.1f Hz %s", (double)v, noteName((int)std::lround(note)).c_str()); out = buf; return true;
            }
            case kHarmBw: std::snprintf(buf, sizeof buf, "%.0f ct", (double)v); out = buf; return true;
            case kLowCut: if (v <= 20.5f) { out = "Off"; return true; } fmtHz(buf, sizeof buf, v); out = buf; return true;
            case kHighCut: if (v >= 19999.0f) { out = "Off"; return true; } fmtHz(buf, sizeof buf, v); out = buf; return true;
            case kRatio1: case kRatio2: case kRatio3: case kRatio4: std::snprintf(buf, sizeof buf, "x%.3g", (double)v); out = buf; return true;
            case kAttack: case kRelease: fmtTime(buf, sizeof buf, v); out = buf; return true;
            case kGlide: if (v < 0.5f) { out = "Off"; return true; } fmtTime(buf, sizeof buf, v); out = buf; return true;
            case kRootKey: out = noteName((int)std::lround(v)); return true;
            case kBendRange: std::snprintf(buf, sizeof buf, "+-%d st", (int)std::lround(v)); out = buf; return true;
            case kVoices: std::snprintf(buf, sizeof buf, "%d", (int)std::lround(v)); out = buf; return true;
            case kRewind: case kBrUp: case kBrDown: case kBrOpen: case kBrBack: case kSamplePrev: case kSampleNext: out = ""; return true;
            case kBank: out = shelf_.text((int)std::lround(v)); return true;
            case kBrowse: { std::lock_guard<std::mutex> lk(txt_); out = brPos_; return true; }
            case kBrPath: { std::lock_guard<std::mutex> lk(txt_); out = brPath_; return true; }
            case kSampleName: { std::lock_guard<std::mutex> lk(txt_); out = curName_.empty() ? std::string("(none)") : curName_; return true; }
            case kStatus: { std::lock_guard<std::mutex> lk(txt_); out = status_; return true; }
            case kInfo: { std::lock_guard<std::mutex> lk(txt_); out = info_; return true; }
            default: break;
        }
        if (index >= kFF1 && index <= kFF8) { std::snprintf(buf, sizeof buf, std::fabs(v) < 0.05f ? "0 dB" : "%+.1f dB", (double)v); out = buf; return true; }
        if (index >= kBrLine1 && index < kBrLine1 + kBrowseLines) { std::lock_guard<std::mutex> lk(txt_); out = brLines_[index - kBrLine1]; return true; }
        if (index >= kBrPick1 && index < kBrPick1 + kBrowseLines) { out = ""; return true; }
        if (index >= kWave1 && index < kWave1 + kWaveCols) { out = ""; return true; }
        if (index < kNumParams && param(index).kind == mpc::Param::Kind::Float && param(index).unit == std::string("%"))
        {
            std::snprintf(buf, sizeof buf, "%d%%", (int)std::lround(v)); out = buf; return true;
        }
        return false;
    }

    // ----- state: the sample's path (parameters are saved by the framework) --------------------------------------
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        std::string path;
        { std::lock_guard<std::mutex> lk(txt_); path = curPath_; }
        out.clear();
        const uint32_t magic = 0x53545231;   // "STR1"
        const uint32_t len = (uint32_t)path.size();
        out.resize(8 + path.size());
        std::memcpy(out.data(), &magic, 4);
        std::memcpy(out.data() + 4, &len, 4);
        if (len) std::memcpy(out.data() + 8, path.data(), len);
    }

    // a program pick keeps the player's file, so the Bank knob stays on it
    float bankNow() const { return getNormalised(kBank); }
    void bankKeep(float v) { setNormalised(kBank, v); }

    void loadExtraState(const uint8_t* data, size_t size) override
    {
        quietUntil_.store(nowMs() + 2000);
        if (size < 8) return;
        uint32_t magic = 0, len = 0;
        std::memcpy(&magic, data, 4);
        std::memcpy(&len, data + 4, 4);
        if (magic != 0x53545231 || len > 4096 || size < 8 + (size_t)len) return;
        std::lock_guard<std::mutex> lk(stateMx_);
        statePath_.assign((const char*)data + 8, len);
        stateSet_ = true;
    }

private:
    static constexpr int kScratch = 8192;

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Strain";
        i.vendor = "GreasyCratez";
        i.uniqueId = MPC_FOURCC('S', 't', 'r', 'n');   // == "uid" in plugin.json
        i.version = 3080;
        i.isInstrument = true;
        i.numInputs = 0;
        i.numOutputs = 2;
        i.wantsMidi = true;
        i.sendsMidi = false;
        i.tailSamples = 0;     // releases and windows ring on
        return i;
    }

    static double gainOf(float levelPct) { const double x = std::clamp((double)levelPct, 0.0, 100.0) / 100.0; return 2.0 * x * x; }

    // ----- the settings for this block ----------------------------------------------------------------------------
    strn::Settings settings() const
    {
        strn::Settings s;
        s.stretch = get(kStretch);
        s.window = getInt(kFFTSize);
        s.windowType = getInt(kWinType);
        s.start = get(kStart) * 0.01f;
        s.end = get(kEnd) * 0.01f;
        s.playhead = getInt(kPlayhead);
        s.direction = getInt(kDirection);
        s.freeze = getBool(kFreeze);
        s.loop = getBool(kLoop);
        s.smooth = get(kSmooth) * 0.01f;
        s.harmOn = getBool(kHarmOn);
        s.harmCount = getInt(kHarmCount);
        s.harmBaseHz = get(kHarmBase);
        s.harmBwCents = get(kHarmBw);
        s.harmGauss = getBool(kHarmGauss);
        s.tonalOn = getBool(kTonalOn);
        s.tonalNoise = get(kTonalNoise) * 0.01f;
        s.tnBandwidth = get(kTNBandwidth) * 0.01f;
        s.octaveOn = getBool(kOctaveOn);
        for (int j = 0; j < strn::kOctaves; ++j) s.octLevel[j] = get(kOctM3 + j) * 0.01f;
        s.ratioOn = getBool(kRatioOn);
        for (int j = 0; j < strn::kRatios; ++j) { s.ratio[j] = get(kRatio1 + j); s.ratioLevel[j] = get(kRatioLvl1 + j) * 0.01f; }
        s.spreadOn = getBool(kSpreadOn);
        s.spread = std::min(1.0f, get(kSpread) * 0.01f + modWheel_ * get(kModDepth) * 0.01f);
        s.compressOn = getBool(kCompressOn);
        s.compress = get(kCompress) * 0.01f;
        s.pitchOn = getBool(kPitchOn);
        s.pitchSemis = get(kPitch);
        s.shiftOn = getBool(kShiftOn);
        s.freqShiftHz = get(kFreqShift);
        s.binauralHz = get(kBinaural);
        s.filterOn = getBool(kFilterOn);
        s.lowCutHz = get(kLowCut);
        s.highCutHz = get(kHighCut);
        s.damp = get(kDamp) * 0.01f;
        s.stopBand = getBool(kStopBand);
        s.ffOn = getBool(kFFilterOn);
        for (int b = 0; b < strn::kFFBands; ++b) s.ffDb[b] = get(kFF1 + b);
        s.attackMs = get(kAttack);
        s.releaseMs = get(kRelease);
        s.velocity = getInt(kVelocity);
        s.voices = getInt(kVoices);
        s.rootNote = (float)getInt(kRootKey);
        s.bendRange = (float)getInt(kBendRange);
        s.keytrack = getBool(kKeytrack);
        s.mono = getBool(kMono);
        s.width = getInt(kWidth);
        s.glideMs = get(kGlide);
        s.level = (float)gainOf(get(kLevel));
        return s;
    }

    // ----- worker ------------------------------------------------------------------------------------------------
    void workerLoop()
    {
#if defined(__linux__)
        setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
#endif
        const int64_t started = nowMs();
        bool defaultDone = false;
        std::unique_lock<std::mutex> lk(wakeMutex_);
        while (!stop_.load())
        {
            wake_.wait_for(lk, std::chrono::milliseconds(30), [this] { return stop_.load(); });
            if (stop_.load()) break;
            lk.unlock();
            delete retired_.exchange(nullptr, std::memory_order_acq_rel);
            // a project's sample first; else, after a moment, the default
            std::string want;
            bool fromState = false;
            { std::lock_guard<std::mutex> sl(stateMx_); if (stateSet_) { want = statePath_; stateSet_ = false; fromState = true; } }
            if (fromState) { defaultDone = true; loadSaved(want); bankPath_ = "?"; }   // (the knob's number again, from the path)
            else if (!defaultDone && nowMs() - started > 400) { defaultDone = true; if (!haveSample_) loadDefault(); }   // (a failed first try)
            browserTick();
            banksTick();
            shapeTick();
            waveTick(!quiet());
            flushNotifications();
            lk.lock();
        }
    }

    bool quiet() const { return nowMs() < quietUntil_.load(); }

    void markDirty(int p) { if (p >= 0 && p < kNumParams) dirty_[p] = true; }

    // The host redraws a display only when told. Never during a load: what changes then is dropped, not sent
    // later (the page reads every text when it is drawn).
    void flushNotifications()
    {
        if (quiet()) { for (bool& d : dirty_) d = false; return; }
        for (int i = 0; i < kNumParams; ++i)
            if (dirty_[i]) { dirty_[i] = false; notifyHostParameterChanged(i); }
    }

    void setStatus(const std::string& s)
    {
        { std::lock_guard<std::mutex> lk(txt_); status_ = s; }
        markDirty(kStatus);
    }

    // a peak summary of a sample for the waveform (worker; made before the audio thread can see the sample)
    void summarise(const strn::SampleData* s)
    {
        peaks_.assign((size_t)kPeakBins, 0.0f);
        const int n = s->frames;
        if (n < 2) return;
        const float* L = s->L.data();
        const float* R = s->R.empty() ? L : s->R.data();
        for (int b = 0; b < kPeakBins; ++b)
        {
            const int a = (int)((int64_t)b * n / kPeakBins), e = std::max(a + 1, (int)((int64_t)(b + 1) * n / kPeakBins));
            const int stride = std::max(1, (e - a) / 256);
            float pk = 0.0f;
            for (int i = a; i < e && i < n; i += stride) pk = std::max(pk, std::max(std::fabs(L[i]), std::fabs(R[i])));
            peaks_[(size_t)b] = pk;
        }
        float mx = 0.0f;
        for (float p : peaks_) mx = std::max(mx, p);
        if (mx > 1e-6f) for (float& p : peaks_) p /= mx;     // a quiet sample still fills the display
        peakSec_ = (double)n / (double)s->rate;
        waveDirty_ = true;
    }

    bool publish(strn::SampleData* s, const std::string& shownName)
    {
        if (!s) return false;
        summarise(s);
        char buf[96];
        std::snprintf(buf, sizeof buf, "%s, %.1f s%s", s->R.empty() ? "Mono" : "Stereo", (double)s->frames / s->rate,
                      s->frames >= strn::kMaxSampleFrames ? " (cut)" : "");
        {
            std::lock_guard<std::mutex> lk(txt_);
            curPath_ = s->path;
            curName_ = shownName;
            status_ = buf;
        }
        delete pending_.exchange(s, std::memory_order_acq_rel);   // one the audio thread has not taken yet
        haveSample_ = true;
        markDirty(kSampleName); markDirty(kStatus);
        return true;
    }

    bool loadPath(const std::string& path)
    {
        strn::SampleData* s = strn::loadWav(path);
        if (!s) { setStatus("Cannot read " + strn::fitText(strn::stem(path), 24)); return false; }
        return publish(s, s->name);
    }

    void loadDefault()
    {
        const std::string dir = pluginDir_ + "/Content/Samples";
        if (strn::fileExists(dir + "/Dusty Chords.wav") && loadPath(dir + "/Dusty Chords.wav")) return;   // moves in time: STRETCH is plain to hear
        for (const strn::BrowseEntry& e : strn::listFolder(dir, true)) if (loadPath(e.path)) return;
        publish(strn::makeFallbackSample(), "Strain Tone");
    }

    void loadSaved(const std::string& path)
    {
        if (path.empty()) { if (!haveSample_) loadDefault(); return; }
        std::string found = strn::relocate(path, pluginDir_);
        if (found.empty()) { shelf_.look(pluginDir_); found = shelf_.path(shelf_.find(path)); }   // the plugin was moved
        if (!found.empty() && loadPath(found)) return;
        if (!haveSample_) loadDefault();
        setStatus("Missing: " + strn::fitText(strn::stem(path), 26));
    }

    // ----- the Bank knob: a file of the plugin's Banks folder; it follows what is loaded in another way -----------------
    void lookBanks() { if (shelf_.look(pluginDir_)) markDirty(kBank); }
    void banksTick()
    {
        const int n = bankKnob_.turned(getInt(kBank), quiet());
        if (n == 0) lookBanks();                            // back at None: look for new files
        if (n > 0 && !shelf_.path(n).empty()) loadPath(shelf_.path(n));
        if (!bankKnob_.idle()) return;
        std::string used;
        { std::lock_guard<std::mutex> lk(txt_); used = curPath_; }
        if (used == bankPath_) return;
        bankPath_ = used;
        const int place = shelf_.find(used);
        if (getInt(kBank) != place) set(kBank, (float)place);
        bankKnob_.set(place);
        markDirty(kBank);
    }

    // ----- the waveform on MAIN and the range line under it -------------------------------------------------------
    // Columns follow START / END and the sample. Values go out about 32 a tick, and the host hears of them only
    // when not quiet (a user action is behind every change).
    void waveTick(bool notify)
    {
        const float st = get(kStart), en = get(kEnd), sx = get(kStretch);
        if (st != wvStart_ || en != wvEnd_ || sx != wvStretch_) { wvStart_ = st; wvEnd_ = en; wvStretch_ = sx; waveDirty_ = true; }
        if (waveDirty_)
        {
            waveDirty_ = false;
            const float a = std::min(st, en) * 0.01f, b = std::max(st, en) * 0.01f;
            const int ca = std::min(kWaveCols - 1, (int)(a * kWaveCols)), cb = std::min(kWaveCols - 1, (int)(b * kWaveCols));
            for (int c = 0; c < kWaveCols; ++c)
            {
                float pk = 0.0f;
                if (!peaks_.empty())
                {
                    const int p0 = c * kPeakBins / kWaveCols, p1 = (c + 1) * kPeakBins / kWaveCols;
                    for (int p = p0; p < p1; ++p) pk = std::max(pk, peaks_[(size_t)p]);
                }
                int lv = (int)(std::pow(std::min(pk, 1.0f), 0.6f) * (float)(kWaveLevels - 1) + 0.5f);
                if (pk > 0.002f && lv < 1) lv = 1;
                const float mid = ((float)c + 0.5f) / (float)kWaveCols;
                int shade = (mid >= a && mid < b) ? 0 : 1;
                if (c == ca || c == cb) shade = 2;
                wvTarget_[c] = lv + shade * kWaveLevels;
            }
            char buf[96], t1[24], t2[24];
            fmtDuration(t1, sizeof t1, (double)(b - a) * peakSec_);
            fmtDuration(t2, sizeof t2, (double)(b - a) * peakSec_ * std::max(1.0f, sx));
            std::snprintf(buf, sizeof buf, "Range %s  ->  plays %s at %.*fx", t1, t2, sx < 10.0f ? 1 : 0, (double)sx);
            { std::lock_guard<std::mutex> lk(txt_); info_ = buf; }
            markDirty(kInfo);
        }
        int budget = notify ? 32 : kWaveCols;
        for (int c = 0; c < kWaveCols && budget > 0; ++c)
        {
            const int col = (wvNext_ + c) % kWaveCols;
            if (getInt(kWave1 + col) == wvTarget_[col]) continue;
            set(kWave1 + col, (float)wvTarget_[col]);
            if (notify) markDirty(kWave1 + col);
            if (--budget == 0) wvNext_ = (col + 1) % kWaveCols;
        }
    }

    // FF SHAPE: a touch writes a shape into the eight bands, switches the free filter on, and goes back to "-"
    void shapeTick()
    {
        const int sh = getInt(kFFShape);
        if (sh == 0) return;
        set(kFFShape, 0.0f);
        markDirty(kFFShape);
        if (quiet() || sh < 1 || sh > 5) return;
        for (int b = 0; b < 8; ++b) { set(kFF1 + b, kShapes[sh - 1][b]); markDirty(kFF1 + b); }
        if (!getBool(kFFilterOn)) { set(kFFilterOn, 1.0f); markDirty(kFFilterOn); }
    }

    // ----- browser (lines around the cursor; the middle one is the cursor) ------------------------------------------
    void setCursor(int c, bool moveKnob)
    {
        const int n = (int)brList_.size();
        brCursor_ = std::clamp(c, 0, n > 0 ? n - 1 : 0);
        if (!moveKnob) return;
        const int v = n <= 1 ? 0 : (int)std::lround((double)brCursor_ * 999.0 / (double)(n - 1));
        lastBrowse_ = v;
        if (getInt(kBrowse) != v) { set(kBrowse, (float)v); markDirty(kBrowse); }
    }

    void openFolder(const std::string& dir, const std::string& select)
    {
        brDir_ = dir;
        int other = 0;
        brList_ = dir.empty() ? strn::listPlaces(pluginDir_) : strn::listFolder(dir, false, &other);
        if (other > 0)
        {
            char buf[64];
            std::snprintf(buf, sizeof buf, "%d AIFF/MP3/FLAC here: WAV only", other);
            setStatus(buf);
        }
        int c = 0;
        for (size_t i = 0; i < brList_.size(); ++i) if (brList_[i].path == select) c = (int)i;
        setCursor(c, true);
        browserText();
    }

    void browserText()
    {
        {
            std::lock_guard<std::mutex> lk(txt_);
            const int n = (int)brList_.size();
            for (int k = 0; k < kBrowseLines; ++k)
            {
                const int i = brCursor_ + k - kBrowseLines / 2;
                if (i < 0 || i >= n) brLines_[k].clear();
                else brLines_[k] = brList_[(size_t)i].dir ? "[" + strn::fitText(brList_[(size_t)i].name, 34) + "]" : strn::fitText(brList_[(size_t)i].name, 36);
            }
            if (n == 0) brLines_[kBrowseLines / 2] = brDir_.empty() ? "(no drives found)" : "(no folders or WAV files)";
            char buf[32];
            std::snprintf(buf, sizeof buf, "%d / %d", n > 0 ? brCursor_ + 1 : 0, n);
            brPos_ = buf;
            brPath_ = brDir_.empty() ? std::string("Drives & places") : (brDir_.size() > 44 ? ".." + brDir_.substr(brDir_.size() - 42) : brDir_);
        }
        for (int k = 0; k < kBrowseLines; ++k) markDirty(kBrLine1 + k);
        markDirty(kBrPath); markDirty(kBrowse);
    }

    void browserOpen()
    {
        if (brCursor_ < 0 || brCursor_ >= (int)brList_.size()) return;
        const strn::BrowseEntry e = brList_[(size_t)brCursor_];
        if (e.dir) { openFolder(e.path, ""); return; }
        setStatus("Loading " + strn::fitText(e.name, 26));
        loadPath(e.path);
    }

    void browserBack()
    {
        if (brDir_.empty()) return;
        const std::string from = brDir_;
        for (const strn::BrowseEntry& pl : strn::listPlaces(pluginDir_))
            if (pl.path == from) { openFolder("", from); return; }
        const size_t k = from.find_last_of('/');
        openFolder(k == std::string::npos || k == 0 ? std::string() : from.substr(0, k), from);
    }

    // A key: every touch flips its parameter, and every flip is one press. Nothing is reset, so no host call is
    // needed; a flip that comes with a project load is not a press.
    bool pressed(int p)
    {
        const bool v = getBool(p);
        if (v == keyLast_[p]) return false;
        keyLast_[p] = v;
        return !quiet();
    }

    void stepSample(int dir)
    {
        std::string folder;
        { std::lock_guard<std::mutex> lk(txt_); folder = strn::dirOf(curPath_); }
        if (folder.empty()) folder = pluginDir_ + "/Content/Samples";
        const std::vector<strn::BrowseEntry> wavs = strn::listFolder(folder, true);
        if (wavs.empty()) { setStatus("No WAV files here"); return; }
        std::string cur;
        { std::lock_guard<std::mutex> lk(txt_); cur = curPath_; }
        int idx = -1;
        for (size_t i = 0; i < wavs.size(); ++i) if (wavs[i].path == cur) idx = (int)i;
        const int n = (int)wavs.size();
        const int next = idx < 0 ? (dir > 0 ? 0 : n - 1) : ((idx + dir) % n + n) % n;
        loadPath(wavs[(size_t)next].path);
    }

    void browserTick()
    {
        if (pressed(kSamplePrev)) stepSample(-1);
        if (pressed(kSampleNext)) stepSample(1);
        if (pressed(kBrUp)) { setCursor(brCursor_ - 1, true); browserText(); }
        if (pressed(kBrDown)) { setCursor(brCursor_ + 1, true); browserText(); }
        if (pressed(kBrBack)) browserBack();
        if (pressed(kBrOpen)) browserOpen();
        for (int k = 0; k < kBrowseLines; ++k)
            if (pressed(kBrPick1 + k))
            {
                // a touch on any line opens that folder or loads that WAV (it becomes the middle line)
                const int i = brCursor_ + k - kBrowseLines / 2;
                if (i >= 0 && i < (int)brList_.size())
                {
                    if (i != brCursor_) { setCursor(i, true); browserText(); }
                    browserOpen();
                }
            }
        const int v = getInt(kBrowse);   // the Browse knob: its whole travel is the list
        if (v != lastBrowse_)
        {
            lastBrowse_ = v;
            const int n = (int)brList_.size();
            const int c = n <= 1 ? 0 : std::clamp((int)std::lround((double)v * (double)(n - 1) / 999.0), 0, n - 1);
            if (c != brCursor_) { brCursor_ = c; browserText(); }
        }
    }

    // ----- factory programs (they keep the loaded sample) -----------------------------------------------------------
    void addPrograms()
    {
        std::vector<float> def((size_t)numParams());
        for (int i = 0; i < numParams(); ++i) def[(size_t)i] = param(i).def;
        struct KV { int p; float v; };
        // The pad programs were made with the 0.3.2 defaults (8x, 16K, 250 ms / 1.5 s, HELD); they keep them, so only
        // Init (the plain sample player) follows the new defaults.
        std::vector<float> pad = def;
        pad[(size_t)kStretch] = 8.0f; pad[(size_t)kFFTSize] = 4.0f; pad[(size_t)kPlayhead] = 1.0f;
        pad[(size_t)kAttack] = 250.0f; pad[(size_t)kRelease] = 1500.0f;
        auto prog = [&](const char* name, std::initializer_list<KV> kv) {
            std::vector<float> v = pad;
            for (const KV& x : kv) v[(size_t)x.p] = x.v;
            addProgram(name, v);
        };
        addProgram("Init", def);
        prog("Slow Burn", { { kStretch, 60 }, { kFFTSize, 5 }, { kSpread, 25 }, { kSmooth, 50 }, { kAttack, 900 }, { kRelease, 5000 } });
        prog("Rust Halo", { { kStretch, 20 }, { kOctP1, 60 }, { kOctP2, 30 }, { kSpread, 15 }, { kWidth, 2 }, { kRelease, 4000 } });
        prog("Sub Basement", { { kStretch, 40 }, { kOctM1, 70 }, { kOctM2, 40 }, { kFFTSize, 6 }, { kHighCut, 3500 }, { kAttack, 1200 },
                            { kRelease, 6000 } });
        prog("Broken Choir", { { kHarmOn, 1 }, { kHarmCount, 16 }, { kHarmBw, 25 }, { kSpread, 10 }, { kStretch, 12 } });
        prog("Last Breath", { { kTonalNoise, -70 }, { kStretch, 100 }, { kSpread, 30 }, { kWidth, 2 } });
        prog("Gutter Tide", { { kDirection, 1 }, { kStretch, 6 }, { kStart, 20 }, { kEnd, 70 }, { kPlayhead, 0 } });
        prog("Head Wreck", { { kBinaural, 4 }, { kFFTSize, 5 }, { kStretch, 200 }, { kCompress, 50 }, { kRelease, 8000 } });
        prog("Classic Paul", { { kWinType, 4 }, { kStretch, 8 }, { kFFTSize, 4 }, { kAttack, 100 } });
        prog("Neon Smear", { { kOctP1, 40 }, { kStretch, 4 }, { kFFTSize, 3 }, { kAttack, 40 }, { kRelease, 2500 }, { kTonalNoise, 35 },
                               { kPlayhead, 2 } });
        prog("Power Fifths", { { kRatioOn, 1 }, { kRatioLvl2, 60 }, { kRatioLvl4, 30 }, { kStretch, 16 }, { kSpread, 8 } });
        prog("Squat Hall", { { kFFilterOn, 1 }, { kFF4, -2 }, { kFF5, -5 }, { kFF6, -9 }, { kFF7, -14 }, { kFF8, -20 }, { kDamp, 40 },
                            { kStretch, 30 }, { kFFTSize, 5 }, { kRelease, 7000 } });
    }

    strn::Engine engine_;
    std::string pluginDir_;
    // sample hand-over: worker -> pending_ -> audio (current_) -> retired_ -> worker frees it
    std::atomic<strn::SampleData*> pending_{ nullptr }, retired_{ nullptr };
    strn::SampleData* current_ = nullptr;
    // audio thread
    std::atomic<bool> resetReq_{ false };
    bool rewindLast_ = false;
    float modWheel_ = 0.0f;
    float scratch_[kScratch] = {};
    // worker
    std::thread worker_;
    std::mutex wakeMutex_, stateMx_, txt_;
    std::condition_variable wake_;
    std::atomic<bool> stop_{ false };
    std::atomic<int64_t> quietUntil_{ 0 };
    std::string statePath_;
    bool stateSet_ = false, haveSample_ = false;
    bool dirty_[kNumParams] = {};
    bool keyLast_[kNumParams] = {};
    // waveform (worker)
    std::vector<float> peaks_;
    double peakSec_ = 0.0;
    bool waveDirty_ = true;
    float wvStart_ = -1.0f, wvEnd_ = -1.0f, wvStretch_ = -1.0f;
    int wvTarget_[kWaveCols] = {}, wvNext_ = 0;
    // browser (worker) and the texts the UI reads (txt_)
    std::vector<strn::BrowseEntry> brList_;
    std::string brDir_;
    int brCursor_ = 0, lastBrowse_ = 0;
    std::string brLines_[kBrowseLines], brPath_, brPos_, curPath_, curName_, status_, info_;
    gcbanks::Shelf shelf_{ gcbanks::wav }; gcbanks::Knob bankKnob_; std::string bankPath_;
};

// The entry: GC_PLUGIN_ENTRY's (gc_preset_report.h), with the Bank knob kept over a program pick.
namespace {
VstIntPtr strainDispatcher(AEffect* e, VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt)
{
    Strain* p = e != nullptr && e->object != nullptr && opcode == effSetProgram ? static_cast<Strain*>(static_cast<mpc::Plugin*>(e->object)) : nullptr;
    const float bank = p != nullptr ? p->bankNow() : 0.0f;
    const VstIntPtr r = gc::PresetReporting<Strain>::dispatcher(e, opcode, index, value, ptr, opt);
    if (p != nullptr) p->bankKeep(bank);
    return r;
}
}  // namespace

extern "C" MPC_EXPORT AEffect* VSTPluginMain(audioMasterCallback host)
{
    AEffect* e = gc::PresetReporting<Strain>::create(host);
    if (e != nullptr) e->dispatcher = &strainDispatcher;
    return e;
}
#if defined(__APPLE__)
extern "C" MPC_EXPORT AEffect* main_macho(audioMasterCallback host) { return VSTPluginMain(host); }
#endif
