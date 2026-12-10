// ModelPreview.exe: a window that shows one model with the same interactive view as the preview
// pane (it loads ModelPreview.dll from its own folder and hosts the preview handler), so Model
// Preview can be picked in Open With and set as the app for 3D model files.
//
//   ModelPreview.exe [file]       open a model (or an empty window to drop one on)
//   --associate / --unassociate   make Model Preview the app for these files for this user, or undo it
//   --register-user / --unregister-user
//                                 claim (or release) this user's own file types for the preview and
//                                 thumbnail handlers; the installer runs it as the signed-in user
//   --diagnose [file]             write a report of which handlers Explorer will use, and open it
//   --refresh-explorer            restart File Explorer and clear its thumbnail cache
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <cstdio>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

// {0C0921B3-F9B2-484C-9A65-4B2A03153517}, see src/shell/common.h
constexpr CLSID CLSID_ModelPreviewHandler = {0x0c0921b3, 0xf9b2, 0x484c, {0x9a, 0x65, 0x4b, 0x2a, 0x03, 0x15, 0x35, 0x17}};
const wchar_t kPreviewKey[] = L"{8895b1c6-b41f-4c1c-a562-0d564250836f}";
const wchar_t kThumbKey[] = L"{e357fccd-a995-4576-b01f-234630154e96}";
const wchar_t kAssocBackup[] = L"Software\\ModelPreview\\Associations";
const wchar_t kAppName[] = L"Model Preview";

struct FileType {
    const wchar_t* ext;
    const wchar_t* progId;
    bool associate;  // made the double-click app by --associate (print and CAD files only)
};
// Scene formats (glTF, FBX, OBJ, PLY) get the preview and an Open With entry, but --associate
// leaves their double-click app alone: people usually open those in Blender or a game engine.
const FileType kTypes[] = {{L".stl", L"ModelPreview.stl", true},   {L".3mf", L"ModelPreview.3mf", true},
                           {L".step", L"ModelPreview.step", true}, {L".stp", L"ModelPreview.step", true},
                           {L".igs", L"ModelPreview.iges", true},  {L".iges", L"ModelPreview.iges", true},
                           {L".glb", L"ModelPreview.glb", false},  {L".gltf", L"ModelPreview.gltf", false},
                           {L".fbx", L"ModelPreview.fbx", false},  {L".obj", L"ModelPreview.obj", false},
                           {L".ply", L"ModelPreview.ply", false}};

std::wstring ExeDir() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, ARRAYSIZE(buf));
    std::wstring p(buf, n);
    return p.substr(0, p.find_last_of(L'\\'));
}

std::wstring GetStr(HKEY root, const std::wstring& key, const wchar_t* name = nullptr) {
    wchar_t buf[1024];
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, key.c_str(), name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, buf,
                     &size) != ERROR_SUCCESS)
        return L"";
    return buf;
}

bool HasValue(HKEY root, const std::wstring& key, const wchar_t* name) {
    return RegGetValueW(root, key.c_str(), name, RRF_RT_ANY, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

bool KeyExists(HKEY root, const std::wstring& key) {
    HKEY h;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return false;
    RegCloseKey(h);
    return true;
}

LSTATUS SetStr(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& v) {
    return RegSetKeyValueW(root, key.c_str(), name, REG_SZ, v.c_str(), DWORD((v.size() + 1) * sizeof(wchar_t)));
}

std::vector<std::wstring> ValueNames(HKEY root, const std::wstring& key) {
    std::vector<std::wstring> out;
    HKEY h;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return out;
    for (DWORD i = 0;; ++i) {
        wchar_t name[1024];
        DWORD n = ARRAYSIZE(name);
        if (RegEnumValueW(h, i, name, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        out.emplace_back(name, n);
    }
    RegCloseKey(h);
    return out;
}

std::wstring FileExtsKey(const wchar_t* ext) {
    return std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\") + ext;
}

std::wstring UserChoiceProgId(const wchar_t* ext) {
    std::wstring fe = FileExtsKey(ext);
    std::wstring p = GetStr(HKEY_CURRENT_USER, fe + L"\\UserChoiceLatest\\ProgId", L"ProgId");
    if (p.empty()) p = GetStr(HKEY_CURRENT_USER, fe + L"\\UserChoiceLatest", L"ProgId");
    if (p.empty()) p = GetStr(HKEY_CURRENT_USER, fe + L"\\UserChoice", L"ProgId");
    return p;
}

// ---------------------------------------------------------------------------------------------
// Calls into ModelPreview.dll next to this program.

using HrFn = HRESULT(__stdcall*)();

HRESULT CallDll(const char* fn) {
    HMODULE dll = LoadLibraryExW((ExeDir() + L"\\ModelPreview.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!dll) return HRESULT_FROM_WIN32(GetLastError());
    auto f = reinterpret_cast<HrFn>(GetProcAddress(dll, fn));
    HRESULT hr = f ? f() : E_NOINTERFACE;
    FreeLibrary(dll);
    return hr;
}

// ---------------------------------------------------------------------------------------------
// Default app for this user.

void OpenDefaultAppsSettings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps?registeredAppMachine=Model%20Preview", nullptr, nullptr,
                  SW_SHOWNORMAL);
}

// True when double-clicking a file of this type runs ModelPreview.exe.
bool OpensWithUs(const wchar_t* ext) {
    wchar_t buf[MAX_PATH * 2] = L"";
    DWORD n = ARRAYSIZE(buf);
    if (FAILED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, ext, nullptr, buf, &n))) return false;
    return _wcsicmp(PathFindFileNameW(buf), L"ModelPreview.exe") == 0;
}

// Points this user's .stl/.3mf/.step/.stp at Model Preview's file types. Windows keeps a
// chosen default app in a protected UserChoice key that programs may not write; removing it
// hands the choice back to the file type's default, which is now ours. If Windows refuses,
// open Settings at Model Preview's page so the person can choose it there.
int Associate() {
    bool blocked = false;
    for (auto& t : kTypes) {
        if (!t.associate) continue;
        std::wstring cls = std::wstring(L"Software\\Classes\\") + t.ext;
        if (!HasValue(HKEY_CURRENT_USER, kAssocBackup, t.ext))
            SetStr(HKEY_CURRENT_USER, kAssocBackup, t.ext, GetStr(HKEY_CURRENT_USER, cls));
        SetStr(HKEY_CURRENT_USER, cls, nullptr, t.progId);
        SetStr(HKEY_CURRENT_USER, cls + L"\\OpenWithProgids", t.progId, L"");
        std::wstring fe = FileExtsKey(t.ext);
        for (auto sub : {L"\\UserChoice", L"\\UserChoiceLatest"}) {
            std::wstring k = fe + sub;
            if (!KeyExists(HKEY_CURRENT_USER, k)) continue;
            RegDeleteTreeW(HKEY_CURRENT_USER, k.c_str());
            RegDeleteKeyW(HKEY_CURRENT_USER, k.c_str());
            if (KeyExists(HKEY_CURRENT_USER, k) && _wcsicmp(UserChoiceProgId(t.ext).c_str(), t.progId) != 0)
                blocked = true;
        }
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    // Windows 11 may ignore a file type's default once the chosen app is cleared, and then
    // asks which app to use on every double-click. Check what a double-click really runs.
    for (auto& t : kTypes)
        if (t.associate && !OpensWithUs(t.ext)) blocked = true;
    if (blocked) OpenDefaultAppsSettings();
    return 0;
}

int Unassociate() {
    for (auto& t : kTypes) {
        if (!HasValue(HKEY_CURRENT_USER, kAssocBackup, t.ext)) continue;
        std::wstring cls = std::wstring(L"Software\\Classes\\") + t.ext;
        if (_wcsicmp(GetStr(HKEY_CURRENT_USER, cls).c_str(), t.progId) == 0) {
            std::wstring old = GetStr(HKEY_CURRENT_USER, kAssocBackup, t.ext);
            if (old.empty()) RegDeleteKeyValueW(HKEY_CURRENT_USER, cls.c_str(), nullptr);
            else SetStr(HKEY_CURRENT_USER, cls, nullptr, old);
        }
        RegDeleteKeyValueW(HKEY_CURRENT_USER, (cls + L"\\OpenWithProgids").c_str(), t.progId);
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, kAssocBackup);
    RegDeleteKeyW(HKEY_CURRENT_USER, kAssocBackup);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return 0;
}

// ---------------------------------------------------------------------------------------------
// Restart File Explorer (as the signed-in user) and clear its thumbnail cache.

int RefreshExplorer() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{sizeof(pe)};
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    if (snap != INVALID_HANDLE_VALUE) {
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            DWORD s = 0;
            if (_wcsicmp(pe.szExeFile, L"explorer.exe") || !ProcessIdToSessionId(pe.th32ProcessID, &s) || s != session)
                continue;
            if (HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID)) {
                TerminateProcess(p, 0);
                WaitForSingleObject(p, 5000);
                CloseHandle(p);
            }
        }
        CloseHandle(snap);
    }
    wchar_t* local = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
        std::wstring dir = std::wstring(local) + L"\\Microsoft\\Windows\\Explorer\\";
        CoTaskMemFree(local);
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileW((dir + L"thumbcache_*.db").c_str(), &fd);
        if (f != INVALID_HANDLE_VALUE) {
            do DeleteFileW((dir + fd.cFileName).c_str());
            while (FindNextFileW(f, &fd));
            FindClose(f);
        }
    }
    // Explorer restarts itself as the shell when it was killed; start it if it did not.
    Sleep(1500);
    if (!FindWindowW(L"Shell_TrayWnd", nullptr)) {
        wchar_t win[MAX_PATH];
        GetWindowsDirectoryW(win, MAX_PATH);
        ShellExecuteW(nullptr, nullptr, (std::wstring(win) + L"\\explorer.exe").c_str(), nullptr, nullptr, SW_SHOW);
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------
// Report of what Explorer will use, to send when previews do not appear.

std::wstring ClassName(const std::wstring& clsid) {
    if (clsid.empty()) return L"";
    std::wstring n = GetStr(HKEY_CLASSES_ROOT, L"CLSID\\" + clsid);
    std::wstring dll = GetStr(HKEY_CLASSES_ROOT, L"CLSID\\" + clsid + L"\\InprocServer32");
    return n + (dll.empty() ? L"" : L"  [" + dll + L"]");
}

std::wstring Assoc(const wchar_t* ext, ASSOCSTR what, const wchar_t* extra = nullptr) {
    wchar_t buf[1024] = L"";
    DWORD n = ARRAYSIZE(buf);
    if (FAILED(AssocQueryStringW(ASSOCF_INIT_DEFAULTTOSTAR, what, ext, extra, buf, &n))) return L"(none)";
    return buf;
}

std::wstring FileVersion(const std::wstring& path) {
    DWORD h = 0, n = GetFileVersionInfoSizeW(path.c_str(), &h);
    if (!n) return L"?";
    std::vector<BYTE> buf(n);
    VS_FIXEDFILEINFO* fi = nullptr;
    UINT len = 0;
    if (!GetFileVersionInfoW(path.c_str(), 0, n, buf.data()) || !VerQueryValueW(buf.data(), L"\\", (void**)&fi, &len))
        return L"?";
    wchar_t s[64];
    swprintf_s(s, L"%u.%u.%u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS), HIWORD(fi->dwFileVersionLS));
    return s;
}

int Diagnose(std::wstring out) {
    const bool show = out.empty();  // with no file named, write to %TEMP% and open it
    if (show) {
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        out = std::wstring(tmp) + L"ModelPreview-check.txt";
    }
    std::wstring r;
    auto line = [&](const std::wstring& s) { r += s + L"\r\n"; };
    const std::wstring ours = L"{0C0921B3-F9B2-484C-9A65-4B2A03153517}";
    std::wstring dll = ExeDir() + L"\\ModelPreview.dll";
    line(L"Model Preview check");
    line(L"Model Preview " + FileVersion(dll) + L" in " + ExeDir());
    OSVERSIONINFOEXW os{sizeof(os)};
    if (auto rtl = reinterpret_cast<LONG(WINAPI*)(OSVERSIONINFOEXW*)>(
            GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))
        rtl(&os);
    line(L"Windows build " + std::to_wstring(os.dwBuildNumber));
    line(L"Preview handler class (machine-wide): " +
         GetStr(HKEY_LOCAL_MACHINE, L"Software\\Classes\\CLSID\\" + ours + L"\\InprocServer32"));
    if (KeyExists(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" + ours))
        line(L"  NOTE: a per-user copy of the class exists and hides the machine-wide one.");
    line(L"");
    for (auto& t : kTypes) {
        line(L"== " + std::wstring(t.ext));
        std::wstring prev = Assoc(t.ext, ASSOCSTR_SHELLEXTENSION, kPreviewKey);
        std::wstring thumb = Assoc(t.ext, ASSOCSTR_SHELLEXTENSION, kThumbKey);
        line(L"Preview pane uses:  " + prev + L"  " + ClassName(prev) +
             (_wcsicmp(prev.c_str(), ours.c_str()) == 0 ? L"  (Model Preview, OK)" : L"  <-- not Model Preview"));
        line(L"Thumbnail uses:     " + thumb + L"  " + ClassName(thumb));
        std::wstring exe = Assoc(t.ext, ASSOCSTR_EXECUTABLE);
        line(L"Opens with:         " +
             (exe == L"(none)" ? std::wstring(L"no app chosen, Windows asks on double-click")
                               : Assoc(t.ext, ASSOCSTR_FRIENDLYAPPNAME) + L"  (" + exe + L")"));
        line(L"Chosen app (UserChoice): " + UserChoiceProgId(t.ext));
        std::wstring cls = std::wstring(L"Software\\Classes\\") + t.ext;
        line(L"File type (this user / machine): " + GetStr(HKEY_CURRENT_USER, cls) + L" / " +
             GetStr(HKEY_LOCAL_MACHINE, cls));
        line(L"PerceivedType: " + GetStr(HKEY_CLASSES_ROOT, t.ext, L"PerceivedType"));
        std::vector<std::wstring> keys = {t.ext, std::wstring(L"SystemFileAssociations\\") + t.ext};
        for (std::wstring p : {UserChoiceProgId(t.ext), GetStr(HKEY_CLASSES_ROOT, t.ext)})
            if (!p.empty()) keys.push_back(p);
        for (HKEY h : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
            for (auto& n : ValueNames(h, cls + L"\\OpenWithProgids")) keys.push_back(n);
        for (size_t i = 0; i < keys.size(); ++i) {
            bool dup = false;
            for (size_t j = 0; j < i; ++j) dup |= _wcsicmp(keys[i].c_str(), keys[j].c_str()) == 0;
            if (dup) continue;
            for (auto [h, hn] : {std::pair{HKEY_CURRENT_USER, L"user"}, std::pair{HKEY_LOCAL_MACHINE, L"machine"}}) {
                std::wstring base = L"Software\\Classes\\" + keys[i] + L"\\shellex\\";
                std::wstring p = GetStr(h, base + kPreviewKey), th = GetStr(h, base + kThumbKey);
                if (p.empty() && th.empty()) continue;
                line(L"  " + std::wstring(hn) + L" " + keys[i] + L": preview=" + (p.empty() ? L"-" : p) +
                     L" thumbnail=" + (th.empty() ? L"-" : th));
            }
        }
        line(L"");
    }
    HANDLE f = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return 1;
    DWORD w;
    WriteFile(f, "\xEF\xBB\xBF", 3, &w, nullptr);
    int n = WideCharToMultiByte(CP_UTF8, 0, r.c_str(), int(r.size()), nullptr, 0, nullptr, nullptr);
    std::string u(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, r.c_str(), int(r.size()), u.data(), n, nullptr, nullptr);
    WriteFile(f, u.data(), DWORD(u.size()), &w, nullptr);
    CloseHandle(f);
    if (show) ShellExecuteW(nullptr, L"open", out.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return 0;
}

// ---------------------------------------------------------------------------------------------
// The viewer window.

bool DarkTheme() {
    DWORD v = 1, size = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &size);
    return v == 0;
}

struct Viewer {
    HWND hwnd = nullptr;
    HMODULE dll = nullptr;
    ComPtr<IClassFactory> factory;
    ComPtr<IPreviewHandler> handler;
    std::wstring file, message = L"Drop a 3D model here (STL, 3MF, STEP, IGES, GLB, FBX, OBJ or PLY), or press Ctrl+O to open one.";
    COLORREF bg = RGB(243, 243, 243), fg = RGB(30, 30, 30);

    bool LoadDll() {
        dll = LoadLibraryExW((ExeDir() + L"\\ModelPreview.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!dll) return false;
        auto get = reinterpret_cast<HRESULT(__stdcall*)(REFCLSID, REFIID, void**)>(
            GetProcAddress(dll, "DllGetClassObject"));
        return get && SUCCEEDED(get(CLSID_ModelPreviewHandler, IID_PPV_ARGS(&factory)));
    }

    void Close() {
        if (handler) {
            handler->Unload();
            handler.Reset();
        }
    }

    void Open(const std::wstring& path) {
        Close();
        file = path;
        std::wstring name = PathFindFileNameW(path.c_str());
        SetWindowTextW(hwnd, (name + L" — " + kAppName).c_str());
        message.clear();
        ComPtr<IStream> stream;
        ComPtr<IInitializeWithStream> init;
        HRESULT hr = factory ? factory->CreateInstance(nullptr, IID_PPV_ARGS(&handler)) : E_FAIL;
        if (SUCCEEDED(hr)) hr = handler.As(&init);
        if (SUCCEEDED(hr)) hr = SHCreateStreamOnFileEx(path.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stream);
        if (SUCCEEDED(hr)) hr = init->Initialize(stream.Get(), STGM_READ);
        if (SUCCEEDED(hr)) {
            if (ComPtr<IPreviewHandlerVisuals> vis; SUCCEEDED(handler.As(&vis))) {
                vis->SetBackgroundColor(bg);
                vis->SetTextColor(fg);
            }
            RECT rc;
            GetClientRect(hwnd, &rc);
            hr = handler->SetWindow(hwnd, &rc);
            if (SUCCEEDED(hr)) hr = handler->DoPreview();
        }
        if (FAILED(hr)) {
            handler.Reset();
            wchar_t m[256];
            swprintf_s(m, L"Could not open %s (error 0x%08lX).", name.c_str(), static_cast<unsigned long>(hr));
            message = m;
        } else {
            handler->SetFocus();
        }
        InvalidateRect(hwnd, nullptr, TRUE);
    }

    void OpenDialog() {
        ComPtr<IFileOpenDialog> dlg;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
        COMDLG_FILTERSPEC filter[] = {{L"3D models", L"*.stl;*.3mf;*.step;*.stp;*.igs;*.iges;*.glb;*.gltf;*.fbx;*.obj;*.ply"},
                                      {L"All files", L"*.*"}};
        dlg->SetFileTypes(ARRAYSIZE(filter), filter);
        dlg->SetTitle(L"Open a model");
        ComPtr<IShellItem> item;
        PWSTR path = nullptr;
        if (SUCCEEDED(dlg->Show(hwnd)) && SUCCEEDED(dlg->GetResult(&item)) &&
            SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            Open(path);
            CoTaskMemFree(path);
        }
    }

    void Paint() {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH b = CreateSolidBrush(bg);
        FillRect(dc, &rc, b);
        DeleteObject(b);
        if (!handler && !message.empty()) {
            NONCLIENTMETRICSW ncm{sizeof(ncm)};
            SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
            ncm.lfMessageFont.lfHeight = -MulDiv(11, GetDpiForWindow(hwnd), 72);
            HFONT font = CreateFontIndirectW(&ncm.lfMessageFont);
            HGDIOBJ old = SelectObject(dc, font);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, fg);
            InflateRect(&rc, -24, -24);
            RECT measure = rc;
            DrawTextW(dc, message.c_str(), -1, &measure, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
            OffsetRect(&measure, 0, (rc.bottom - rc.top - (measure.bottom - measure.top)) / 2);
            measure.left = rc.left;
            measure.right = rc.right;
            DrawTextW(dc, message.c_str(), -1, &measure, DT_CENTER | DT_WORDBREAK);
            SelectObject(dc, old);
            DeleteObject(font);
        }
        EndPaint(hwnd, &ps);
    }

    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto* v = reinterpret_cast<Viewer*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        switch (m) {
            case WM_NCCREATE:
                v = static_cast<Viewer*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
                v->hwnd = h;
                SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(v));
                break;
            case WM_SIZE:
                if (v && v->handler) {
                    RECT rc{0, 0, LOWORD(l), HIWORD(l)};
                    v->handler->SetRect(&rc);
                }
                InvalidateRect(h, nullptr, TRUE);
                return 0;
            case WM_ERASEBKGND:
                return 1;
            case WM_PAINT:
                v->Paint();
                return 0;
            case WM_SETFOCUS:
                if (v->handler) v->handler->SetFocus();
                return 0;
            case WM_DROPFILES: {
                wchar_t path[MAX_PATH * 2];
                if (DragQueryFileW(reinterpret_cast<HDROP>(w), 0, path, ARRAYSIZE(path))) v->Open(path);
                DragFinish(reinterpret_cast<HDROP>(w));
                return 0;
            }
            case WM_DESTROY:
                v->Close();
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }

    int Run(const std::wstring& path) {
        if (DarkTheme()) {
            bg = RGB(25, 25, 25);
            fg = RGB(225, 225, 225);
        }
        if (!LoadDll()) {
            MessageBoxW(nullptr, L"ModelPreview.dll was not found next to ModelPreview.exe. Reinstall Model Preview.",
                        kAppName, MB_ICONERROR);
            return 1;
        }
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{sizeof(wc)};
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = Proc;
        wc.hInstance = inst;
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
        wc.hIconSm = wc.hIcon;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"ModelPreviewViewer";
        RegisterClassExW(&wc);
        UINT dpi = GetDpiForSystem();
        CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, kAppName, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                        CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(1000, dpi, 96), MulDiv(760, dpi, 96), nullptr, nullptr,
                        inst, this);
        if (!hwnd) return 1;
        BOOL dark = DarkTheme();
        DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        ShowWindow(hwnd, SW_SHOWNORMAL);
        UpdateWindow(hwnd);
        if (!path.empty()) Open(path);

        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0)) {
            if (msg.message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000)) {
                if (msg.wParam == 'O') {
                    OpenDialog();
                    continue;
                }
                if (msg.wParam == 'W') {
                    DestroyWindow(hwnd);
                    continue;
                }
            }
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                DestroyWindow(hwnd);
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        factory.Reset();
        return 0;
    }
};

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring a1 = argc > 1 ? argv[1] : L"", a2 = argc > 2 ? argv[2] : L"";
    int rc;
    if (a1 == L"--associate") rc = Associate();
    else if (a1 == L"--unassociate") rc = Unassociate();
    else if (a1 == L"--register-user") rc = SUCCEEDED(CallDll("RegisterUser")) ? 0 : 1;
    else if (a1 == L"--unregister-user") rc = SUCCEEDED(CallDll("UnregisterUser")) ? 0 : 1;
    else if (a1 == L"--diagnose") rc = Diagnose(a2);
    else if (a1 == L"--refresh-explorer") rc = RefreshExplorer();
    else if (a1 == L"--settings") {
        OpenDefaultAppsSettings();
        rc = 0;
    } else {
        Viewer v;
        rc = v.Run(a1);
    }
    LocalFree(argv);
    CoUninitialize();
    return rc;
}
