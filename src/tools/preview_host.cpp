// previewhost: exercises the installed handlers the way Explorer does, and saves what they draw.
//   previewhost <model> <outPrefix> [width height]
// Writes <outPrefix>_pane.png (preview pane after loading), <outPrefix>_drag.png (after a
// simulated rotate-drag) and <outPrefix>_thumb.png (through the shell's thumbnail API).
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdio>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

static bool SaveHbitmap(HBITMAP bmp, const std::wstring& path) {
    ComPtr<IWICImagingFactory> f;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
    ComPtr<IWICBitmap> wb;
    if (FAILED(f->CreateBitmapFromHBITMAP(bmp, nullptr, WICBitmapUsePremultipliedAlpha, &wb))) return false;
    ComPtr<IWICStream> s;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    UINT w, h;
    wb->GetSize(&w, &h);
    return SUCCEEDED(f->CreateStream(&s)) && SUCCEEDED(s->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
           SUCCEEDED(enc->Initialize(s.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) &&
           SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(w, h)) &&
           SUCCEEDED(frame->WriteSource(wb.Get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
}

static void Pump(DWORD ms) {
    DWORD end = GetTickCount() + ms;
    while (GetTickCount() < end) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(10);
    }
}

static bool Capture(HWND w, const std::wstring& path) {
    RECT rc;
    GetClientRect(w, &rc);
    HDC dc = GetDC(w);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(mem, bmp);
    PrintWindow(w, mem, PW_CLIENTONLY);
    SelectObject(mem, old);
    bool ok = SaveHbitmap(bmp, path);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(w, dc);
    return ok;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        fwprintf(stderr, L"usage: previewhost <model> <outPrefix> [width height]\n");
        return 2;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::wstring file = argv[1], prefix = argv[2];
    int W = argc > 4 ? _wtoi(argv[3]) : 520, H = argc > 4 ? _wtoi(argv[4]) : 600;

    const wchar_t* ext = PathFindExtensionW(file.c_str());
    wchar_t prevClsid[64] = L"", thumbClsid[64] = L"";
    DWORD n = ARRAYSIZE(prevClsid);
    AssocQueryStringW(ASSOCF_INIT_DEFAULTTOSTAR, ASSOCSTR_SHELLEXTENSION, ext,
                      L"{8895b1c6-b41f-4c1c-a562-0d564250836f}", prevClsid, &n);
    n = ARRAYSIZE(thumbClsid);
    AssocQueryStringW(ASSOCF_INIT_DEFAULTTOSTAR, ASSOCSTR_SHELLEXTENSION, ext,
                      L"{e357fccd-a995-4576-b01f-234630154e96}", thumbClsid, &n);
    wprintf(L"%s preview handler: %s\n%s thumbnail provider: %s\n", ext, prevClsid, ext, thumbClsid);

    // Thumbnail through the shell, as Explorer asks for it.
    {
        ComPtr<IShellItemImageFactory> fac;
        HBITMAP bmp = nullptr;
        HRESULT hr = SHCreateItemFromParsingName(file.c_str(), nullptr, IID_PPV_ARGS(&fac));
        if (SUCCEEDED(hr)) hr = fac->GetImage({256, 256}, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &bmp);
        wprintf(L"thumbnail: hr=0x%08lx\n", hr);
        if (bmp) {
            SaveHbitmap(bmp, prefix + L"_thumb.png");
            DeleteObject(bmp);
        }
    }

    CLSID clsid;
    if (FAILED(CLSIDFromString(prevClsid, &clsid))) return 1;
    ComPtr<IPreviewHandler> ph;
    HRESULT hr = CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&ph));
    wprintf(L"create preview handler: hr=0x%08lx\n", hr);
    if (FAILED(hr)) return 1;
    ComPtr<IInitializeWithStream> init;
    ComPtr<IStream> stream;
    if (FAILED(ph.As(&init)) ||
        FAILED(SHCreateStreamOnFileEx(file.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stream)) ||
        FAILED(init->Initialize(stream.Get(), STGM_READ)))
        return 1;

    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"PreviewHostTest";
    RegisterClassW(&wc);
    HWND host = CreateWindowExW(0, wc.lpszClassName, L"preview host", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, W + 40,
                                H + 60, nullptr, nullptr, wc.hInstance, nullptr);
    RECT rc{0, 0, W, H};
    if (ComPtr<IPreviewHandlerVisuals> vis; SUCCEEDED(ph.As(&vis))) {
        vis->SetBackgroundColor(RGB(32, 32, 32));
        vis->SetTextColor(RGB(230, 230, 230));
    }
    ph->SetWindow(host, &rc);
    DWORD t0 = GetTickCount();
    hr = ph->DoPreview();
    wprintf(L"DoPreview: hr=0x%08lx (%lu ms)\n", hr, GetTickCount() - t0);
    Pump(argc > 5 ? DWORD(_wtoi(argv[5])) : 2500);
    HWND pane = GetWindow(host, GW_CHILD);
    Capture(pane, prefix + L"_pane.png");

    // Rotate-drag 120 px to the right and 40 px up.
    SendMessageW(pane, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(200, 300));
    for (int i = 1; i <= 12; i++) {
        SendMessageW(pane, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(200 + i * 10, 300 - i * 3));
        UpdateWindow(pane);
    }
    SendMessageW(pane, WM_LBUTTONUP, 0, MAKELPARAM(320, 264));
    SendMessageW(pane, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), MAKELPARAM(300, 300));
    Pump(500);
    Capture(pane, prefix + L"_drag.png");

    ph->Unload();
    DestroyWindow(host);
    wprintf(L"done\n");
    return 0;
}
