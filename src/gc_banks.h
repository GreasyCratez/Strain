// gc_banks.h - the player's own files in the plugin's Banks folder, picked with an ordinary knob, so that loading works
// where there is no touch screen (Melodee on the MPC Sample). Identical in every plugin: the source is
// GreasyCratez-Handbook/shared/banks/gc_banks.h, how to use it is in the README beside it.
// SPDX-License-Identifier: MIT, Copyright (c) 2026 GreasyCratez
//
// Looks in <plugin>/Content/Banks (shipped, with a README.txt) and <plugin>/Banks, three folders deep, in name order.
// Shelf: look() and find() on the worker or in the constructor only (file I/O, allocation); text() on any thread but audio.
#pragma once
#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#if defined(_WIN32)
#include "win_files.h"
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace gcbanks {
#if defined(_WIN32)
using namespace winfs;
#endif
constexpr int kMost = 99;                             // the knob: 0 = None, 1..99 = a file

inline bool endsWith(const std::string& n, const char* suffix)
{
    const size_t l = std::strlen(suffix);
    if (n.size() < l) return false;
    for (size_t i = 0; i < l; ++i)
    {
        char c = n[n.size() - l + i];
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (c != suffix[i]) return false;
    }
    return true;
}
inline bool wav(const std::string& n) { return endsWith(n, ".wav") || endsWith(n, ".wave"); }
inline bool wavOrAiff(const std::string& n) { return wav(n) || endsWith(n, ".aif") || endsWith(n, ".aiff"); }

class Shelf
{
public:
    using Accept = bool (*)(const std::string& fileName);
    explicit Shelf(Accept a) : accept_(a) {}

    // Reads the folders. True: the list is another one than before, so the knob's text must be reported again.
    bool look(const std::string& pluginFolder)
    {
        std::vector<std::string> found, names;
        if (!pluginFolder.empty()) for (const char* sub : { "/Content/Banks", "/Banks" }) read(pluginFolder + sub, 3, found);
        if (found == files_) return false;
        for (const std::string& f : found) { const std::string n = base(f); names.push_back(n.substr(0, n.find_last_of('.'))); }
        files_.swap(found);
        std::lock_guard<std::mutex> g(lock_);
        names_.swap(names);
        return true;
    }
    int count() const { return (int)files_.size(); }
    std::string path(int place) const { return place >= 1 && place <= count() ? files_[(size_t)place - 1] : std::string(); }
    // where a file is on the knob; the same name counts when the plugin's folder was moved. 0: not in the Banks folder
    int find(const std::string& path) const
    {
        for (int i = 0; i < count(); ++i) if (files_[(size_t)i] == path) return i + 1;
        if (path.find("/Banks/") != std::string::npos)
            for (int i = 0; i < count(); ++i) if (base(files_[(size_t)i]) == base(path)) return i + 1;
        return 0;
    }
    // the knob's text
    std::string text(int place, size_t most = 24) const
    {
        if (place <= 0) return "None";
        std::lock_guard<std::mutex> g(lock_);
        if (place > (int)names_.size()) return "--";
        return names_[(size_t)place - 1].substr(0, most);
    }

private:
    static std::string base(const std::string& p) { return p.substr(p.find_last_of('/') + 1); }
    static bool isDir(const std::string& p, int type)
    {
        if (type == DT_DIR) return true;
        if (type == DT_REG) return false;
        if (DIR* d = opendir(p.c_str())) { closedir(d); return true; }     // a link, or a file system that does not say
        return false;
    }
    void read(const std::string& dir, int depth, std::vector<std::string>& out) const
    {
        DIR* d = opendir(dir.c_str());
        if (!d) return;
        std::vector<std::string> files, dirs;
        while (dirent* e = readdir(d))
        {
            const std::string n = e->d_name;
            if (n.empty() || n[0] == '.') continue;                        // hidden files, macOS "._" shadows
            const std::string p = dir + "/" + n;
            if (isDir(p, e->d_type)) dirs.push_back(p);
            else if (accept_(n)) files.push_back(p);
            if (files.size() + dirs.size() > 2000) break;
        }
        closedir(d);
        std::sort(files.begin(), files.end());
        std::sort(dirs.begin(), dirs.end());
        for (const std::string& f : files) if ((int)out.size() < kMost) out.push_back(f);
        if (depth > 0) for (const std::string& q : dirs) if ((int)out.size() < kMost) read(q, depth - 1, out);
    }
    Accept accept_;
    std::vector<std::string> files_;                  // the worker's
    mutable std::mutex lock_;
    std::vector<std::string> names_;                  // under lock_
};

// One knob, asked once a worker round. Gives a place when a hand has turned the knob and it has stood still for
// `rounds` rounds (so turning past ten files does not load ten files), else -1. 0 means: look in the folders again.
class Knob
{
public:
    int turned(int now, bool quiet, int rounds = 4)    // quiet: a project or program is coming in, not a hand
    {
        if (now != seen_) { seen_ = now; wait_ = rounds; if (quiet) done_ = now; return -1; }
        if (seen_ == done_ || (wait_ > 0 && --wait_ > 0)) return -1;
        done_ = seen_;
        return seen_;
    }
    void set(int place) { seen_ = done_ = place; wait_ = 0; }     // the plugin itself moved the knob
    bool idle() const { return seen_ == done_; }

private:
    int seen_ = 0, done_ = 0, wait_ = 0;
};
}  // namespace gcbanks
