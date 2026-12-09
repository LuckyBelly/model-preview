#pragma once
#include <windows.h>
#include <objidl.h>

#include <atomic>
#include <string>
#include <vector>

#include "../core/mesh.h"

extern HINSTANCE g_hInst;
extern std::atomic<long> g_dllRefs;

inline void DllAddRef() { g_dllRefs++; }
inline void DllRelease() { g_dllRefs--; }

// {0C0921B3-F9B2-484C-9A65-4B2A03153517}
inline constexpr CLSID CLSID_ModelPreviewHandler = {0x0c0921b3, 0xf9b2, 0x484c, {0x9a, 0x65, 0x4b, 0x2a, 0x03, 0x15, 0x35, 0x17}};
// {2172104D-0802-46A4-8351-7268BAD69792}
inline constexpr CLSID CLSID_ModelThumbnailProvider = {0x2172104d, 0x0802, 0x46a4, {0x83, 0x51, 0x72, 0x68, 0xba, 0xd6, 0x97, 0x92}};

HRESULT CreatePreviewHandler(REFIID riid, void** ppv);
HRESULT CreateThumbnailProvider(REFIID riid, void** ppv);

// Reads a whole stream into memory (refuses streams over maxBytes).
HRESULT ReadAll(IStream* s, std::vector<uint8_t>& out, uint64_t maxBytes = 3ull << 30);

// Loads any supported file from memory; STEP goes through StepMesher.exe with a disk cache.
LoadedModel LoadFromBytes(const std::vector<uint8_t>& bytes, DWORD stepTimeoutMs);

// Decodes a PNG to premultiplied BGRA scaled to fit maxW x maxH (aspect kept).
bool DecodePngFit(const std::vector<uint8_t>& png, int maxW, int maxH, int& w, int& h, std::vector<uint32_t>& px);

std::wstring ModuleDir();

// Appends a line to %USERPROFILE%\AppData\LocalLow\ModelPreview\debug.txt, only if that file exists.
void DebugLog(const char* fmt, ...);
