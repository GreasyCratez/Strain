// files_test.cpp - checks the SAMPLE browser's folder listing and the WAV reader on Linux (run in WSL or on any
// Linux box; on Windows the listing code is compiled out):
//   g++ -std=c++17 -O1 -I src -I ../../framework tests/files_test.cpp -o /tmp/files_test -lpthread && /tmp/files_test
// It builds a folder like a big sample library (3000 WAVs, upper-case .WAV, AIFF / MP3 files, macOS "._" shadows,
// a sub-folder) and WAVs written the way sample stores and DAWs write them (24-bit with extra chunks, extensible
// float, a streamed file whose data size is 0, a stereo 16-bit file with an odd-sized chunk before the data).
//
// SPDX-License-Identifier: MIT

#include "strain_files.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <vector>

static int fails = 0;
static void check(bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++fails;
}

static void put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back((uint8_t)(x >> (8 * i))); }
static void put16(std::vector<uint8_t>& v, uint32_t x) { v.push_back((uint8_t)x); v.push_back((uint8_t)(x >> 8)); }
static void tag(std::vector<uint8_t>& v, const char* t) { for (int i = 0; i < 4; ++i) v.push_back((uint8_t)t[i]); }

// a WAV: fmt (plain or extensible), optional extra chunks before the data, data size as given (or the real one)
static void writeWav(const std::string& path, int format, int channels, int bits, int rate, int frames, bool extensible,
                     bool extraChunks, bool zeroDataSize, const char* riff = "RIFF")
{
    std::vector<uint8_t> v;
    tag(v, riff); put32(v, 0); tag(v, "WAVE");
    if (extraChunks)
    {
        tag(v, "JUNK"); put32(v, 28); v.insert(v.end(), 28, 0);
        tag(v, "bext"); put32(v, 603); v.insert(v.end(), 603, 0); v.push_back(0);   // odd size + pad byte
    }
    tag(v, "fmt ");
    put32(v, extensible ? 40 : 16);
    put16(v, extensible ? 0xFFFE : (uint32_t)format); put16(v, (uint32_t)channels); put32(v, (uint32_t)rate);
    put32(v, (uint32_t)(rate * channels * bits / 8)); put16(v, (uint32_t)(channels * bits / 8)); put16(v, (uint32_t)bits);
    if (extensible)
    {
        put16(v, 22); put16(v, (uint32_t)bits); put32(v, 3);
        put16(v, (uint32_t)format); v.insert(v.end(), 14, 0);
    }
    if (extraChunks) { tag(v, "LIST"); put32(v, 4); tag(v, "INFO"); }
    const uint32_t bytes = (uint32_t)(frames * channels * bits / 8);
    tag(v, "data"); put32(v, zeroDataSize ? 0 : bytes);
    for (int i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c)
        {
            const float s = 0.5f * (float)((i % 100) - 50) / 50.0f;
            if (format == 3) { float f = s; uint32_t u; std::memcpy(&u, &f, 4); put32(v, u); }
            else if (bits == 16) put16(v, (uint32_t)(int16_t)(s * 32767));
            else if (bits == 24) { const int32_t x = (int32_t)(s * 8388607); v.push_back((uint8_t)x); v.push_back((uint8_t)(x >> 8)); v.push_back((uint8_t)(x >> 16)); }
        }
    if (extraChunks) { tag(v, "smpl"); put32(v, 36); v.insert(v.end(), 36, 0); }
    std::FILE* f = std::fopen(path.c_str(), "wb");
    std::fwrite(v.data(), 1, v.size(), f);
    std::fclose(f);
}

int main()
{
    const std::string root = "/tmp/strain_files_test";
    if (std::system(("rm -rf " + root).c_str()) != 0) {}
    mkdir(root.c_str(), 0755);
    const std::string big = root + "/Packs";
    mkdir(big.c_str(), 0755);
    mkdir((big + "/Drums").c_str(), 0755);
    for (int i = 0; i < 3000; ++i)
    {
        char n[64];
        std::snprintf(n, sizeof n, "/loop_%04d.wav", i);
        std::FILE* f = std::fopen((big + n).c_str(), "wb"); std::fclose(f);
    }
    writeWav(big + "/zz_Pack_Pad_24bit.WAV", 1, 2, 24, 44100, 5000, false, true, false);
    for (const char* other : { "/Pad.aif", "/Vox.mp3", "/Hit.flac", "/._zz_Pack_Pad_24bit.WAV", "/notes.txt" })
    {
        std::FILE* f = std::fopen((big + other).c_str(), "wb"); std::fclose(f);
    }

    int other = -1;
    const std::vector<strn::BrowseEntry> l = strn::listFolder(big, false, &other);
    check(l.size() == 3002, "every entry of a 3002-entry folder is listed (3000 WAVs + 1 upper-case .WAV + 1 folder)");
    check(!l.empty() && l[0].dir && l[0].name == "Drums", "folders come first");
    check(!l.empty() && l.back().name == "zz_Pack_Pad_24bit", "the last file by name (upper-case .WAV) is there");
    check(other == 3, "AIFF / MP3 / FLAC counted as unreadable audio (3)");
    bool shadow = false;
    for (const auto& e : l) if (e.name.rfind("._", 0) == 0) shadow = true;
    check(!shadow, "macOS ._ shadow files are hidden");
    check(strn::listFolder(big, true).size() == 3001, "WAV-only listing (PREV / NEXT) skips the folder");

    struct Case { const char* name; int format, channels, bits, rate, frames; bool ext, extra, zero; const char* riff; };
    const Case cases[] = {
        { "24-bit stereo with JUNK, bext (odd size), LIST, smpl", 1, 2, 24, 44100, 5000, false, true, false, "RIFF" },
        { "16-bit mono", 1, 1, 16, 48000, 4000, false, false, false, "RIFF" },
        { "extensible float stereo", 3, 2, 32, 48000, 4000, true, false, false, "RIFF" },
        { "extensible 24-bit PCM", 1, 2, 24, 96000, 8000, true, true, false, "RIFF" },
        { "streamed: data size 0", 1, 2, 16, 44100, 3000, false, false, true, "RIFF" },
        { "RF64 header, data size unknown", 1, 2, 16, 44100, 3000, false, false, true, "RF64" },
    };
    for (const Case& c : cases)
    {
        const std::string p = root + "/case.wav";
        writeWav(p, c.format, c.channels, c.bits, c.rate, c.frames, c.ext, c.extra, c.zero, c.riff);
        strn::SampleData* s = strn::loadWav(p);
        const int expect = c.rate > 48000 ? c.frames / 2 : c.frames;
        char what[160];
        std::snprintf(what, sizeof what, "loads: %s (%d frames, got %d)", c.name, expect, s ? s->frames : -1);
        check(s && s->frames == expect && (c.channels == 1 ? s->R.empty() : s->R.size() == s->L.size()), what);
        if (s && s->frames > 10)
        {
            auto src = [](int i) { return 0.5f * (float)((i % 100) - 50) / 50.0f; };
            const float want = c.rate > 48000 ? 0.5f * (src(20) + src(21)) : src(10);   // halved rates average pairs
            check(std::fabs(s->L[10] - want) < 0.01f, "  sample values read correctly");
        }
        delete s;
    }
    if (std::system(("rm -rf " + root).c_str()) != 0) {}
    std::printf("%s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
