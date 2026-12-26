// The console: PCSX2 runs beside the game, its window is captured (Windows.Graphics.Capture) and made into pictures for the TV.
// The interfaces below are those of Microsoft's windows-rs (Graphics/Capture, Win32/System/WinRT), only as far as they are used.
#pragma once
#include <d3d11.h>
#include <d3dcommon.h>
#include <dxgi.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
namespace ps2 {
struct Shot {
    uint32_t w = 0, h = 0;
    uint64_t no = 0;
    int64_t at = 0;
    std::vector<uint8_t> data;
};  // Y, U, V, without gaps
enum State : uint32_t { NO_TV, READY, STARTING, PLAYING, NOT_FOUND, FAILED, AT_MENU = 6 };

struct SizeInt32 {
    int32_t w, h;
};
template <class T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    ~Com() { reset(); }
    void reset() {
        if (p) reinterpret_cast<IUnknown*>(p)->Release();
        p = nullptr;
    }
    T** out() {
        reset();
        return &p;
    }
    void** any() {
        reset();
        return reinterpret_cast<void**>(&p);
    }
    T* operator->() const { return p; }
    explicit operator bool() const { return p; }
};
inline void* slot(void* o, int n) {
    return (*static_cast<void***>(o))[n];
}  // n: from 0, IUnknown's three among them
template <class... A>
HRESULT call(void* o, int n, A... a) {
    return reinterpret_cast<HRESULT(WINAPI*)(void*, A...)>(slot(o, n))(o, a...);
}
inline constexpr GUID ITEM_INTEROP = {0x3628e81b, 0x3cac, 0x4c60, {0xb7, 0xf4, 0x23, 0xce, 0x0e, 0x0c, 0x33, 0x56}},
                      ITEM = {0x79c3f95b, 0x31f7, 0x4ec2, {0xa4, 0x64, 0x63, 0x2e, 0xf5, 0xd3, 0x07, 0x60}},
                      POOL_STATICS2 = {0x589b103f, 0x6bbc, 0x5df5, {0xa9, 0x91, 0x02, 0xe2, 0x8b, 0x3b, 0x66, 0xd5}},
                      SESSION2 = {0x2c39ae40, 0x7d2e, 0x5044, {0x80, 0x4e, 0x8b, 0x67, 0x99, 0xd4, 0xcf, 0x9e}},
                      SESSION3 = {0xf2cdd966, 0x22ae, 0x5ea1, {0x95, 0x96, 0x3a, 0x28, 0x93, 0x44, 0xc3, 0xbe}},
                      CLOSABLE = {0x30d5a829, 0x7fa4, 0x4026, {0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e}},
                      SESSION5 = {0x67c0ea62, 0x1f85, 0x5061, {0x92, 0x5a, 0x23, 0x9b, 0xe0, 0xac, 0x09, 0xcb}},
                      DXGI_ACCESS = {0xa9b3d012, 0x3df2, 0x4ee3, {0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1}},
                      WINRT_DEVICE = {0xa37624ab, 0x8d5f, 0x4650, {0x9d, 0x3e, 0x9e, 0xae, 0x3d, 0x9b, 0xc6, 0x70}};
template <class F>
F from(const wchar_t* lib, const char* name) {
    const HMODULE m = LoadLibraryW(lib);
    return m ? reinterpret_cast<F>(GetProcAddress(m, name)) : nullptr;
}

// How red, green and blue (0..1) become a film's Y, Cb and Cr: three factors and what is added
struct Colours {
    float k[3][4] = {{0.182586f, 0.614231f, 0.062007f, 16 / 255.0f},
                     {-0.100644f, -0.338572f, 0.439216f, 128 / 255.0f},
                     {0.439216f, -0.398942f, -0.040274f, 128 / 255.0f}};
    // A film says how its picture becomes red, green and blue: what Cr, Cb and Y give to each, and what is added. This is the way
    // back.
    bool of(const float* cr, const float* cb, const float* add, const float* y) {
        double m[3][3];
        for (int i = 0; i < 3; ++i) {
            m[i][0] = y[i];
            m[i][1] = cb[i];
            m[i][2] = cr[i];
            if (!(y[i] > 0.8f && y[i] < 1.4f && std::fabs(cb[i]) < 3 && std::fabs(cr[i]) < 3 && std::fabs(add[i]) < 3))
                return false;
        }
        const auto cof = [&](int a, int b, int c, int d) {
            return m[a][b] * m[c][d] - m[a][d] * m[c][b];
        };
        const double det = m[0][0] * cof(1, 1, 2, 2) - m[0][1] * cof(1, 0, 2, 2) + m[0][2] * cof(1, 0, 2, 1);
        if (std::fabs(det) < 0.05) return false;
        const double n[3][3] = {{cof(1, 1, 2, 2), -cof(0, 1, 2, 2), cof(0, 1, 1, 2)},
                                {-cof(1, 0, 2, 2), cof(0, 0, 2, 2), -cof(0, 0, 1, 2)},
                                {cof(1, 0, 2, 1), -cof(0, 0, 2, 1), cof(0, 0, 1, 1)}};
        for (int i = 0; i < 3; ++i) {
            double o = 0;
            for (int j = 0; j < 3; ++j) {
                k[i][j] = float(n[i][j] / det);
                o -= n[i][j] / det * add[j];
            }
            k[i][3] = float(o);
        }
        return true;
    }
};

using Say = void (*)(const char*, ...);
// One window's pictures. Used by one thread.
class Capture {
public:
    Colours colours;
    explicit Capture(Say say) : say_(say) {}
    ~Capture() { close(); }
    bool open(HWND w) {
        close();
        window_ = w;
        HRESULT r = S_OK;
        if (!device_) {
            const auto make = from<PFN_D3D11_CREATE_DEVICE>(L"d3d11.dll", "D3D11CreateDevice");
            const auto wrap = from<HRESULT(WINAPI*)(IDXGIDevice*, void**)>(L"d3d11.dll", "CreateDirect3D11DeviceFromDXGIDevice");
            if (!make || !wrap ||
                FAILED(r = make(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                D3D11_SDK_VERSION, device_.out(), nullptr, context_.out())))
                return bad("a Direct3D 11 device", make ? r : E_NOTIMPL);
            Com<IDXGIDevice> d;
            Com<IUnknown> u;
            if (FAILED(r = device_->QueryInterface(__uuidof(IDXGIDevice), d.any())) || FAILED(r = wrap(d.p, u.any())) ||
                FAILED(r = u->QueryInterface(WINRT_DEVICE, winrt_.any())))
                return bad("the device for Windows", r);
            d->SetGPUThreadPriority(7);
        }
        Com<IUnknown> interop, statics;
        if (FAILED(r = factory(L"Windows.Graphics.Capture.GraphicsCaptureItem", ITEM_INTEROP, interop.any())))
            return bad("the capture", r);
        if (FAILED(r = call(interop.p, 3, w, &ITEM, item_.any()))) return bad("the window", r);
        if (FAILED(r = factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", POOL_STATICS2, statics.any())))
            return bad("the pool", r);
        if (FAILED(r = call(item_.p, 7, &size_)) || size_.w < 16 || size_.h < 16) return bad("the window's size", r);
        if (FAILED(r = call(statics.p, 6, static_cast<void*>(winrt_.p), int32_t(DXGI_FORMAT_B8G8R8A8_UNORM), int32_t(3), size_,
                            pool_.any())))
            return bad("the pool's pictures", r);
        if (FAILED(r = call(pool_.p, 10, static_cast<void*>(item_.p), session_.any()))) return bad("the session", r);
        {
            Com<IUnknown> s;
            if (SUCCEEDED(session_->QueryInterface(SESSION2, s.any()))) call(s.p, 7, BOOLEAN(0));
        }  // no mouse in it
        {
            Com<IUnknown> s;
            if (SUCCEEDED(session_->QueryInterface(SESSION3, s.any()))) call(s.p, 7, BOOLEAN(0));
        }  // no yellow frame around it
        {
            Com<IUnknown> s;
            if (SUCCEEDED(session_->QueryInterface(SESSION5, s.any()))) call(s.p, 7, int64_t(10000));
        }  // every picture, not some of them (Windows 11 24H2)
        in_ = out_ = 0;
        for (auto& o : outs_) o.busy = false;
        if (FAILED(r = call(session_.p, 6))) return bad("the beginning", r);
        return true;
    }
    // The newest picture, if there is a new one, of the part `inside` of the window. The graphics card makes it as large as the
    // TV's and into its colours; it is fetched when it is ready, and the next one may begin before that.
    bool next(const RECT& inside, uint32_t w, uint32_t h, std::vector<uint8_t>& out, int64_t& when) {
        if (!pool_) return false;
        Com<IUnknown> f;
        {
            Com<IUnknown> g;
            while (SUCCEEDED(call(pool_.p, 7, g.any())) && g) {
                shut(f);
                std::swap(f.p, g.p);
            }
        }
        if (f) {
            SizeInt32 now{};
            call(f.p, 8, &now);
            int64_t at = 0;
            call(f.p, 7, &at);
            Com<IUnknown> surface, access;
            Com<ID3D11Texture2D> t;
            if (SUCCEEDED(call(f.p, 6, surface.any())) && SUCCEEDED(surface->QueryInterface(DXGI_ACCESS, access.any())) &&
                SUCCEEDED(call(access.p, 3, &__uuidof(ID3D11Texture2D), t.any())))
                give(t.p, now, inside, w, h, at);
            shut(f);
            if (now.w >= 16 && now.h >= 16 && (now.w != size_.w || now.h != size_.h)) {
                size_ = now;
                call(pool_.p, 6, static_cast<void*>(winrt_.p), int32_t(DXGI_FORMAT_B8G8R8A8_UNORM), int32_t(3), size_);
            }
        }
        return fetch(w, h, out, when);
    }
    bool use(ID3D11Device* d) {
        device_.reset();
        context_.reset();
        d->AddRef();
        device_.p = d;
        d->GetImmediateContext(context_.out());
        return true;
    }
    // A window's picture goes to the graphics card's work
    bool give(ID3D11Texture2D* t, SizeInt32 now, const RECT& inside, uint32_t w, uint32_t h, int64_t at) {
        D3D11_TEXTURE2D_DESC d;
        t->GetDesc(&d);
        const LONG W = std::min<LONG>(d.Width, now.w), H = std::min<LONG>(d.Height, now.h);
        RECT r = {std::clamp<LONG>(inside.left, 0, W), std::clamp<LONG>(inside.top, 0, H), std::clamp<LONG>(inside.right, 0, W),
                  std::clamp<LONG>(inside.bottom, 0, H)};
        const UINT cw = r.right - r.left, ch = r.bottom - r.top;
        if (r.right - r.left < 16 || r.bottom - r.top < 16 || !ready(cw, ch, w, h, d.Format)) return false;
        Out& o = outs_[in_ % OUTS];
        if (o.busy) {
            D3D11_MAPPED_SUBRESOURCE m;
            if (FAILED(context_->Map(o.copy.p, 0, D3D11_MAP_READ, 0, &m))) return false;
            context_->Unmap(o.copy.p, 0);
            o.busy = false;
            if (out_ + OUTS <= in_) out_ = in_ + 1 - OUTS;
        }
        const D3D11_BOX box = {UINT(r.left), UINT(r.top), 0, UINT(r.right), UINT(r.bottom), 1};
        auto* c = context_.p;
        c->CopySubresourceRegion(source_.p, 0, 0, 0, 0, t, 0, &box);
        // as large as the TV's picture allows, without changing the shape
        int pw = int(w), ph = int(h);
        if (int64_t(cw) * h > int64_t(ch) * w)
            ph = std::max(2, int(int64_t(w) * ch / cw) & ~1);
        else
            pw = std::max(2, int(int64_t(h) * cw / ch) & ~1);
        const int x = (int(w) - pw) / 2 & ~1, y = (int(h) - ph) / 2 & ~1;
        const float black[4] = {colours.k[0][3]}, grey[4] = {colours.k[1][3]};
        ID3D11RenderTargetView* one[1] = {view_y_.p};
        c->ClearRenderTargetView(view_y_.p, black);
        c->ClearRenderTargetView(view_c_.p, grey);
        ID3D11ShaderResourceView* src[1] = {source_view_.p};
        ID3D11SamplerState* smp[1] = {sampler_.p};
        ID3D11Buffer* nums[1] = {numbers_.p};
        c->IASetInputLayout(nullptr);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(vs_.p, nullptr, 0);
        c->PSSetShader(ps_.p, nullptr, 0);
        c->PSSetSamplers(0, 1, smp);
        c->PSSetConstantBuffers(0, 1, nums);
        c->RSSetState(raster_.p);
        c->OMSetBlendState(nullptr, nullptr, ~0u);
        const auto draw = [&](int k, float X, float Y, float A, float B) {
            const auto& n = colours.k;
            const float v[8] = {n[k][0], n[k][1], n[k][2], n[k][3], 0.25f / A, 0.25f / B, 0, 0};
            c->UpdateSubresource(numbers_.p, 0, nullptr, v, 0, 0);
            const D3D11_VIEWPORT p = {X, Y, A, B, 0, 1};
            c->RSSetViewports(1, &p);
            c->PSSetShaderResources(0, 1, src);
            c->Draw(3, 0);
        };
        c->OMSetRenderTargets(1, one, nullptr);
        draw(0, float(x), float(y), float(pw), float(ph));
        one[0] = view_c_.p;
        c->OMSetRenderTargets(1, one, nullptr);
        draw(1, x / 2.0f, y / 2.0f, pw / 2.0f, ph / 2.0f);
        draw(2, w / 2 + x / 2.0f, y / 2.0f, pw / 2.0f, ph / 2.0f);
        one[0] = nullptr;
        c->OMSetRenderTargets(1, one, nullptr);
        src[0] = nullptr;
        c->PSSetShaderResources(0, 1, src);
        c->CopySubresourceRegion(o.copy.p, 0, 0, 0, 0, luma_.p, 0, nullptr);
        c->CopySubresourceRegion(o.copy.p, 0, 0, h, 0, chroma_.p, 0, nullptr);
        c->Flush();
        o.busy = true;
        o.at = at;
        ++in_;
        return true;
    }
    // The newest one that is ready
    bool fetch(uint32_t w, uint32_t h, std::vector<uint8_t>& out, int64_t& when, bool wait = false) {
        for (uint64_t n = in_; n > out_; --n) {
            Out& o = outs_[(n - 1) % OUTS];
            if (!o.busy) continue;
            D3D11_MAPPED_SUBRESOURCE m;
            if (FAILED(context_->Map(o.copy.p, 0, D3D11_MAP_READ, wait ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) continue;
            const bool fits = tw_ == w && th_ == h;
            if (fits) {
                out.resize(size_t(w) * h * 3 / 2);
                const auto* s = static_cast<const uint8_t*>(m.pData);
                uint8_t *Y = out.data(), *U = Y + size_t(w) * h, *V = U + size_t(w / 2) * (h / 2);
                for (uint32_t y = 0; y < h; ++y) std::memcpy(Y + size_t(y) * w, s + size_t(y) * m.RowPitch, w);
                s += size_t(h) * m.RowPitch;
                for (uint32_t y = 0; y < h / 2; ++y) {
                    std::memcpy(U + size_t(y) * (w / 2), s + size_t(y) * m.RowPitch, w / 2);
                    std::memcpy(V + size_t(y) * (w / 2), s + size_t(y) * m.RowPitch + w / 2, w / 2);
                }
            }
            context_->Unmap(o.copy.p, 0);
            for (uint64_t k = out_; k < n; ++k) outs_[k % OUTS].busy = false;
            out_ = n;
            when = o.at;
            return fits;
        }
        return false;
    }
    void close() {
        shut(session_);
        shut(pool_);
        item_.reset();
        window_ = nullptr;
    }
    HWND window() const { return window_; }

private:
    static constexpr uint64_t OUTS = 3;
    struct Out {
        Com<ID3D11Texture2D> copy;
        bool busy = false;
        int64_t at = 0;
    };
    bool ready(UINT cw, UINT ch, uint32_t w, uint32_t h, DXGI_FORMAT format) {
        HRESULT r = S_OK;
        if (!ps_) {
            static const char text[] =
                "Texture2D t:register(t0);SamplerState s:register(s0);cbuffer c:register(b0){float4 k;float4 o;};struct P{float4 "
                "p:SV_Position;float2 u:TEXCOORD0;};"
                "P V(uint i:SV_VertexID){P r;r.u=float2((i<<1)&2,i&2);r.p=float4(r.u*float2(2,-2)+float2(-1,1),0,1);return r;}"
                "float F(P i):SV_Target{float3 "
                "a=t.SampleLevel(s,i.u+o.xy,0).rgb+t.SampleLevel(s,i.u-o.xy,0).rgb+t.SampleLevel(s,i.u+float2(o.x,-o.y),0).rgb+t."
                "SampleLevel(s,i.u+float2(-o.x,o.y),0).rgb;return dot(a*0.25,k.xyz)+k.w;}";
            const auto make =
                from<HRESULT(WINAPI*)(const void*, SIZE_T, const char*, const void*, void*, const char*, const char*, UINT, UINT,
                                      ID3DBlob**, ID3DBlob**)>(L"d3dcompiler_47.dll", "D3DCompile");
            Com<ID3DBlob> v, p;
            if (!make ||
                FAILED(r = make(text, sizeof text - 1, nullptr, nullptr, nullptr, "V", "vs_4_0", 0, 0, v.out(), nullptr)) ||
                FAILED(r = make(text, sizeof text - 1, nullptr, nullptr, nullptr, "F", "ps_4_0", 0, 0, p.out(), nullptr)))
                return bad("the picture's shader", make ? r : E_NOTIMPL);
            D3D11_SAMPLER_DESC sd{};
            sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = 32;
            bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            D3D11_RASTERIZER_DESC rd{};
            rd.FillMode = D3D11_FILL_SOLID;
            rd.CullMode = D3D11_CULL_NONE;
            rd.DepthClipEnable = TRUE;
            if (FAILED(r = device_->CreateSamplerState(&sd, sampler_.out())) ||
                FAILED(r = device_->CreateBuffer(&bd, nullptr, numbers_.out())) ||
                FAILED(r = device_->CreateRasterizerState(&rd, raster_.out())) ||
                FAILED(r = device_->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, vs_.out())) ||
                FAILED(r = device_->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, ps_.out())))
                return bad("the picture's work", r);
        }
        D3D11_TEXTURE2D_DESC d{};
        d.MipLevels = d.ArraySize = 1;
        d.SampleDesc.Count = 1;
        if (!source_view_ || cw_ != cw || ch_ != ch) {
            d.Width = cw;
            d.Height = ch;
            d.Format = format;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            source_view_.reset();
            if (FAILED(r = device_->CreateTexture2D(&d, nullptr, source_.out())) ||
                FAILED(r = device_->CreateShaderResourceView(source_.p, nullptr, source_view_.out())))
                return bad("a picture as large as the window", r);
            cw_ = cw;
            ch_ = ch;
        }
        if (!view_c_ || tw_ != w || th_ != h) {
            d.Format = DXGI_FORMAT_R8_UNORM;
            d.BindFlags = D3D11_BIND_RENDER_TARGET;
            d.Width = w;
            d.Height = h;
            view_c_.reset();
            in_ = out_ = 0;
            for (auto& o : outs_) o.busy = false;
            if (FAILED(r = device_->CreateTexture2D(&d, nullptr, luma_.out())) ||
                FAILED(r = device_->CreateRenderTargetView(luma_.p, nullptr, view_y_.out())))
                return bad("the TV's picture", r);
            d.Height = h / 2;
            if (FAILED(r = device_->CreateTexture2D(&d, nullptr, chroma_.out())) ||
                FAILED(r = device_->CreateRenderTargetView(chroma_.p, nullptr, view_c_.out())))
                return bad("the TV's colours", r);
            d.Height = h + h / 2;
            d.BindFlags = 0;
            d.Usage = D3D11_USAGE_STAGING;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            for (auto& o : outs_)
                if (FAILED(r = device_->CreateTexture2D(&d, nullptr, o.copy.out()))) {
                    view_c_.reset();
                    return bad("the way back", r);
                }
            tw_ = w;
            th_ = h;
        }
        return true;
    }
    static void shut(Com<IUnknown>& o) {
        if (!o) return;
        Com<IUnknown> c;
        if (SUCCEEDED(o->QueryInterface(CLOSABLE, c.any()))) call(c.p, 6);
        o.reset();
    }
    bool bad(const char* what, HRESULT r) {
        say_("console: %s cannot be had, %08lX", what, (unsigned long)r);
        close();
        return false;
    }
    static HRESULT factory(const wchar_t* name, const GUID& id, void** out) {
        const auto init = from<HRESULT(WINAPI*)(int)>(L"combase.dll", "RoInitialize");
        const auto text = from<HRESULT(WINAPI*)(const wchar_t*, UINT32, void**)>(L"combase.dll", "WindowsCreateString");
        const auto free = from<HRESULT(WINAPI*)(void*)>(L"combase.dll", "WindowsDeleteString");
        const auto get = from<HRESULT(WINAPI*)(void*, const GUID&, void**)>(L"combase.dll", "RoGetActivationFactory");
        if (!init || !text || !free || !get) return E_NOTIMPL;
        static thread_local const HRESULT once = init(1);
        (void)once;
        void* s = nullptr;
        HRESULT r = text(name, UINT32(std::wcslen(name)), &s);
        if (SUCCEEDED(r)) {
            r = get(s, id, out);
            free(s);
        }
        return r;
    }
    Say say_;
    HWND window_ = nullptr;
    SizeInt32 size_{};
    UINT cw_ = 0, ch_ = 0;
    uint32_t tw_ = 0, th_ = 0;
    uint64_t in_ = 0, out_ = 0;
    Out outs_[OUTS];
    Com<ID3D11Device> device_;
    Com<ID3D11DeviceContext> context_;
    Com<IUnknown> winrt_, item_, pool_, session_;
    Com<ID3D11Texture2D> source_, luma_, chroma_;
    Com<ID3D11ShaderResourceView> source_view_;
    Com<ID3D11RenderTargetView> view_y_, view_c_;
    Com<ID3D11VertexShader> vs_;
    Com<ID3D11PixelShader> ps_;
    Com<ID3D11SamplerState> sampler_;
    Com<ID3D11Buffer> numbers_;
    Com<ID3D11RasterizerState> raster_;
};

// ---- PCSX2 itself
inline bool is_pcsx2(const wchar_t* exe) {
    std::wstring s = exe;
    for (auto& c : s) c = towlower(c);
    const auto p = s.find_last_of(L"\\/");
    if (p != s.npos) s.erase(0, p + 1);
    return s.starts_with(L"pcsx2") && s.ends_with(L".exe");
}
inline DWORD running() {
    DWORD id = 0;
    const HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    if (s == INVALID_HANDLE_VALUE) return 0;
    for (BOOL m = Process32FirstW(s, &e); m && !id; m = Process32NextW(s, &e))
        if (is_pcsx2(e.szExeFile)) id = e.th32ProcessID;
    CloseHandle(s);
    return id;
}
// Windows notes the programs that were started by hand; PCSX2 is found there if it was
inline std::wstring remembered() {
    HKEY k;
    std::wstring found;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache", 0,
                      KEY_READ, &k))
        return found;
    wchar_t n[2048];
    for (DWORD i = 0, c = 2048; !RegEnumValueW(k, i, n, &c, nullptr, nullptr, nullptr, nullptr); ++i, c = 2048) {
        std::wstring s = n;
        const auto p = s.rfind(L".FriendlyAppName");
        if (p == s.npos) continue;
        s.resize(p);
        if (is_pcsx2(s.c_str()) && s.find(L"installer") == s.npos && GetFileAttributesW(s.c_str()) != INVALID_FILE_ATTRIBUTES)
            found = s;
    }
    RegCloseKey(k);
    return found;
}
// The window with the picture, and where in it the picture is
struct Place {
    HWND window = nullptr;
    RECT inside{};
};
inline Place find_window(DWORD process) {
    struct Best {
        DWORD id;
        HWND w = nullptr;
        LONG area = 0;
    } best{process};
    EnumWindows(
        [](HWND w, LPARAM p) -> BOOL {
            auto& b = *reinterpret_cast<Best*>(p);
            DWORD id = 0;
            GetWindowThreadProcessId(w, &id);
            if (id != b.id || !IsWindowVisible(w) || GetWindow(w, GW_OWNER)) return TRUE;
            RECT r;
            if (IsIconic(w)) ShowWindowAsync(w, SW_SHOWNOACTIVATE);
            GetWindowRect(w, &r);
            const LONG a = (r.right - r.left) * (r.bottom - r.top);
            if (a > b.area && r.right - r.left >= 200 && r.bottom - r.top >= 150) b.area = a, b.w = w;
            return TRUE;
        },
        LPARAM(&best));
    Place out;
    if (!best.w) return out;
    out.window = best.w;
    RECT whole{};
    if (FAILED(DwmGetWindowAttribute(best.w, DWMWA_EXTENDED_FRAME_BOUNDS, &whole, sizeof whole))) GetWindowRect(best.w, &whole);
    struct Child {
        HWND w = nullptr;
        LONG area = 0;
    } child;
    EnumChildWindows(
        best.w,
        [](HWND w, LPARAM p) -> BOOL {
            auto& b = *reinterpret_cast<Child*>(p);
            RECT r;
            if (!IsWindowVisible(w)) return TRUE;
            GetWindowRect(w, &r);
            const LONG a = (r.right - r.left) * (r.bottom - r.top);
            if (a >= b.area) b.area = a, b.w = w;
            return TRUE;
        },
        LPARAM(&child));
    RECT r{};
    if (child.w && child.area * 3 > best.area)
        GetWindowRect(child.w, &r);
    else {
        GetClientRect(best.w, &r);
        MapWindowPoints(best.w, nullptr, reinterpret_cast<POINT*>(&r), 2);
    }
    out.inside = {r.left - whole.left, r.top - whole.top, r.right - whole.left, r.bottom - whole.top};
    return out;
}
inline void hold(DWORD process, bool still) {
    const auto f = from<LONG(NTAPI*)(HANDLE)>(L"ntdll.dll", still ? "NtSuspendProcess" : "NtResumeProcess");
    if (const HANDLE h = OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, process)) {
        if (f) f(h);
        CloseHandle(h);
    }
}
}  // namespace ps2
