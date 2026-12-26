// What one program plays: Windows hands it out as it is mixed (process loopback, Windows 10 2004 on). The program itself is made
// as good as silent meanwhile, and what was taken away from it is given back here, in full precision.
#pragma once
#include <audioclient.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include "ps2.hpp"
namespace ps2 {
inline constexpr float WHISPER = 0.004f;  // of its loudness, while the TV plays it
inline constexpr GUID AGILE = {0x94ea2b94, 0xe9cc, 0x49e0, {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}},
                      COMPLETION = {0x41d949ab, 0x9862, 0x444a, {0x80, 0xf6, 0xc2, 0x61, 0x33, 0x4d, 0xa5, 0xeb}},
                      ENUMERATOR_CLASS = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}},
                      ENUMERATOR = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}},
                      MANAGER2 = {0x77aa99a0, 0x1bd6, 0x484f, {0x8b, 0xc7, 0x2c, 0x65, 0x4c, 0x9a, 0x9b, 0x6f}},
                      CONTROL2 = {0xbfb7ff88, 0x7239, 0x4fc9, {0x8f, 0xa2, 0x07, 0xc9, 0x50, 0xbe, 0x9c, 0x6d}},
                      SIMPLE_VOLUME = {0x87ce5498, 0x68d6, 0x44e5, {0x92, 0x15, 0x6d, 0xa4, 0x7e, 0xf8, 0x83, 0xd8}},
                      CLIENT = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}},
                      CAPTURE = {0xc8adbd64, 0xe71e, 0x48a0, {0xa4, 0xde, 0x18, 0x5c, 0x39, 0x5c, 0xd3, 0x17}};
// Sets how loud the program is in Windows' mixer: to a whisper, or back to what it was. How many of its sounds were changed.
inline int mixer(DWORD process, bool whisper, float& was) {
    int changed = 0;
    Com<IMMDeviceEnumerator> e;
    Com<IMMDeviceCollection> all;
    UINT n = 0;
    if (FAILED(CoCreateInstance(ENUMERATOR_CLASS, nullptr, CLSCTX_ALL, ENUMERATOR, e.any())) ||
        FAILED(e->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, all.out())) || FAILED(all->GetCount(&n)))
        return 0;
    for (UINT i = 0; i < n; ++i) {
        Com<IMMDevice> d;
        Com<IAudioSessionManager2> m;
        Com<IAudioSessionEnumerator> s;
        int k = 0;
        if (FAILED(all->Item(i, d.out())) || FAILED(d->Activate(MANAGER2, CLSCTX_ALL, nullptr, m.any())) ||
            FAILED(m->GetSessionEnumerator(s.out())) || FAILED(s->GetCount(&k)))
            continue;
        for (int j = 0; j < k; ++j) {
            Com<IAudioSessionControl> c;
            Com<IAudioSessionControl2> c2;
            Com<ISimpleAudioVolume> v;
            DWORD id = 0;
            float now = 1;
            if (FAILED(s->GetSession(j, c.out())) || FAILED(c->QueryInterface(CONTROL2, c2.any())) ||
                FAILED(c2->GetProcessId(&id)) || id != process || FAILED(c->QueryInterface(SIMPLE_VOLUME, v.any())) ||
                FAILED(v->GetMasterVolume(&now)))
                continue;
            if (whisper) {
                if (now > WHISPER * 2) {
                    was = now;
                    v->SetMasterVolume(WHISPER, nullptr);
                    ++changed;
                }
            } else if (now <= WHISPER * 2) {
                v->SetMasterVolume(was > WHISPER * 2 ? was : 1.0f, nullptr);
                ++changed;
            }
        }
    }
    return changed;
}
// Ends the program: as its window's cross would, and by force if it asks something that nobody sees
inline void end(DWORD process) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    float one = 1;
    mixer(process, false, one);
    hold(process, false);
    struct Sent {
        DWORD id;
    } sent{process};
    EnumWindows(
        [](HWND w, LPARAM p) -> BOOL {
            DWORD id = 0;
            GetWindowThreadProcessId(w, &id);
            if (id == reinterpret_cast<Sent*>(p)->id && IsWindowVisible(w) && !GetWindow(w, GW_OWNER))
                PostMessageW(w, WM_CLOSE, 0, 0);
            return TRUE;
        },
        LPARAM(&sent));
    if (const HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, process)) {
        if (WaitForSingleObject(h, 4000) == WAIT_TIMEOUT) TerminateProcess(h, 0);
        CloseHandle(h);
    }
    if (SUCCEEDED(co)) CoUninitialize();
}
struct Asked : IActivateAudioInterfaceCompletionHandler {
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::atomic<ULONG> n{1};
    virtual ~Asked() { CloseHandle(done); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID i, void** o) override {
        if (IsEqualGUID(i, IID_IUnknown) || IsEqualGUID(i, AGILE) || IsEqualGUID(i, COMPLETION)) {
            *o = this;
            AddRef();
            return S_OK;
        }
        *o = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++n; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG k = --n;
        if (!k) delete this;
        return k;
    }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override {
        SetEvent(done);
        return S_OK;
    }
};
// 48000 a second, two channels, floating point
class Hear {
public:
    static constexpr int RATE = 48000;
    explicit Hear(Say say) : say_(say) {}
    ~Hear() {
        if (client_) client_->Stop();
        if (event_) CloseHandle(event_);
    }
    bool open(DWORD process) {
        struct {
            DWORD kind, process, mode;
        } what = {1, process, 0};
        PROPVARIANT p{};
        p.vt = VT_BLOB;
        p.blob.cbSize = sizeof what;
        p.blob.pBlobData = reinterpret_cast<BYTE*>(&what);
        const auto ask =
            from<HRESULT(WINAPI*)(LPCWSTR, REFIID, PROPVARIANT*, IActivateAudioInterfaceCompletionHandler*,
                                  IActivateAudioInterfaceAsyncOperation**)>(L"mmdevapi.dll", "ActivateAudioInterfaceAsync");
        if (!ask) return bad("this Windows' help", E_NOTIMPL);
        auto* a = new Asked;
        Com<IActivateAudioInterfaceAsyncOperation> op;
        HRESULT r = ask(L"VAD\\Process_Loopback", CLIENT, &p, a, op.out()), got = E_FAIL;
        Com<IUnknown> u;
        if (SUCCEEDED(r)) {
            r = WaitForSingleObject(a->done, 3000) == WAIT_OBJECT_0 ? op->GetActivateResult(&got, u.out()) : E_ABORT;
            if (SUCCEEDED(r)) r = got;
        }
        a->Release();
        if (FAILED(r) || FAILED(r = u->QueryInterface(CLIENT, client_.any()))) return bad("its sound", r);
        WAVEFORMATEX f{};
        f.wFormatTag = 3;
        f.nChannels = 2;
        f.nSamplesPerSec = RATE;
        f.wBitsPerSample = 32;
        f.nBlockAlign = 8;
        f.nAvgBytesPerSec = RATE * 8;
        if (FAILED(r = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, 0x00020000 | 0x00040000 | 0x80000000 | 0x08000000, 200000, 0,
                                           &f, nullptr)))
            return bad("its sound in this form", r);
        event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (FAILED(r = client_->SetEventHandle(event_)) || FAILED(r = client_->GetService(CAPTURE, capture_.any())) ||
            FAILED(r = client_->Start()))
            return bad("the beginning of its sound", r);
        return true;
    }
    template <class F>
    void next(F take) {  // take(what, moments); what is null for silence
        WaitForSingleObject(event_, 20);
        UINT32 n = 0;
        while (SUCCEEDED(capture_->GetNextPacketSize(&n)) && n) {
            BYTE* d = nullptr;
            DWORD flags = 0;
            if (FAILED(capture_->GetBuffer(&d, &n, &flags, nullptr, nullptr))) return;
            take(flags & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr : reinterpret_cast<const float*>(d), n);
            capture_->ReleaseBuffer(n);
        }
    }

private:
    bool bad(const char* what, HRESULT r) {
        say_("console: %s cannot be had, %08lX; PCSX2 plays its sound itself", what, (unsigned long)r);
        return false;
    }
    Say say_;
    Com<IAudioClient> client_;
    Com<IAudioCaptureClient> capture_;
    HANDLE event_ = nullptr;
};
// From what is heard to the loudness it had. Windows may hand it out before or after its mixer: that is found out first.
class Unwhisper {
public:
    ULONGLONG changed = 0;  // when a sound was last made quiet (GetTickCount64)
    float factor(const float* x, size_t n) {
        float peak = 0;
        for (size_t i = 0; i < n; ++i) peak = std::max(peak, std::fabs(x[i]));
        const bool settled = changed && GetTickCount64() - changed > 400;
        if (peak > WHISPER * 1.4f) {
            quiet_ = 0;
            if (settled) loud_ += n;
            if (loud_ > 4800) before_ = known_ = true;
            return known_ && !before_ ? 1.0f : before_ ? 1.0f : 0.0f;
        }
        if (peak > 1e-7f && settled && !before_) {
            quiet_ += n;
            if (quiet_ > 19200) known_ = true;
        }
        return !known_ ? 0.0f : before_ ? 1.0f : 1 / WHISPER;
    }
    bool known() const { return known_; }
    bool before() const { return before_; }

private:
    size_t loud_ = 0, quiet_ = 0;
    bool known_ = false, before_ = false;
};
}  // namespace ps2
