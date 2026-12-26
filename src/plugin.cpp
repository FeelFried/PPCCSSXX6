// PPCCSSXX6: PCSX2 on the televisions of GTA VI.
// Copyright (C) 2026 Feel_Fried. SPDX-License-Identifier: GPL-3.0-or-later
//
// A TV in the game plays a Bink film. When the console is switched on, that film is made to stand still, the pictures of PCSX2's
// window are laid over its own, and PCSX2's sound goes the way of the film's (console.hpp). Nothing in the game's files or in its
// list of channels is changed.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include "MinHook.h"
#include "hear.hpp"
#include "loud.hpp"
#include "ps2.hpp"
#include "resample.hpp"
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>

namespace {
constexpr char VERSION[] = "PPCCSSXX6 1.0.0";
HMODULE me;
std::wstring mods, home;
FILE* journal;
std::mutex logm;  // mods: the folder this library is in; home: its own one there
void say(const char* f, ...) {
    std::lock_guard l(logm);
    if (!journal) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::fprintf(journal, "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a;
    va_start(a, f);
    std::vfprintf(journal, f, a);
    va_end(a);
    std::fputc('\n', journal);
    std::fflush(journal);
}
std::wstring wide(const std::string& s) {
    std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
std::string utf8(const std::wstring& w) {
    std::string s(size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
    return s;
}
std::string slurp(const std::wstring& p) {
    std::string s;
    if (FILE* f = _wfopen(p.c_str(), L"rb")) {
        char b[4096];
        for (size_t n; s.size() < 65536 && (n = std::fread(b, 1, sizeof b, f)) > 0;) s.append(b, n);
        std::fclose(f);
    }
    return s;
}
bool spit(const std::wstring& p, const std::string& s) {
    FILE* f = _wfopen(p.c_str(), L"wb");
    if (!f) return false;
    const bool ok = std::fwrite(s.data(), 1, s.size(), f) == s.size();
    return !std::fclose(f) && ok;
}
bool peek(const void* p, void* o, size_t n) {
    SIZE_T k = 0;
    return ReadProcessMemory(GetCurrentProcess(), p, o, n, &k) && k == n;
}

// ---- settings.txt. It is read again while the game runs.
struct Setting {
    const char* name;
    int value, least, most;
    const char* help;
};
Setting settings[] = {
    {"volume", 100, 0, 1000,
     "; Change a value and save the file: it takes effect at once, only the paths wait for the next start of PCSX2.\r\n\r\n; "
     "Loudness in percent. The game's own volume and the distance to the TV act on top of it.\r\n"},
    {"sound_reserve_ms", 40, 0, 500,
     "\r\n; How much sound is kept in reserve, in milliseconds. Less brings it closer to the picture. If the sound crackles or "
     "breaks off, use more.\r\n; After a change the sound is gone for about a second.\r\n"},
    {"distance_cm", 200, 50, 1000,
     "\r\n; How close to a TV that is on L3 switches the console on, in centimetres. In the TV's own menu it always does.\r\n"}};
enum { VOLUME, RESERVE, DISTANCE };
struct Words {
    const char* name;
    const char* help;
    std::string value;
};
Words words[] = {
    {"pcsx2",
     "\r\n; Where PCSX2 is, for example D:\\PCSX2\\pcsx2-qt.exe. Empty: it is looked for among the programs you have started "
     "before.\r\n",
     ""},
    {"game", "\r\n; A game to start at once, for example D:\\PS2\\Game.iso. Empty: PCSX2's Big Picture menu.\r\n", ""}};
enum { PROGRAM, GAME };
std::mutex setm;
uint64_t seen = 1;
ULONGLONG next_look = 0;
const char* find_setting(const std::string& s, const char* name) {
    const size_t n = std::strlen(name);
    for (size_t p = 0; (p = s.find(name, p)) != s.npos; p += n) {
        size_t l = p;
        while (l && (s[l - 1] == ' ' || s[l - 1] == '\t')) --l;
        size_t e = p + n;
        while (e < s.size() && (s[e] == ' ' || s[e] == '\t')) ++e;
        if ((!l || s[l - 1] == '\n' || uint8_t(s[l - 1]) == 0xBF) && e < s.size() && s[e] == '=') return s.c_str() + e + 1;
    }
    return nullptr;
}
std::wstring settings_file() {
    return home + L"\\settings.txt";
}
void complete_settings() {  // adds what the file does not have yet
    const std::string old = slurp(settings_file());
    std::string s = old;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    if (!s.empty()) s += "\r\n";
    bool more = false;
    for (const auto& x : settings)
        if (!find_setting(old, x.name)) {
            s += x.help;
            s += std::string(x.name) + " = " + std::to_string(x.value) + "\r\n";
            more = true;
        }
    for (const auto& x : words)
        if (!find_setting(old, x.name)) {
            s += x.help;
            s += std::string(x.name) + " =\r\n";
            more = true;
        }
    if (more && !spit(settings_file(), s)) say("settings.txt cannot be written");
}
void look_at_settings() {  // (with setm)
    const auto t = GetTickCount64();
    if (t < next_look) return;
    next_look = t + 500;
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(settings_file().c_str(), GetFileExInfoStandard, &a)) return;
    const uint64_t w = uint64_t(a.ftLastWriteTime.dwHighDateTime) << 32 | a.ftLastWriteTime.dwLowDateTime;
    if (w == seen) return;
    const std::string s = slurp(settings_file());
    if (s.empty()) return;
    seen = w;
    for (auto& x : words)
        if (const char* k = find_setting(s, x.name)) {
            std::string v(k, std::strcspn(k, "\r\n"));
            while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '"')) v.pop_back();
            v.erase(0, std::min(v.size(), v.find_first_not_of(" \t\"")));
            x.value = v;
        }
    for (auto& x : settings) {
        int v;
        const char* k = find_setting(s, x.name);
        if (k && std::sscanf(k, "%d", &v) == 1) {
            v = std::clamp(v, x.least, x.most);
            if (v != x.value) say("%s is %d now", x.name, v);
            x.value = v;
        }
    }
}
int setting(int which) {
    std::lock_guard l(setm);
    look_at_settings();
    return settings[which].value;
}
std::wstring word(int which) {
    std::lock_guard l(setm);
    look_at_settings();
    return wide(words[which].value);
}

// ---- Bink: a film, its pictures, and its sounds. Only what is used here.
struct Plane {
    uint8_t* at;
    uint32_t there, pitch;
};
struct Buffers {
    uint32_t total, yw, yh, cw, ch, now;
    Plane sets[3][5];
};
struct Head {
    uint32_t w, h, frames, now, last, num, div;
};
using Open = Head* (*)(const char*, void*, uint32_t);
using Close = void (*)(Head*);
using Register = void (*)(Head*, Buffers*);
using Do = int (*)(Head*);
using Wait = int (*)(Head*, int);
using Goto = void (*)(Head*, uint32_t, int);
using Multi = int (*)(Head*, uint32_t*, int);
Open o_open;
Close o_close, o_next;
Register o_register;
Do o_do, o_due, o_skip;
Wait o_wait, o_pause;
Goto o_goto;
Multi o_multi;

// Bink asks the game's sound for room and says when it is filled. While the console is on, it is told that there is none, and
// PCSX2's sound goes there.
struct Voice {
    using Lock = int (*)(char*, char**, uint32_t*);
    using Unlock = int (*)(char*, uint32_t);
    Lock lock;
    Unlock unlock;
    uint32_t rate;
    int ch;
};
std::map<char*, std::shared_ptr<Voice>> voices;
std::mutex vm;
constexpr size_t VOICES = 0x1b8, COUNT_OF = 0x12c, VOICE = 0x1c0, RATE = 0x34, CHANNELS = 0x38, LOCK = 0x178, UNLOCK = 0x180;
template <class T>
T& field(void* p, size_t at) {
    return *reinterpret_cast<T*>(static_cast<char*>(p) + at);
}
std::shared_ptr<Voice> voice(char* s) {
    std::lock_guard l(vm);
    const auto i = voices.find(s);
    return i == voices.end() ? nullptr : i->second;
}
std::atomic<char*> ours_only{nullptr};  // a sound that the console fills now, and Bink does not
int h_lock(char* s, char** p, uint32_t* n) {
    if (s == ours_only) return 0;
    const auto v = voice(s);
    return v ? v->lock(s, p, n) : 0;
}
void listen(Head* b) {
    char* all = field<char*>(b, VOICES);
    const uint32_t n = field<uint32_t>(b, COUNT_OF);
    if (!all || !n || n > 8) return;
    for (uint32_t i = 0; i < n; ++i) {
        char* s = all + i * VOICE;
        auto v = std::make_shared<Voice>();
        v->lock = field<Voice::Lock>(s, LOCK);
        v->unlock = field<Voice::Unlock>(s, UNLOCK);
        v->rate = field<uint32_t>(s, RATE);
        v->ch = field<int>(s, CHANNELS);
        if (v->lock == h_lock) continue;
        if (!v->lock || !v->unlock || v->ch < 1 || v->ch > 8 || v->rate < 8000 || v->rate > 192000) {
            say("the TV's sound is not understood (%u, %d)", v->rate, v->ch);
            continue;
        }
        {
            std::lock_guard l(vm);
            voices[s] = v;
        }
        field<Voice::Lock>(s, LOCK) = h_lock;
    }
}
// (called when the film is closed, and nothing asks for its sound any more)
void forget(char* all, uint32_t n) {
    if (!all || n > 8) return;
    std::lock_guard l(vm);
    for (uint32_t i = 0; i < n; ++i) voices.erase(all + i * VOICE);
}

void lay_picture(Plane* set, const uint8_t* s, uint32_t W, uint32_t H) {
    const size_t luma = size_t(W) * H, chroma = size_t(W / 2) * (H / 2);
    const uint8_t* from[3] = {s, s + luma + chroma, s + luma};  // Y, V, U: as Bink has them
    for (int i = 0; i < 3; ++i) {
        const Plane& p = set[i];
        if (!p.there || !p.at) continue;
        const uint32_t w = i ? W / 2 : W, h = i ? H / 2 : H;
        for (uint32_t y = 0; y < h; ++y) std::memcpy(p.at + size_t(y) * p.pitch, from[i] + size_t(y) * w, w);
    }
}
#include "console.hpp"

Head* h_open(const char* n, void* o, uint32_t f) {
    Head* b = o_open(n, o, f);
    if (b) console::opened(b);
    return b;
}
void h_close(Head* b) {
    console::closed(b);
    char* all = b ? field<char*>(b, VOICES) : nullptr;
    const uint32_t n = b ? field<uint32_t>(b, COUNT_OF) : 0;
    o_close(b);
    forget(all, n);
}
void h_register(Head* b, Buffers* f) {
    o_register(b, f);
    console::registered(b, f);
}
int h_due(Head* b) {
    console::polled(b);
    return console::has(b) ? !console::fresh() : o_due(b);
}
int h_skip(Head* b) {
    return console::has(b) ? 0 : o_skip(b);
}
void h_next(Head* b) {
    if (!console::has(b)) o_next(b);
}
int h_multi(Head* b, uint32_t* t, int n) {
    return console::has(b) ? 1 : o_multi(b, t, n);
}
int h_pause(Head* b, int p) {
    return console::has(b) ? console::want_pause(p) : o_pause(b, p);
}
void h_goto(Head* b, uint32_t n, int f) {
    if (!console::has(b)) o_goto(b, n, f);
}
int h_do(Head* b) {
    return console::has(b) ? console::show(b) : o_do(b);
}
int h_wait(Head* b, int us) {
    return console::has(b) ? console::show(b) : o_wait(b, us);
}

// The game's own table of Bink's functions. The program is 1.0.2.1; the names behind the table say whether it is.
struct Slot {
    uint32_t name, at;
    const char* what;
    void* ours;
    void** old;
};
const Slot SLOTS[] = {{0x6792d48, 0x67941c0, "BinkClose", (void*)h_close, (void**)&o_close},
                      {0x6792da8, 0x6794220, "BinkRegisterFrameBuffers", (void*)h_register, (void**)&o_register},
                      {0x6792d98, 0x6794210, "BinkOpenWithOptions", (void*)h_open, (void**)&o_open},
                      {0x6792d50, 0x67941c8, "BinkDoFrame", (void*)h_do, (void**)&o_do},
                      {0x6792d60, 0x67941d8, "BinkDoFrameAsyncWait", (void*)h_wait, (void**)&o_wait},
                      {0x6792d88, 0x6794200, "BinkGoto", (void*)h_goto, (void**)&o_goto},
                      {0x6792df0, 0x6794268, "BinkWait", (void*)h_due, (void**)&o_due},
                      {0x6792de0, 0x6794258, "BinkShouldSkip", (void*)h_skip, (void**)&o_skip},
                      {0x6792d90, 0x6794208, "BinkNextFrame", (void*)h_next, (void**)&o_next},
                      {0x6792d58, 0x67941d0, "BinkDoFrameAsyncMulti", (void*)h_multi, (void**)&o_multi},
                      {0x6792da0, 0x6794218, "BinkPause", (void*)h_pause, (void**)&o_pause}};
constexpr int COUNT = int(std::size(SLOTS));
bool code(void* p) {
    MEMORY_BASIC_INFORMATION m;
    return VirtualQuery(p, &m, sizeof m) && m.State == MEM_COMMIT &&
           (m.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}
bool connect(char* game, unsigned tries) {
    for (const auto& s : SLOTS) {
        uint64_t r = 0;
        char n[40]{};
        if (!peek(game + s.name, &r, 8) || r > 0x10000000 || !peek(game + r + 2, n, 39) || std::strcmp(n, s.what)) {
            say("this is not GTA VI 1.0.2.1 (%s); nothing is done", s.what);
            return false;
        }
    }
    for (unsigned t = 0; t < tries; ++t, Sleep(5)) {
        bool all = true;
        void* v[COUNT]{};
        for (int i = 0; i < COUNT; ++i)
            if (!peek(game + SLOTS[i].at, &v[i], 8) || uint64_t(v[i]) < 0x100000000ull || !code(v[i])) all = false;
        if (!all) continue;
        // (Raw-MP4, where this began, has the same console in it)
        if (const HMODULE raw = GetModuleHandleW(L"Raw-MP4.dll"); raw && GetProcAddress(raw, "Watch")) {
            say("Raw-MP4.dll is there and has this console already; nothing is done");
            return false;
        }
        for (int i = 0; i < COUNT; ++i) *SLOTS[i].old = v[i];
        for (const auto& s : SLOTS) {
            DWORD o;
            if (!VirtualProtect(game + s.at, 8, PAGE_READWRITE, &o)) {
                say("the table is closed, error %lu", GetLastError());
                return false;
            }
            InterlockedExchangePointer(reinterpret_cast<void**>(game + s.at), s.ours);
            VirtualProtect(game + s.at, 8, o, &o);
        }
        say("ready");
        console::pads(game);
        return true;
    }
    say("the game's Bink did not come");
    return false;
}
}  // namespace
// rundll32 PPCCSSXX6.dll,Watch <the game> <PCSX2>: PCSX2 is closed when the game is gone, however it went
extern "C" __declspec(dllexport) void CALLBACK Watch(HWND, HINSTANCE, LPSTR line, int) {
    unsigned long game = 0, other = 0;
    if (std::sscanf(line, "%lu %lu", &game, &other) != 2) return;
    const HANDLE g = OpenProcess(SYNCHRONIZE, FALSE, game);
    if (!g) return;
    const HANDLE o = OpenProcess(SYNCHRONIZE, FALSE, other);
    const HANDLE both[2] = {g, o ? o : g};
    if (WaitForMultipleObjects(o ? 2 : 1, both, FALSE, INFINITE) == WAIT_OBJECT_0) ps2::end(other);
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, void*) {
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    {
        wchar_t own[1024];
        GetModuleFileNameW(nullptr, own, 1024);
        std::wstring s = own;
        for (auto& c : s) c = towlower(c);
        if (s.ends_with(L"rundll32.exe")) return TRUE;
    }
    me = h;
    DisableThreadLibraryCalls(h);
    wchar_t p[1024];
    GetModuleFileNameW(h, p, 1024);
    mods = p;
    mods.resize(mods.rfind(L'\\'));
    home = mods + L"\\PPCCSSXX6";
    CreateDirectoryW(home.c_str(), nullptr);
    journal = _wfopen((home + L"\\log.txt").c_str(), L"w");
    say("%s", VERSION);
    complete_settings();
    console::begin();
    if (HANDLE t = CreateThread(
            nullptr, 0,
            [](void*) -> DWORD {
                connect(reinterpret_cast<char*>(GetModuleHandleW(nullptr)), 60000);
                return 0;
            },
            nullptr, 0, nullptr))
        CloseHandle(t);
    return TRUE;
}
