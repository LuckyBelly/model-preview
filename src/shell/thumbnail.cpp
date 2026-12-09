#include <propsys.h>
#include <thumbcache.h>

#include <new>

#include "../core/render.h"
#include "common.h"

namespace {

HBITMAP MakeBitmap(int w, int h, const uint32_t* px) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) memcpy(bits, px, size_t(w) * h * 4);
    return bmp;
}

class ThumbnailProvider final : public IThumbnailProvider, public IInitializeWithStream {
public:
    ThumbnailProvider() { DllAddRef(); }
    ~ThumbnailProvider() {
        if (stream_) stream_->Release();
        DllRelease();
    }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IThumbnailProvider) *ppv = static_cast<IThumbnailProvider*>(this);
        else if (riid == IID_IInitializeWithStream) *ppv = static_cast<IInitializeWithStream*>(this);
        else {
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    IFACEMETHODIMP_(ULONG) Release() override {
        ULONG r = --refs_;
        if (!r) delete this;
        return r;
    }

    // IInitializeWithStream
    IFACEMETHODIMP Initialize(IStream* s, DWORD) override {
        if (stream_) return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
        if (!s) return E_INVALIDARG;
        stream_ = s;
        stream_->AddRef();
        return S_OK;
    }

    // IThumbnailProvider
    IFACEMETHODIMP GetThumbnail(UINT cx, HBITMAP* phbmp, WTS_ALPHATYPE* alpha) override {
        if (!phbmp || !alpha) return E_POINTER;
        *phbmp = nullptr;
        if (!stream_ || cx == 0 || cx > 4096) return E_INVALIDARG;
        // We may be running inside explorer.exe: never let a fault escape.
        HRESULT hr = E_FAIL;
        DebugLog("GetThumbnail cx=%u", cx);
        if (!Guarded(this, cx, phbmp, alpha, &hr)) {
            *phbmp = nullptr;
            return E_UNEXPECTED;
        }
        return hr;
    }

private:
    static bool Guarded(ThumbnailProvider* self, UINT cx, HBITMAP* phbmp, WTS_ALPHATYPE* alpha, HRESULT* hr) {
        __try {
            *hr = self->Make(cx, phbmp, alpha);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    HRESULT Make(UINT cx, HBITMAP* phbmp, WTS_ALPHATYPE* alpha) {
        HRESULT hr;
        std::vector<uint8_t> bytes;
        try {
            hr = ReadAll(stream_, bytes, 1ull << 30);
        } catch (...) {
            return E_OUTOFMEMORY;
        }
        if (FAILED(hr)) return hr;

        LoadedModel model = LoadFromBytes(bytes, 25000);
        bytes = {};

        std::vector<uint32_t> px;
        int w = int(cx), h = int(cx);
        try {
            if (!model.mesh.empty()) {
                RenderOptions opt;
                opt.width = w;
                opt.height = h;
                opt.supersample = cx <= 256 ? 3 : 2;
                ViewParams view;  // default three-quarter view, fitted tightly
                RenderMesh(model.mesh, ComputeBounds(model.mesh), view, opt, px);
            } else if (!model.embeddedPng.empty()) {
                if (!DecodePngFit(model.embeddedPng, int(cx), int(cx), w, h, px)) return E_FAIL;
            } else {
                return E_FAIL;  // Explorer falls back to the file type icon
            }
        } catch (...) {
            return E_OUTOFMEMORY;
        }

        *phbmp = MakeBitmap(w, h, px.data());
        *alpha = WTSAT_ARGB;
        return *phbmp ? S_OK : E_OUTOFMEMORY;
    }

    std::atomic<ULONG> refs_{1};
    IStream* stream_ = nullptr;
};

}  // namespace

HRESULT CreateThumbnailProvider(REFIID riid, void** ppv) {
    auto* p = new (std::nothrow) ThumbnailProvider();
    if (!p) return E_OUTOFMEMORY;
    HRESULT hr = p->QueryInterface(riid, ppv);
    p->Release();
    return hr;
}
