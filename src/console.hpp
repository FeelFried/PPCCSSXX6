// (part of plugin.cpp) The console on the TV: while it is on, the film the TV plays stands still, and PCSX2's pictures lie over
// it. It is no channel: nothing is added to the TV's list. L3 begins it at a TV that is on; L3 and R3 together for a while end
// it, and the film goes on where it was.
namespace console {
constexpr uint32_t L3 = 9, R3 = 10;
constexpr ULONGLONG LONG_PRESS = 700;
struct Known {
    Buffers* b = nullptr;
    ULONGLONG shown = 0;
};
std::map<Head*, Known> known_films;
std::mutex cm;
std::atomic<Head*> target{nullptr};
std::atomic<bool> on{false};
std::atomic<ULONGLONG> last_poll{0};
// What the script for the hint reads (scripts\ppccssxx6.luau)
struct Status {
    uint32_t magic = 0x54325350, size = 16;
    std::atomic<uint32_t> state{0}, beat{0};
} status;
std::mutex shotm;
std::shared_ptr<ps2::Shot> shot;
uint64_t shown_no = 0;
std::atomic<uint32_t> want_w{1280}, want_h{720};
std::atomic<uint32_t> laid{0},
    lateness{0};  // since the last line in the log: pictures on the TV, and tenths of a millisecond since they were in the window
int64_t clock_now() {
    static LARGE_INTEGER q{};
    if (!q.QuadPart) QueryPerformanceFrequency(&q);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return int64_t(double(t.QuadPart) * 1e7 / double(q.QuadPart));
}
// The sound that the film on the TV had open is what the console plays through (feedm)
struct Out {
    char* sound = nullptr;
    std::shared_ptr<Voice> voice;
} out;
std::mutex feedm;
struct Kept {
    bool there = false;
    uint32_t now = 0;
    int paused = 0;
    std::vector<uint8_t> bytes[3][5];
} kept;  // the film's own pictures (only the film's thread)
bool has(Head* b) {
    return b && target.load(std::memory_order_acquire) == b;
}
ps2::Colours film_colours;  // (with shotm)
ps2::Colours colours() {
    std::lock_guard l(shotm);
    return film_colours;
}
std::shared_ptr<ps2::Shot> newest() {
    std::lock_guard l(shotm);
    return shot;
}
bool fresh() {
    const auto s = newest();
    return s && s->no != shown_no;
}
int want_pause(int p) {
    const int was = kept.paused;
    kept.paused = p;
    return was;
}

// The film on the screen of the TV that the player has: the game's script tells the engine which of its eight films that is, and
// -1 when the TV goes off
char* program = nullptr;
std::atomic<int> tv_slot{-1};
std::atomic<uint32_t> tv_id{0};
std::atomic<Head*> tv_film{nullptr};
void opened(Head* b) {
    std::lock_guard l(cm);
    known_films[b] = Known{};
}
using Screen = bool (*)(void*, uint32_t, int);
Screen o_screen;
bool h_screen(void* tv, uint32_t where, int slot) {
    // (its number in the engine is looked up now: a mod for the TV's channels may lend a film its number for this call only)
    const uint32_t id =
        program && slot >= 0 && slot < 8 ? *reinterpret_cast<uint32_t*>(program + 0xab42de0 + 0x60 + 4 * slot) : 0;
    tv_id = id;
    const int was = tv_slot.exchange(slot);
    static std::atomic<int> told{0};
    if (was != slot && told++ < 300) say("TV: film %d", slot);
    if (slot < 0) tv_film = nullptr;
    return o_screen(tv, where, slot);
}
// From its number to Bink's own record of it, as the engine goes; once a frame
void look_at_tv() {
    const int n = tv_slot;
    Head* b = nullptr;
    if (n >= 0 && n < 8 && program) {
        char* const lock = program + 0xaad44e0;
        reinterpret_cast<void (*)(void*)>(program + 0x4b40)(lock);
        if (const uint32_t id = tv_id)
            if (char* const film = reinterpret_cast<char* (*)(uint32_t)>(program + 0x51b60)(id))
                if (char* const made = *reinterpret_cast<char**>(film + 8))
                    if (*reinterpret_cast<uint8_t*>(made + 0x1c4) == 9) b = *reinterpret_cast<Head**>(made + 0x50);
        reinterpret_cast<void (*)(void*)>(program + 0x4d9dab0)(lock);
    }
    if (tv_film.exchange(b) != b && b) {
        static std::atomic<int> told{0};
        if (told++ < 200) say("TV: film %d is %ux%u, %u pictures", n, b->w, b->h, b->frames);
    }
}
void registered(Head* b, Buffers* f) {
    std::lock_guard l(cm);
    const auto i = known_films.find(b);
    if (i != known_films.end()) i->second.b = f;
}
void closed(Head* b) {
    if (has(b)) {
        std::lock_guard l(feedm);
        out = Out{};
        ours_only = nullptr;
    }
    {
        std::lock_guard l(cm);
        known_films.erase(b);
    }
    if (has(b)) {
        target = nullptr;
        kept = Kept{};
        say("console: the TV's film was closed");
    }
}

// The film stands still from here. Its two pictures are kept, since the next ones are made out of them.
void take(Head* b, Buffers* f) {
    kept = Kept{};
    kept.now = f->now;
    char* const s = field<uint32_t>(b, COUNT_OF) ? field<char*>(b, VOICES) : nullptr;
    if (s && field<Voice::Lock>(s, LOCK) != h_lock) listen(b);
    o_pause(b, 1);
    if (s)
        if (auto v = voice(s)) {
            std::lock_guard l(feedm);
            ours_only = s;
            out = Out{s, v};
            field<void (*)(char*, int)>(s, 0x198)(s, 0);
            say("console: the TV's sound: %u a second, %d channels", v->rate, v->ch);
        }
    if (!s) say("console: the film has no sound, PCSX2 plays its own itself");
    for (uint32_t k = 0; k < std::min<uint32_t>(f->total, 3); ++k)
        for (int i = 0; i < 3; ++i) {
            const Plane& p = f->sets[k][i];
            if (p.there && p.at) kept.bytes[k][i].assign(p.at, p.at + size_t(p.pitch) * (i ? b->h / 2 : b->h));
        }
    const float* m = reinterpret_cast<const float*>(reinterpret_cast<const char*>(b) + 0x60);
    ps2::Colours c;
    const bool good = c.of(m, m + 4, m + 8, m + 12);
    {
        std::lock_guard l(shotm);
        film_colours = c;
    }
    say("console: the film's colours: Cr %.3f %.3f %.3f, Cb %.3f %.3f %.3f, Y %.3f, add %.3f %.3f %.3f%s; black is %.0f", m[0],
        m[1], m[2], m[4], m[5], m[6], m[12], m[8], m[9], m[10], good ? "" : " (not understood)", c.k[0][3] * 255);
    kept.there = true;
    want_w = b->w & ~1u;
    want_h = b->h & ~1u;
    shown_no = 0;
    target.store(b, std::memory_order_release);
    say("console: on the TV, %ux%u", b->w, b->h);
}
void give_back(Head* b, Buffers* f) {
    {
        std::lock_guard l(feedm);
        if (out.sound) field<void (*)(char*, int)>(out.sound, 0x198)(out.sound, 1);
        out = Out{};
        ours_only = nullptr;
    }
    if (kept.there) {
        for (uint32_t s = 0; s < std::min<uint32_t>(f->total, 3); ++s)
            for (int i = 0; i < 3; ++i) {
                const Plane& p = f->sets[s][i];
                if (!kept.bytes[s][i].empty() && p.at) std::memcpy(p.at, kept.bytes[s][i].data(), kept.bytes[s][i].size());
            }
        f->now = kept.now;
    }
    const int paused = kept.paused;
    target.store(nullptr, std::memory_order_release);
    kept = Kept{};
    if (!paused) o_pause(b, 0);
    say("console: the film goes on");
}
// Asked by the film's own thread whether a picture is due; the only place where the film stops and goes on
void polled(Head* b) {
    Buffers* f = nullptr;
    const auto now = GetTickCount64();
    Head* const seen = tv_film;
    {
        std::lock_guard l(cm);
        const auto i = known_films.find(b);
        if (i == known_films.end()) return;
        i->second.shown = now;
        f = i->second.b;
    }
    if (has(b)) {
        last_poll = now;
        if (!on || (seen && seen != b)) give_back(b, f);
        return;
    }
    if (on && !target && b == seen && f && f->total >= 1 && b->last) {
        last_poll = now;
        take(b, f);
    }
}
bool tv_on() {
    Head* const b = tv_film;
    if (!b) return false;
    const auto now = GetTickCount64();
    std::lock_guard l(cm);
    const auto i = known_films.find(b);
    return i != known_films.end() && i->second.b && now - i->second.shown < 1000;
}
int show(Head* b) {
    Buffers* f = nullptr;
    {
        std::lock_guard l(cm);
        const auto i = known_films.find(b);
        if (i != known_films.end()) f = i->second.b;
    }
    const auto s = newest();
    if (!f || !s || s->no == shown_no) return 1;
    if (s->w != (b->w & ~1u) || s->h != (b->h & ~1u)) {
        shown_no = s->no;
        return 1;
    }
    const uint32_t to = f->total > 1 ? (f->now + 1) % std::min<uint32_t>(f->total, 3) : 0;
    lay_picture(f->sets[to], s->data.data(), s->w, s->h);
    f->now = to;
    shown_no = s->no;
    ++laid;
    if (s->at) lateness += uint32_t(std::clamp<int64_t>((clock_now() - s->at) / 1000, 0, 100000));
    return 1;
}

// Gives the TV sound, as much as it has room for. How many moments of it (of the sound's own rate and channels) were taken.
size_t feed(const int16_t* x, size_t n, const std::shared_ptr<Voice>& of) {
    std::lock_guard l(feedm);
    char* const s = out.sound;
    if (!s || out.voice != of) return n;
    const size_t one = 2 * of->ch;
    size_t done = 0;
    while (done < n && field<int (*)(char*)>(s, 0x170)(s)) {
        char* p = nullptr;
        uint32_t room = 0;
        if (!of->lock(s, &p, &room) || !p || room < one) break;
        const size_t k = std::min<size_t>(n - done, room / one);
        std::memcpy(p, x + done * of->ch, k * one);
        of->unlock(s, uint32_t(k * one));
        done += k;
    }
    return done;
}
std::shared_ptr<Voice> sounding() {
    std::lock_guard l(feedm);
    return out.voice;
}
// Heard sound (48000, two channels) on its way to the TV
class Pipe {
public:
    void put(const float* x, size_t n) {
        const auto v = sounding();
        if (!v) {
            left_.clear();
            return;
        }
        // The film has filled the game's own store of sound beyond what is reached here, and as long as something is there, all
        // that follows comes that much later. So it is let run dry first; then a small reserve goes in, and the sound right after
        // it.
        const auto t = GetTickCount64();
        const int reserve = setting(RESERVE);
        if (v != voice_ || reserve != reserve_) {
            reserve_ = reserve;
            dry_at_ = t + 1500;
        }
        if (v != voice_) {
            voice_ = v;
            left_.clear();
            loud_ = Loud{};
            rate_.set(48000, v->rate, v->ch);
        }
        if (dry_at_) {
            if (t < dry_at_) return;
            dry_at_ = 0;
            left_.assign(size_t(v->rate) * reserve / 1000 * v->ch, 0);
            say("console: the store of sound is dry, %d ms in reserve", reserve);
        }
        const size_t was = left_.size(), got = rate_.run(x, n, left_);
        if (got) loud_.run(left_.data() + was, got, v->ch, v->rate, setting(VOLUME) * 0.01f);
        const size_t late = size_t(v->rate) * v->ch / 1000;
        if (left_.size() > size_t(80 + reserve) * late) {
            left_.erase(left_.begin(), left_.end() - 20 * late);
            ++cut;
        }  // never further behind the picture than that
        push();
    }
    void push() {
        if (!voice_ || left_.empty()) return;
        const size_t k = feed(left_.data(), left_.size() / voice_->ch, voice_);
        given += k;
        left_.erase(left_.begin(), left_.begin() + k * voice_->ch);
    }
    uint64_t given = 0;
    unsigned cut = 0;

private:
    ULONGLONG dry_at_ = 0;
    int reserve_ = -1;
    std::shared_ptr<Voice> voice_;
    Resampler rate_;
    std::vector<int16_t> left_;
    Loud loud_;
};

// ---- PCSX2's side: one thread, while the console is on
uint64_t made = 0;
void put(std::vector<uint8_t>&& d, uint32_t w, uint32_t h, int64_t at = 0) {
    auto s = std::make_shared<ps2::Shot>();
    s->w = w;
    s->h = h;
    s->data = std::move(d);
    s->no = ++made;
    s->at = at;
    std::lock_guard l(shotm);
    shot = std::move(s);
}
void waiting(bool wrong) {  // a small bar that runs until PCSX2 has a picture
    const uint32_t w = want_w, h = want_h;
    std::vector<uint8_t> d(size_t(w) * h * 3 / 2, 128);
    std::memset(d.data(), std::clamp(int(colours().k[0][3] * 255 + 0.5f), 0, 64), size_t(w) * h);
    const uint32_t L = w / 4, x0 = (w - L) / 2, y0 = h / 2, t = std::max(4u, h / 120),
                   run = uint32_t(GetTickCount64() / 8 % (L + L / 3));
    for (uint32_t y = y0; y < y0 + t; ++y)
        for (uint32_t x = 0; x < L; ++x) d[size_t(y) * w + x0 + x] = wrong ? 90 : x <= run && x + L / 3 > run ? 200 : 45;
    if (wrong)
        for (uint32_t y = y0 / 2; y < (y0 + t) / 2; ++y)
            std::memset(d.data() + size_t(w) * h + size_t(w / 2) * (h / 2) + size_t(y) * (w / 2) + x0 / 2, 220, L / 2);
    put(std::move(d), w, h);
}
std::atomic<DWORD> emulator{0};
std::atomic<bool> asleep{false}, closing{false};
float loudness = 1;
void listen_to(DWORD process, const std::atomic<bool>& stop) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    {
        ps2::Hear hear(say);
        Pipe pipe;
        ps2::Unwhisper back;
        ULONGLONG looked = 0, told = GetTickCount64();
        bool said = false;
        std::vector<float> x;
        float top = 0;
        if (hear.open(process))
            while (!stop) {
                const auto t = GetTickCount64();
                if (t - looked > 250) {
                    looked = t;
                    if (sounding()) {
                        if (ps2::mixer(process, true, loudness))
                            back.changed = t;
                        else if (!back.changed)
                            back.changed = t;
                    } else
                        ps2::mixer(process, false, loudness);
                }
                hear.next([&](const float* d, size_t n) {
                    x.assign(n * 2, 0.0f);
                    if (d) {
                        const float f = back.factor(d, n * 2);
                        for (size_t i = 0; i < n * 2; ++i) {
                            x[i] = d[i] * f;
                            top = std::max(top, std::fabs(x[i]));
                        }
                    }
                    pipe.put(x.data(), n);
                });
                pipe.push();
                if (back.known() && !said) {
                    said = true;
                    say("console: PCSX2's sound goes through the TV (heard %s Windows' mixer)",
                        back.before() ? "before" : "after");
                }
                if (t - told > 10000) {
                    say("console: sound: %.0f a second to the TV, loudest %.2f, cut %u times", pipe.given * 1000.0 / (t - told),
                        top, pipe.cut);
                    told = t;
                    pipe.given = 0;
                    pipe.cut = 0;
                    top = 0;
                }
            }
    }
    ps2::mixer(process, false, loudness);
    CoUninitialize();
}
DWORD start() {
    std::wstring exe = word(PROGRAM);
    if (exe.empty() || GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (!exe.empty()) say("console: there is no %s", utf8(exe).c_str());
        exe = ps2::remembered();
    }
    if (exe.empty()) {
        say("console: PCSX2 does not run and was not found; pcsx2 in settings.txt says where it is");
        return 0;
    }
    const std::wstring film = word(GAME);
    std::wstring line = L"\"" + exe + L"\" " +
                        (film.empty() ? L"-bigpicture -nofullscreen" : L"-batch -nofullscreen -- \"" + film + L"\""),
                 dir = exe.substr(0, exe.find_last_of(L"\\/"));
    STARTUPINFOW i{};
    i.cb = sizeof i;
    i.dwFlags = STARTF_USESHOWWINDOW;
    i.wShowWindow = SW_SHOWNOACTIVATE;
    PROCESS_INFORMATION p{};
    LockSetForegroundWindow(LSFW_LOCK);
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &i, &p)) {
        say("console: %s cannot be started, error %lu", utf8(exe).c_str(), GetLastError());
        return 0;
    }
    CloseHandle(p.hThread);
    CloseHandle(p.hProcess);
    say("console: started %s", utf8(line).c_str());
    return p.dwProcessId;
}
void watch(DWORD other) {  // (see Watch)
    static DWORD watched = 0;
    if (watched == other) return;
    watched = other;
    wchar_t own[1024], sys[MAX_PATH];
    GetModuleFileNameW(me, own, 1024);
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring line = std::wstring(L"\"") + sys + L"\\rundll32.exe\" \"" + own + L"\",Watch " +
                        std::to_wstring(GetCurrentProcessId()) + L" " + std::to_wstring(other);
    STARTUPINFOW i{};
    i.cb = sizeof i;
    PROCESS_INFORMATION p{};
    if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &i, &p)) {
        CloseHandle(p.hThread);
        CloseHandle(p.hProcess);
    }
}
void run() {
    if (const auto f = ps2::from<HANDLE(WINAPI*)(HANDLE)>(L"user32.dll", "SetThreadDpiAwarenessContext")) f(HANDLE(-4));
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    const HWND front = GetForegroundWindow();
    DWORD id = 0;
    if (front) GetWindowThreadProcessId(front, &id);
    const HWND game = id == GetCurrentProcessId() ? front : nullptr;
    while (closing) {
        waiting(false);
        Sleep(50);
    }
    static ps2::Capture capture(say);
    static HWND low = nullptr;
    emulator = ps2::running();
    bool failed = false;
    ULONGLONG since = GetTickCount64(), told = since, missing = 0;
    unsigned pictures = 0;
    laid = 0;
    lateness = 0;
    if (emulator && asleep) ps2::hold(emulator, false);
    asleep = false;
    if (!emulator) emulator = start();
    if (emulator)
        watch(emulator);
    else
        failed = true;
    status.state = failed ? ps2::NOT_FOUND : ps2::STARTING;
    ULONGLONG looked = 0;
    ps2::Place place;
    std::vector<uint8_t> d;
    if (const auto f = ps2::from<UINT(WINAPI*)(UINT)>(L"winmm.dll", "timeBeginPeriod")) f(1);
    std::atomic<bool> hush{false};
    std::thread ear;
    if (!failed) ear = std::thread([&hush, id = DWORD(emulator)] { listen_to(id, hush); });
    while (on) {
        const auto t = GetTickCount64();
        if ((last_poll && t - last_poll > 3000) || (!last_poll && t - since > 3000) || tv_slot < 0) {
            say("console: the TV is off");
            on = false;
            break;
        }
        if (failed) {
            waiting(true);
            Sleep(100);
            if (t - since > 4000) on = false;
            continue;
        }
        if (t - looked > (capture.window() ? 500 : 150)) {
            looked = t;
            const auto p = ps2::find_window(emulator);
            if (p.window) {
                missing = 0;
                if (p.window != capture.window()) {
                    if (capture.open(p.window))
                        say("console: PCSX2's window %ldx%ld", p.inside.right - p.inside.left, p.inside.bottom - p.inside.top);
                    else {
                        failed = true;
                        since = t;
                        status.state = ps2::FAILED;
                    }
                }
                place = p;
                if (low != p.window) {
                    low = p.window;
                    SetWindowPos(low, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                }
            } else {
                capture.close();
                if (!missing) missing = t;
                const HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, emulator);
                const bool gone = !h || WaitForSingleObject(h, 0) == WAIT_OBJECT_0;
                if (h) CloseHandle(h);
                if (gone) {
                    const DWORD again = ps2::running();
                    if (again)
                        emulator = again;
                    else {
                        say("console: PCSX2 was closed");
                        on = false;
                        break;
                    }
                } else if (t - missing > 60000) {
                    say("console: PCSX2 shows no window");
                    on = false;
                    break;
                }
            }
            // PCSX2 comes to the front as it starts; the game is to stay there
            if (game && t - since < 20000) {
                const HWND f = GetForegroundWindow();
                DWORD w = 0;
                if (f) GetWindowThreadProcessId(f, &w);
                if (f != game && w == emulator) {
                    SetWindowPos(f, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
                    const DWORD other = GetWindowThreadProcessId(f, nullptr), own = GetCurrentThreadId();
                    AttachThreadInput(own, other, TRUE);
                    SetForegroundWindow(game);
                    AttachThreadInput(own, other, FALSE);
                    say("console: the game's window is in front again");
                }
            }
        }
        int64_t at = 0;
        capture.colours = colours();
        if (capture.window() && capture.next(place.inside, want_w, want_h, d, at)) {
            ++pictures;
            if (on && status.state != ps2::PLAYING) {
                status.state = ps2::PLAYING;
                say("console: the first picture, %.1f s", (t - since) / 1000.0);
            }
            put(std::move(d), want_w, want_h, at);
            d.clear();
        } else if (status.state != ps2::PLAYING) {
            waiting(false);
            Sleep(30);
        } else
            Sleep(1);
        if (t - told > 10000) {
            const uint32_t n = laid.exchange(0), late = lateness.exchange(0);
            say("console: %.1f pictures a second from PCSX2, %.1f on the TV, %.0f ms after they were in its window",
                pictures * 1000.0 / (t - told), n * 1000.0 / (t - told), n ? late * 0.1 / n : 0.0);
            told = t;
            pictures = 0;
        }
    }
    if (const auto f = ps2::from<UINT(WINAPI*)(UINT)>(L"winmm.dll", "timeEndPeriod")) f(1);
    hush = true;
    if (ear.joinable()) ear.join();
    capture.close();
    LockSetForegroundWindow(LSFW_UNLOCK);
    if (emulator && ps2::running() == emulator) {
        ps2::hold(emulator, true);
        asleep = true;
        say("console: off, PCSX2 sleeps");
    } else {
        emulator = 0;
        say("console: off");
    }
}
void shut_down(const char* why) {
    const DWORD id = emulator;
    if (!id || on || closing.exchange(true)) return;
    emulator = 0;
    asleep = false;
    say("console: PCSX2 is closed: %s", why);
    std::thread([id] {
        ps2::end(id);
        closing = false;
    }).detach();
}
void switch_on() {
    static std::atomic<bool> runs{false};
    if (on || runs.exchange(true)) return;
    last_poll = 0;
    {
        std::lock_guard l(shotm);
        shot = nullptr;
    }
    on = true;
    say("console: on");
    std::thread([] {
        run();
        on = false;
        runs = false;
    }).detach();
}

// ---- Where the player is, and whether the TV's menu is open: the game's functions for scripts are asked
struct Call {
    void* in;
    void* out;
    int state;
    int rest[64];
};
using Native = void (*)(Call*);
uint64_t ask(size_t at, const void* in, size_t n, void* out = nullptr, size_t m = 0) {
    alignas(16) uint64_t a[8]{}, r[8]{};
    if (n) std::memcpy(a, in, n);
    Call c{};
    c.in = a;
    c.out = r;
    reinterpret_cast<Native>(program + at)(&c);
    if (m) std::memcpy(out, r, m);
    return r[0];
}
struct Spot {
    float x = 0, y = 0, z = 0;
    int inside = 0;
    bool there = false;
    float to(const Spot& o) const { return std::sqrt((x - o.x) * (x - o.x) + (y - o.y) * (y - o.y) + (z - o.z) * (z - o.z)); }
};
Spot player() {
    uint64_t me[3]{};
    ask(0x4504480, nullptr, 0, me, 16);
    Spot s;
    if (!me[0] && !me[1]) return s;
    me[2] = 1;
    float p[4]{};
    ask(0x3c09d00, me, 24, p, 16);
    s = {p[0], p[1], p[2], int(ask(0x3e85e00, me, 16)), std::isfinite(p[0]) && (p[0] || p[1])};
    return s;
}
float flat(const Spot& a, const Spot& b) {
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
}
Spot tv_place, console_place;
std::mutex spotm;
std::atomic<bool> menu_open{false};
// Whoever has the TV's menu open sits before it, which the game calls a scenario; the picture is then not always the game's own
// camera's either
bool sits() {
    uint64_t me[3]{};
    ask(0x4504480, nullptr, 0, me, 16);
    return (me[0] || me[1]) && (ask(0x445fc30, me, 16) & 1);
}
void look_at_menu() {
    static ULONGLONG next = 0;
    const auto t = GetTickCount64();
    if (t < next) return;
    next = t + 120;
    if (!tv_film || tv_slot < 0) {
        menu_open = false;
        return;
    }
    Spot at;
    {
        std::lock_guard l(spotm);
        at = tv_place;
    }
    const Spot p = player();
    const bool now = sits() && p.inside && (!at.there || flat(p, at) < 8);
    if (menu_open.exchange(now) != now) {
        static int told = 0;
        if (told++ < 60) say("TV: the player %s", now ? "sits before it" : "got up");
    }
}
void about_place() {  // twice a second, in a script's turn
    static std::atomic<ULONGLONG> next{0};
    auto n = next.load();
    const auto t = GetTickCount64();
    if (t < n || !next.compare_exchange_strong(n, t + 500)) return;
    static ULONGLONG away = 0;
    if (!emulator || on) {
        away = 0;
        return;
    }
    const Spot p = player();
    Spot c;
    {
        std::lock_guard l(spotm);
        c = console_place;
    }
    if (!p.there || !c.there) return;
    const float d = p.to(c);
    if ((c.inside && p.inside != c.inside && d > 8) || d > 60) {
        if (!away) away = t;
        if (t - away > 3000) {
            away = 0;
            say("console: the player is %.0f m away, in %d and not in %d", d, p.inside, c.inside);
            shut_down("the flat was left");
        }
    } else
        away = 0;
}
Native o_control;
void h_control(Call* c) {
    about_place();
    o_control(c);
}  // (some script asks for a button in every frame)
// Where the TV itself is: the script's call that puts a film on it names it. (The film goes off and on by itself as the TV leaves
// the picture and comes back, so where the player is at that moment says nothing.)
Native o_film_on;
void h_film_on(Call* c) {
    static uint64_t last[2]{};
    const uint64_t* in = static_cast<const uint64_t*>(c->in);
    if (c->state >= 0 && in && (in[0] || in[1]) && int(in[3]) >= 0) {
        Spot was;
        {
            std::lock_guard l(spotm);
            was = tv_place;
        }
        if (!was.there || last[0] != in[0] || last[1] != in[1]) {
            uint64_t tv[3] = {in[0], in[1], 1};
            float p[4]{};
            ask(0x3c09d00, tv, 24, p, 16);
            const Spot now{p[0], p[1], p[2], int(ask(0x3e85e00, tv, 16)), std::isfinite(p[0]) && (p[0] || p[1])};
            last[0] = in[0];
            last[1] = in[1];
            {
                std::lock_guard l(spotm);
                tv_place = now;
            }
            static int told = 0;
            if (told++ < 40) say("TV: it stands at %.1f %.1f %.1f, in %d", p[0], p[1], p[2], now.inside);
        }
    }
    o_film_on(c);
}
Spot the_tv() {
    std::lock_guard l(spotm);
    return tv_place;
}
bool in_menu() {
    return menu_open;
}
// In the menu, or in the same rooms and close to the TV
bool at_the_tv() {
    if (menu_open) return true;
    const Spot t = the_tv(), p = player();
    return t.there && p.there && p.inside && (!t.inside || t.inside == p.inside) && std::fabs(p.z - t.z) < 2 &&
           flat(p, t) < setting(DISTANCE) * 0.01f;
}
void console_begins() {
    const Spot p = player();
    std::lock_guard l(spotm);
    console_place = p;
    if (p.there)
        say("console: the player is at %.1f %.1f %.1f, in %d, %.1f m from the TV%s", p.x, p.y, p.z, p.inside, flat(p, tv_place),
            menu_open ? ", in its menu" : "");
}

// ---- The pad: the runner tells the game's pad object everything each frame; it is heard here first, and kept from the game
// while the console is on
bool held[16];
ULONGLONG both_since = 0;
std::atomic<ULONGLONG> quiet_until{0};
std::atomic<bool> keep_off{false};
using Button = void (*)(char*, uint32_t, uint32_t);
using Trigger = void (*)(char*, uint32_t, float, float, float);
using Stick = void (*)(char*, float, float);
Button o_button;
Trigger o_trigger;
Stick o_left, o_right;
void h_button(char* pad, uint32_t n, uint32_t down) {
    if (n == 2) look_at_tv();  // (the first of a frame's)
    if (n < 16) {
        const bool before = held[n];
        held[n] = down != 0;
        const auto t = GetTickCount64();
        if (n == L3 && down && !before && !keep_off && !on && !held[R3] && tv_on() && at_the_tv()) {
            console_begins();
            switch_on();
            keep_off = true;
        }
        if (n == 15) {  // the last of a frame's
            if (on && held[L3] && held[R3]) {
                if (!both_since)
                    both_since = t;
                else if (t - both_since > LONG_PRESS) {
                    say("console: L3 and R3");
                    on = false;
                    both_since = 0;
                }
            } else
                both_since = 0;
            bool any = false;
            for (bool x : held) any |= x;
            if (on || any) quiet_until = t + 150;
            if (keep_off && !on && t > quiet_until) keep_off = false;
            status.beat = uint32_t(t);
            look_at_menu();
            static ULONGLONG next_state = 0;
            if (!on && t > next_state) {
                next_state = t + 200;
                status.state = !tv_on() || !at_the_tv() ? ps2::NO_TV : in_menu() ? ps2::AT_MENU : ps2::READY;
            }
        }
    }
    o_button(pad, n, keep_off ? 0 : down);
}
void h_trigger(char* pad, uint32_t n, float pull, float a, float b) {
    o_trigger(pad, n, keep_off ? 0 : pull, a, b);
}
void h_left(char* pad, float x, float y) {
    o_left(pad, keep_off ? 0 : x, keep_off ? 0 : y);
}
void h_right(char* pad, float x, float y) {
    o_right(pad, keep_off ? 0 : x, keep_off ? 0 : y);
}
void pads(char* game) {
    static const uint8_t is[10] = {0xb8, 1, 0, 0, 0, 0xc4, 0xe2, 0x69, 0xf7, 0xc0};
    if (std::memcmp(game + 0x439eeb0, is, 10)) {
        say("console: the game's pad is not where it is known; L3 does nothing");
        return;
    }
    const struct {
        size_t at;
        void* ours;
        void** old;
    } all[] = {{0x13eb740, (void*)h_screen, (void**)&o_screen},
               {0x439eeb0, (void*)h_button, (void**)&o_button},
               {0x439eef0, (void*)h_trigger, (void**)&o_trigger},
               {0x1fec90, (void*)h_left, (void**)&o_left},
               {0x20cd2b0, (void*)h_right, (void**)&o_right}};
    static const uint8_t screen[10] = {0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0x85, 0xc9},
                         find[4] = {0x48, 0x83, 0xec, 0x28};
    if (std::memcmp(game + 0x13eb740, screen, 10) || std::memcmp(game + 0x51b60, find, 4)) {
        say("console: the TV's screen is not where it is known; L3 does nothing");
        return;
    }
    program = game;
    int r = MH_Initialize();
    if (r == MH_ERROR_ALREADY_INITIALIZED) r = 0;
    for (const auto& x : all)
        if (!r) r = MH_CreateHook(game + x.at, x.ours, x.old);
    if (!r) r = MH_EnableHook(MH_ALL_HOOKS);
    say(r ? "console: the pad cannot be heard (%d)" : "console: L3 at a TV begins it", r);
    if (!r) {
        if (MH_CreateHook(game + 0x3c17e40, (void*)h_film_on, (void**)&o_film_on) || MH_EnableHook(game + 0x3c17e40))
            say("console: the TV's place will not be known; L3 only in its menu");
        if (MH_CreateHook(game + 0x4bcf600, (void*)h_control, (void**)&o_control) || MH_EnableHook(game + 0x4bcf600))
            say("console: it will not be noticed when the flat is left");
    }
}
void begin() {  // the script finds the status by this file
    const std::wstring scripts = mods.substr(0, mods.find_last_of(L'\\')) + L"\\scripts", data = scripts + L"\\.data";
    if (GetFileAttributesW(scripts.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    CreateDirectoryW(data.c_str(), nullptr);
    char c[64];
    std::snprintf(c, sizeof c, "{\"at\":\"0x%llX\"}", (unsigned long long)&status);
    spit(data + L"\\ppccssxx6.json", c);
}
}  // namespace console
