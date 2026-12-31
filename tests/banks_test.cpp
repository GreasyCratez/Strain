// banks_test.cpp - the Banks folder on the Bank knob(s), through the finished library (Linux; tools/banks_test.py).
//   banks_test <plugin.so> <plugin folder> <instrument|effect> <knob name[,knob name]> [step ...]
// Steps: what loads a file from elsewhere, to see the knob go to None: "press:<name>", "set:<name>:<value 0..1>",
// "open:<line name prefix>:<key name prefix>:<text of a line>" (touches the line that shows that text).
// SPDX-License-Identifier: MIT
#include "mpc_vst2_abi.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <thread>
#include <vector>
static int fails = 0;
static void check(bool ok, const std::string& what, const std::string& got = "") { std::printf("  %s  %s%s%s\n", ok ? "ok  " : "FAIL", what.c_str(), got.empty() ? "" : ": ", got.c_str()); fails += !ok; }
static VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float) { return op == audioMasterVersion ? 2400 : op == audioMasterGetSampleRate ? 44100 : op == audioMasterGetBlockSize ? 128 : 0; }
static bool instrument = false;
struct Plug
{
    AEffect* e;
    explicit Plug(const char* so)
    {
        auto f = (AEffect * (*)(audioMasterCallback)) dlsym(dlopen(so, RTLD_NOW), "VSTPluginMain");
        e = f(host); d(effOpen); d(effSetSampleRate, 0, 0, nullptr, 44100); d(effSetBlockSize, 0, 128); d(effMainsChanged, 0, 1); rest();
    }
    ~Plug() { d(effMainsChanged, 0, 0); d(effClose); }
    VstIntPtr d(VstInt32 op, VstInt32 i = 0, VstIntPtr v = 0, void* p = nullptr, float o = 0) { return e->dispatcher(e, op, i, v, p, o); }
    int index(const std::string& name) { for (int i = 0; i < e->numParams; ++i) { char b[256] = {}; d(effGetParamName, i, 0, b); if (name == b) return i; } std::printf("  no parameter \"%s\"\n", name.c_str()); std::exit(2); }
    std::string text(int p) { char b[256] = {}; d(effGetParamDisplay, p, 0, b); return b; }
    void note(int status, int velocity)
    {
        VstMidiEvent m{}; m.type = kVstMidiType; m.byteSize = sizeof m; m.midiData[0] = (char)status; m.midiData[1] = 60; m.midiData[2] = (char)velocity;
        VstEvents ev{}; ev.numEvents = 1; ev.events[0] = (VstEvent*)&m; d(effProcessEvents, 0, 0, &ev);
    }
    std::vector<float> run(int n)
    {
        std::vector<float> l(n), r(n), a(n), b(n);
        for (int i = 0; i < n; ++i) l[i] = r[i] = 0.2f * std::sin(i * 0.05f) + 0.1f * std::sin(i * 0.31f);
        for (int i = 0; i + 128 <= n; i += 128) { float *in[2] = { &l[i], &r[i] }, *out[2] = { &a[i], &b[i] }; e->processReplacing(e, in, out, 128); }
        return a;
    }
    std::vector<float> sound()                          // a second of it, from silence
    {
        d(effMainsChanged, 0, 0); d(effMainsChanged, 0, 1); run(12800);
        if (instrument) note(0x90, 100);
        std::vector<float> a = run(44032);
        if (instrument) { note(0x80, 0); run(88064); }
        return a;
    }
    void wait() { for (int i = 0; i < 6; ++i) { run(1280); std::this_thread::sleep_for(std::chrono::milliseconds(60)); } }
    void rest() { wait(); std::this_thread::sleep_for(std::chrono::milliseconds(2100)); wait(); }      // nothing that comes with a load is a hand
    void press(int p) { e->setParameter(e, p, e->getParameter(e, p) > 0.5f ? 0.0f : 1.0f); wait(); }
    void turn(int p, int n) { e->setParameter(e, p, (float)n / 99.0f); wait(); wait(); }
    std::vector<uint8_t> chunk() { void* c = nullptr; const VstIntPtr n = d(effGetChunk, 0, 0, &c); return std::vector<uint8_t>((uint8_t*)c, (uint8_t*)c + n); }
    bool keeps(const std::string& s) { const auto c = chunk(); return std::search(c.begin(), c.end(), s.begin(), s.end()) != c.end(); }
};
static double rms(const std::vector<float>& v) { double e = 0; for (float x : v) e += x * x; return std::sqrt(e / v.size()); }
static double differ(const std::vector<float>& a, const std::vector<float>& b) { double m = 0; for (size_t i = 0; i < a.size(); ++i) m = std::max(m, (double)std::fabs(a[i] - b[i])); return m; }

int main(int argc, char** v)
{
    const char* so = v[1];
    const std::string dir = v[2];
    instrument = std::string(v[3]) == "instrument";
    std::vector<std::string> knobs;
    for (std::string s = v[4];;) { const size_t k = s.find(','); knobs.push_back(s.substr(0, k)); if (k == std::string::npos) break; s = s.substr(k + 1); }
    for (const std::string& knob : knobs)
    {
        std::printf("%s\n", knob.c_str());
        std::vector<uint8_t> kept;
        {
            Plug p(so);
            const int k = p.index(knob);
            check(p.text(k) == "None", "starts at None", p.text(k));
            const auto before = p.sound();
            p.turn(k, 1); check(p.text(k) == "Alpha" && p.keeps("/Content/Banks/Alpha.wav"), "1 loads the first file", p.text(k));
            const auto a = p.sound(); check(rms(a) > 0.003 && differ(a, before) > 0.01, "and it is heard", "rms " + std::to_string(rms(a)) + " diff " + std::to_string(differ(a, before)));
            p.turn(k, 2); check(p.text(k) == "Beta" && p.keeps("/Content/Banks/More/Beta.wav"), "2: a folder inside", p.text(k));
            const auto b = p.sound(); check(rms(b) > 0.003 && differ(a, b) > 0.01, "another file, another sound", std::to_string(differ(a, b)));
            p.turn(k, 4); check(p.text(k) == "Own" && p.keeps("/Banks/Own.wav"), "a Banks folder straight in the plugin's folder", p.text(k));
            p.turn(k, 70); check(p.text(k) == "--" && p.keeps("/Banks/Own.wav"), "past the last file nothing changes", p.text(k));
            p.turn(k, 3); check(p.keeps("/Banks/Own.wav") && !p.keeps("Junk.wav"), "a broken file changes nothing", p.text(k));
            p.turn(k, 2); kept = p.chunk();
            if (p.e->numPrograms > 1) { p.d(effSetProgram, 0, 1); p.wait(); p.wait(); check(p.text(k) == "Beta" && p.keeps("More/Beta.wav"), "a preset leaves the file and the knob", p.text(k)); }
            if (argc > 5)
            {
                for (int i = 5; i < argc; ++i)
                {
                    std::vector<std::string> w;
                    for (std::string s = v[i];;) { const size_t c = s.find(':'); w.push_back(s.substr(0, c)); if (c == std::string::npos) break; s = s.substr(c + 1); }
                    if (w[0] == "press") p.press(p.index(w[1]));
                    else if (w[0] == "set") { p.e->setParameter(p.e, p.index(w[1]), (float)std::atof(w[2].c_str())); p.wait(); p.wait(); }
                    else
                    {
                        bool hit = false;
                        for (int n = 1; n < 20 && !hit; ++n)
                        {
                            int line = -1;
                            for (int q = 0; q < p.e->numParams; ++q) { char nm[256] = {}; p.d(effGetParamName, q, 0, nm); if (w[1] + std::to_string(n) == nm) line = q; }
                            if (line < 0) break;
                            if (p.text(line).find(w[3]) != std::string::npos) { p.press(p.index(w[2] + std::to_string(n))); hit = true; }
                        }
                        check(hit, "the file page shows " + w[3]);
                    }
                }
                p.wait();
                check(p.text(k) == "None", "a file from elsewhere puts the knob at None", p.text(k));
            }
        }
        const std::string first = dir + "/Content/Banks/Alpha.wav";
        for (int gone = 0; gone < 2; ++gone)
        {
            if (gone) std::rename(first.c_str(), (first + ".away").c_str());
            Plug q(so); const int k = q.index(knob);
            q.d(effSetChunk, 0, (VstIntPtr)kept.size(), kept.data()); q.rest();
            check(q.text(k) == "Beta" && q.keeps("More/Beta.wav"), gone ? "also after an earlier file was removed" : "a project brings the file and the knob back", q.text(k));
            if (gone) std::rename((first + ".away").c_str(), first.c_str());
        }
    }
    std::printf("BANKS: %s\n", fails ? "FAILED" : "all pass"); std::fflush(stdout);
    return fails ? 1 : 0;
}
