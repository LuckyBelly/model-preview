#include <shlobj.h>
#include <shlwapi.h>

#include <new>
#include <string>

#include "common.h"

HINSTANCE g_hInst = nullptr;
std::atomic<long> g_dllRefs{0};

namespace {

const wchar_t* kExtensions[] = {L".stl", L".3mf", L".step", L".stp"};
const wchar_t kPreviewHandlerKey[] = L"{8895b1c6-b41f-4c1c-a562-0d564250836f}";
const wchar_t kThumbnailKey[] = L"{e357fccd-a995-4576-b01f-234630154e96}";
const wchar_t kPrevhostAppId[] = L"{6d2b5079-2f0b-48dd-ab7f-97cec514d30b}";  // 64-bit prevhost.exe
const wchar_t kPreviewName[] = L"3D Model Preview Handler (STL, 3MF, STEP)";
const wchar_t kThumbName[] = L"3D Model Thumbnail Provider (STL, 3MF, STEP)";
// Where machine-wide mappings we replaced are kept (value name = key path, data = old CLSID).
const wchar_t kBackupKey[] = L"Software\\ModelPreview\\ReplacedHandlers";

class ClassFactory final : public IClassFactory {
public:
    explicit ClassFactory(HRESULT (*create)(REFIID, void**)) : create_(create) { DllAddRef(); }
    ~ClassFactory() { DllRelease(); }
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    IFACEMETHODIMP_(ULONG) Release() override {
        ULONG r = --refs_;
        if (!r) delete this;
        return r;
    }
    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        return create_(riid, ppv);
    }
    IFACEMETHODIMP LockServer(BOOL lock) override {
        lock ? DllAddRef() : DllRelease();
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    HRESULT (*create_)(REFIID, void**);
};

std::wstring GuidString(REFGUID g) {
    wchar_t buf[64];
    StringFromGUID2(g, buf, ARRAYSIZE(buf));
    return buf;
}

HRESULT SetString(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    HKEY h;
    LSTATUS s = RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &h, nullptr);
    if (s != ERROR_SUCCESS) return HRESULT_FROM_WIN32(s);
    s = RegSetValueExW(h, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       DWORD((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(h);
    return HRESULT_FROM_WIN32(s);
}

HRESULT SetDword(HKEY root, const std::wstring& key, const wchar_t* name, DWORD value) {
    HKEY h;
    LSTATUS s = RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &h, nullptr);
    if (s != ERROR_SUCCESS) return HRESULT_FROM_WIN32(s);
    s = RegSetValueExW(h, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(h);
    return HRESULT_FROM_WIN32(s);
}

std::wstring GetString(HKEY root, const std::wstring& key) {
    wchar_t buf[128];
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return L"";
    return buf;
}

// Removes a shellex handler key only if it still points at our class.
void RemoveIfOurs(HKEY root, const std::wstring& key, const std::wstring& clsid) {
    if (_wcsicmp(GetString(root, key).c_str(), clsid.c_str()) == 0) RegDeleteTreeW(root, key.c_str());
}

std::wstring ModulePath() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(g_hInst, buf, ARRAYSIZE(buf));
    return std::wstring(buf, n);
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hInst = h;
        DisableThreadLibraryCalls(h);
    }
    return TRUE;
}

STDAPI DllCanUnloadNow() { return g_dllRefs == 0 ? S_OK : S_FALSE; }

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    HRESULT (*create)(REFIID, void**) = nullptr;
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    DebugLog("DllGetClassObject %ls in %ls", GuidString(clsid).c_str(), exe);
    if (clsid == CLSID_ModelPreviewHandler) create = CreatePreviewHandler;
    else if (clsid == CLSID_ModelThumbnailProvider) create = CreateThumbnailProvider;
    else return CLASS_E_CLASSNOTAVAILABLE;
    auto* f = new (std::nothrow) ClassFactory(create);
    if (!f) return E_OUTOFMEMORY;
    HRESULT hr = f->QueryInterface(riid, ppv);
    f->Release();
    return hr;
}

bool IsElevated() {
    HANDLE token = nullptr;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    bool r = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) &&
             GetTokenInformation(token, TokenElevation, &e, sizeof(e), &n) && e.TokenIsElevated;
    if (token) CloseHandle(token);
    return r;
}

// The COM classes go machine-wide (HKLM) when we run elevated: Explorer's preview host
// (prevhost.exe) and its isolated thumbnail host only activate machine-wide classes.
// Without elevation they go per-user, which gives thumbnails (in-process) but no preview pane.
// The file type mappings are always per-user, where they take precedence over machine-wide ones.
STDAPI DllRegisterServer() {
    const bool machine = IsElevated();
    const HKEY clsRoot = machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    const HKEY root = HKEY_CURRENT_USER;
    const std::wstring classes = L"Software\\Classes\\";
    const std::wstring path = ModulePath();
    const std::wstring prev = GuidString(CLSID_ModelPreviewHandler);
    const std::wstring thumb = GuidString(CLSID_ModelThumbnailProvider);
    HRESULT hr = S_OK;
    auto ok = [&](HRESULT r) {
        if (FAILED(r) && SUCCEEDED(hr)) hr = r;
    };

    std::wstring pk = classes + L"CLSID\\" + prev;
    std::wstring tk = classes + L"CLSID\\" + thumb;
    if (machine) {
        // A per-user copy would shadow the machine-wide one.
        RegDeleteTreeW(HKEY_CURRENT_USER, pk.c_str());
        RegDeleteTreeW(HKEY_CURRENT_USER, tk.c_str());
    }
    ok(SetString(clsRoot, pk, nullptr, kPreviewName));
    ok(SetString(clsRoot, pk, L"DisplayName", kPreviewName));
    ok(SetString(clsRoot, pk, L"AppID", kPrevhostAppId));
    ok(SetDword(clsRoot, pk, L"DisableLowILProcessIsolation", 1));
    ok(SetString(clsRoot, pk + L"\\InprocServer32", nullptr, path));
    ok(SetString(clsRoot, pk + L"\\InprocServer32", L"ThreadingModel", L"Apartment"));
    ok(SetString(clsRoot, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", prev.c_str(),
                 kPreviewName));

    ok(SetString(clsRoot, tk, nullptr, kThumbName));
    ok(SetString(clsRoot, tk + L"\\InprocServer32", nullptr, path));
    ok(SetString(clsRoot, tk + L"\\InprocServer32", L"ThreadingModel", L"Apartment"));
    // Per-user classes are invisible to the isolated thumbnail host, so they must run inside
    // Explorer; GetThumbnail is guarded so a bad file cannot crash it.
    if (!machine) ok(SetDword(clsRoot, tk, L"DisableProcessIsolation", 1));

    for (auto ext : kExtensions) {
        for (std::wstring base : {classes + ext, classes + L"SystemFileAssociations\\" + ext}) {
            for (auto [key, value] : {std::pair{kPreviewHandlerKey, prev}, std::pair{kThumbnailKey, thumb}}) {
                std::wstring k = base + L"\\shellex\\" + key;
                ok(SetString(root, k, nullptr, value));
                if (!machine) continue;
                // Explorer itself only follows machine-wide mappings. Keep whatever was there so
                // unregistering can put it back.
                std::wstring old = GetString(HKEY_LOCAL_MACHINE, k);
                if (!old.empty() && _wcsicmp(old.c_str(), value.c_str()) != 0)
                    ok(SetString(HKEY_LOCAL_MACHINE, kBackupKey, k.c_str(), old));
                ok(SetString(HKEY_LOCAL_MACHINE, k, nullptr, value));
            }
        }
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return hr;
}

STDAPI DllUnregisterServer() {
    const HKEY root = HKEY_CURRENT_USER;
    const std::wstring classes = L"Software\\Classes\\";
    const std::wstring prev = GuidString(CLSID_ModelPreviewHandler);
    const std::wstring thumb = GuidString(CLSID_ModelThumbnailProvider);
    for (auto ext : kExtensions) {
        for (std::wstring base : {classes + ext, classes + L"SystemFileAssociations\\" + ext}) {
            for (auto [key, value] : {std::pair{kPreviewHandlerKey, prev}, std::pair{kThumbnailKey, thumb}}) {
                std::wstring k = base + L"\\shellex\\" + key;
                RemoveIfOurs(root, k, value);
                // Machine-wide (only works elevated): restore what we replaced, else remove ours.
                if (_wcsicmp(GetString(HKEY_LOCAL_MACHINE, k).c_str(), value.c_str()) != 0) continue;
                wchar_t buf[128];
                DWORD size = sizeof(buf);
                if (RegGetValueW(HKEY_LOCAL_MACHINE, kBackupKey, k.c_str(), RRF_RT_REG_SZ, nullptr, buf, &size) ==
                    ERROR_SUCCESS)
                    SetString(HKEY_LOCAL_MACHINE, k, nullptr, buf);
                else
                    RegDeleteTreeW(HKEY_LOCAL_MACHINE, k.c_str());
            }
        }
    }
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, kBackupKey);
    for (HKEY r : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {  // HKLM only succeeds when elevated
        RegDeleteTreeW(r, (classes + L"CLSID\\" + prev).c_str());
        RegDeleteTreeW(r, (classes + L"CLSID\\" + thumb).c_str());
        RegDeleteKeyValueW(r, L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers", prev.c_str());
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return S_OK;
}
