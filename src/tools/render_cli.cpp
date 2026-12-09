// modelrender: renders a model file to PNG exactly as the thumbnail provider would.
// Usage: modelrender <model> <out.png> [size] [yawDeg pitchDeg]
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>

#include "../core/render.h"
#include "../shell/common.h"

HINSTANCE g_hInst = nullptr;
std::atomic<long> g_dllRefs{0};

using Microsoft::WRL::ComPtr;

static bool SavePng(const wchar_t* path, int w, int h, const std::vector<uint32_t>& px) {
    ComPtr<IWICImagingFactory> f;
    ComPtr<IWICStream> s;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) ||
        FAILED(f->CreateStream(&s)) || FAILED(s->InitializeFromFilename(path, GENERIC_WRITE)) ||
        FAILED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) ||
        FAILED(enc->Initialize(s.Get(), WICBitmapEncoderNoCache)) || FAILED(enc->CreateNewFrame(&frame, nullptr)) ||
        FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(UINT(w), UINT(h))))
        return false;
    ComPtr<IWICBitmap> bmp;
    if (FAILED(f->CreateBitmapFromMemory(UINT(w), UINT(h), GUID_WICPixelFormat32bppPBGRA, UINT(w * 4),
                                         UINT(px.size() * 4), (BYTE*)px.data(), &bmp)))
        return false;
    return SUCCEEDED(frame->WriteSource(bmp.Get(), nullptr)) && SUCCEEDED(frame->Commit()) &&
           SUCCEEDED(enc->Commit());
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        fwprintf(stderr, L"usage: modelrender <model> <out.png> [size] [yawDeg pitchDeg]\n");
        return 2;
    }
    g_hInst = GetModuleHandleW(nullptr);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int size = argc > 3 ? _wtoi(argv[3]) : 256;

    std::ifstream in(argv[1], std::ios::binary);
    if (!in) {
        fwprintf(stderr, L"cannot open %s\n", argv[1]);
        return 1;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    auto t0 = std::chrono::steady_clock::now();
    LoadedModel m = LoadFromBytes(bytes, 120000);
    auto t1 = std::chrono::steady_clock::now();
    Bounds b = ComputeBounds(m.mesh);
    printf("format=%s tris=%zu verts=%zu colors=%s load=%.0fms\n", m.format.c_str(), m.mesh.triCount(),
           m.mesh.verts.size(), m.mesh.triColor.empty() ? "no" : "yes",
           std::chrono::duration<double, std::milli>(t1 - t0).count());
    if (b.valid)
        printf("size=%.2f x %.2f x %.2f mm\n", b.max.x - b.min.x, b.max.y - b.min.y, b.max.z - b.min.z);

    std::vector<uint32_t> px;
    int w = size, h = size;
    if (!m.mesh.empty()) {
        RenderOptions opt;
        opt.width = w;
        opt.height = h;
        opt.supersample = size <= 256 ? 3 : 2;
        ViewParams view;
        if (argc > 5) {
            view.yaw = float(_wtof(argv[4]) * 3.14159265 / 180);
            view.pitch = float(_wtof(argv[5]) * 3.14159265 / 180);
        }
        RenderMesh(m.mesh, b, view, opt, px);
        auto t2 = std::chrono::steady_clock::now();
        printf("render=%.0fms\n", std::chrono::duration<double, std::milli>(t2 - t1).count());
    } else if (!m.embeddedPng.empty()) {
        if (!DecodePngFit(m.embeddedPng, size, size, w, h, px)) return 1;
        printf("used embedded png\n");
    } else {
        printf("error: %s\n", m.error.c_str());
        return 1;
    }
    return SavePng(argv[2], w, h, px) ? 0 : 1;
}
