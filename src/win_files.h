// win_files.h - Windows stand-ins for the few POSIX folder calls this plugin uses (opendir/readdir/mkdir), and the
// places a desktop user keeps files. Included only when _WIN32 is defined; MPC builds never see it.
// The same file is used by Grit, Strain, Strataz, Revolver and HyperNova: change all copies together.
// SPDX-License-Identifier: MIT
//
// On an MPC the user's files live on the drive that holds the plugin. On Windows the plugin sits in Program Files,
// which cannot be written, so the user's Documents folder takes the drive's place ("Documents/Grit Samples", ...).
// Worker thread or constructor only (I/O, allocation), never process().
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <direct.h>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace winfs {

enum { DT_UNKNOWN = 0, DT_DIR = 4, DT_REG = 8, DT_LNK = 10 };

struct dirent { char d_name[MAX_PATH]; unsigned char d_type; };
struct DIR { HANDLE h; WIN32_FIND_DATAA fd; bool pending; dirent ent; };

// No "insert a disk" box from an empty card reader.
struct QuietErrors
{
    DWORD old = 0;
    QuietErrors() { ::SetThreadErrorMode(SEM_FAILCRITICALERRORS, &old); }
    ~QuietErrors() { ::SetThreadErrorMode(old, nullptr); }
};

inline DIR* opendir(const char* path)
{
    QuietErrors q;
    WIN32_FIND_DATAA fd;
    HANDLE h = ::FindFirstFileA((std::string(path) + "/*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return nullptr;
    DIR* d = new DIR();
    d->h = h; d->fd = fd; d->pending = true;
    return d;
}
inline dirent* readdir(DIR* d)
{
    for (;;)
    {
        if (!d->pending && !::FindNextFileA(d->h, &d->fd)) return nullptr;
        d->pending = false;
        // hidden and system entries: "My Music" junctions, $RECYCLE.BIN, ...
        if (d->fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        lstrcpynA(d->ent.d_name, d->fd.cFileName, MAX_PATH);
        d->ent.d_type = (d->fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? DT_DIR : DT_REG;
        return &d->ent;
    }
}
inline int closedir(DIR* d) { ::FindClose(d->h); delete d; return 0; }
inline int mkdir(const char* path, int) { return ::_mkdir(path); }
inline int rmdir(const char* path) { return ::_rmdir(path); }

inline std::string slashes(std::string s)
{
    for (char& c : s) if (c == '\\') c = '/';
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}
// CSIDL folder (0x05 Documents, 0x0d Music, 0x10 Desktop), following OneDrive and other redirections
inline std::string shellFolder(int csidl, const char* fallback)
{
    std::string out;
    if (HMODULE m = ::LoadLibraryA("shell32.dll"))
    {
        typedef HRESULT (WINAPI *Fn)(HWND, int, HANDLE, DWORD, LPSTR);
        char buf[MAX_PATH] = { 0 };
        if (Fn fn = (Fn)(void*)::GetProcAddress(m, "SHGetFolderPathA"))
            if (fn(nullptr, csidl, nullptr, 0, buf) == 0) out = slashes(buf);
        ::FreeLibrary(m);
    }
    if (out.empty()) if (const char* home = std::getenv("USERPROFILE")) out = slashes(home) + "/" + fallback;
    return out;
}
inline std::string documents()
{
    char t[MAX_PATH];                                                // tests (host_sim) keep out of the real Documents
    const DWORD n = ::GetEnvironmentVariableA("MPC_USER_FOLDER", t, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return slashes(t);
    return shellFolder(0x05, "Documents");
}

typedef std::vector<std::pair<std::string, std::string>> Places;   // name shown, path
inline Places homePlaces()
{
    Places p;
    p.emplace_back("Documents", documents());
    p.emplace_back("Music", shellFolder(0x0d, "Music"));
    p.emplace_back("Desktop", shellFolder(0x10, "Desktop"));
    if (const char* home = std::getenv("USERPROFILE")) p.emplace_back("Downloads", slashes(home) + "/Downloads");
    return p;
}
// the home folders, then every fixed or removable drive (network drives can hang, so they are left out)
inline Places allPlaces()
{
    QuietErrors q;
    Places p = homePlaces();
    const DWORD mask = ::GetLogicalDrives();
    for (int i = 0; i < 26; ++i)
    {
        if (!(mask & (1u << i))) continue;
        const std::string d = std::string(1, (char)('A' + i)) + ":";
        const UINT t = ::GetDriveTypeA((d + "/").c_str());
        if (t == DRIVE_FIXED || t == DRIVE_REMOVABLE) p.emplace_back("Drive " + d, d);
    }
    return p;
}

}  // namespace winfs
