#include <charconv>
#include <cstdio>
#include <cstring>
#include <exception>

#include "mesh.h"

Bounds ComputeBounds(const Mesh& m) {
    Bounds b;
    if (m.verts.empty()) return b;
    // Only count vertices that triangles use: 3MF files can carry stray vertices.
    b.min = b.max = m.verts[m.idx.empty() ? 0 : m.idx[0]];
    for (uint32_t i : m.idx) {
        const V3& v = m.verts[i];
        if (v.x < b.min.x) b.min.x = v.x;
        if (v.y < b.min.y) b.min.y = v.y;
        if (v.z < b.min.z) b.min.z = v.z;
        if (v.x > b.max.x) b.max.x = v.x;
        if (v.y > b.max.y) b.max.y = v.y;
        if (v.z > b.max.z) b.max.z = v.z;
    }
    b.valid = !m.idx.empty();
    return b;
}

FileKind SniffKind(const uint8_t* d, size_t n) {
    if (n >= 4 && d[0] == 'P' && d[1] == 'K' && d[2] == 3 && d[3] == 4) return FileKind::ThreeMf;
    // STEP: "ISO-10303-21;" possibly after a BOM or whitespace.
    size_t i = 0;
    if (n >= 3 && d[0] == 0xEF && d[1] == 0xBB && d[2] == 0xBF) i = 3;
    while (i < n && i < 64 && (d[i] == ' ' || d[i] == '\r' || d[i] == '\n' || d[i] == '\t')) i++;
    if (n - i >= 12 && std::memcmp(d + i, "ISO-10303-21", 12) == 0) return FileKind::Step;
    if (n >= 15) return FileKind::Stl;
    return FileKind::Unknown;
}

// ---------------------------------------------------------------- STL

static bool LooksAscii(const uint8_t* d, size_t n) {
    size_t i = 0;
    while (i < n && (d[i] == ' ' || d[i] == '\t' || d[i] == '\r' || d[i] == '\n')) i++;
    if (n - i < 5 || std::memcmp(d + i, "solid", 5) != 0) return false;
    size_t probe = n < 4096 ? n : 4096;
    for (size_t k = i; k + 5 <= probe; k++)
        if (std::memcmp(d + k, "facet", 5) == 0 || std::memcmp(d + k, "endso", 5) == 0) return true;
    return false;
}

static const char* ParseFloat(const char* p, const char* end, float& v) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    if (p < end && *p == '+') p++;
    auto r = std::from_chars(p, end, v);
    if (r.ec != std::errc()) return nullptr;
    return r.ptr;
}

bool LoadStl(const uint8_t* d, size_t n, Mesh& m) {
    m = Mesh{};
    uint32_t count = n >= 84 ? uint32_t(d[80] | (d[81] << 8) | (d[82] << 16) | (uint32_t(d[83]) << 24)) : 0;
    bool exactBinary = n >= 84 && uint64_t(84) + uint64_t(count) * 50 == n;

    if (!exactBinary && LooksAscii(d, n)) {
        const char* p = reinterpret_cast<const char*>(d);
        const char* end = p + n;
        m.verts.reserve(n / 80);
        while (p < end) {
            const void* hit = std::memchr(p, 'v', size_t(end - p));
            if (!hit) break;
            p = static_cast<const char*>(hit);
            if (end - p >= 6 && std::memcmp(p, "vertex", 6) == 0) {
                p += 6;
                V3 v;
                if (!(p = ParseFloat(p, end, v.x))) return false;
                if (!(p = ParseFloat(p, end, v.y))) return false;
                if (!(p = ParseFloat(p, end, v.z))) return false;
                m.verts.push_back(v);
            } else {
                p++;
            }
        }
    } else {
        if (n < 84) return false;
        uint64_t avail = (n - 84) / 50;
        if (count > avail) count = uint32_t(avail);
        m.verts.resize(size_t(count) * 3);
        const uint8_t* p = d + 84 + 12;
        for (uint32_t t = 0; t < count; t++, p += 50) std::memcpy(&m.verts[size_t(t) * 3], p, 36);
    }
    size_t tris = m.verts.size() / 3;
    m.verts.resize(tris * 3);
    m.idx.resize(tris * 3);
    for (size_t i = 0; i < m.idx.size(); i++) m.idx[i] = uint32_t(i);
    return tris > 0;
}

// ---------------------------------------------------------------- dispatch

LoadedModel LoadModel(const uint8_t* data, size_t size) {
    LoadedModel r;
    try {
        switch (SniffKind(data, size)) {
            case FileKind::Stl:
                r.format = "STL";
                if (!LoadStl(data, size, r.mesh)) r.error = "No triangles found in this STL file.";
                break;
            case FileKind::ThreeMf:
                r.format = "3MF";
                if (!Load3mf(data, size, r) && r.error.empty()) r.error = "No printable objects found in this 3MF file.";
                break;
            case FileKind::Step:
                r.format = "STEP";
                r.error = "STEP files are meshed by StepMesher.exe.";
                break;
            default:
                r.error = "Unrecognised file.";
        }
    } catch (const std::bad_alloc&) {
        r.mesh = Mesh{};
        r.error = "The model is too large to preview.";
    } catch (const std::exception& e) {
        r.mesh = Mesh{};
        r.error = std::string("Could not read the file: ") + e.what();
    }
    return r;
}

// ---------------------------------------------------------------- mesh cache file

namespace {
const char kMagic[4] = {'M', 'P', 'M', '1'};
}

bool WriteMeshFile(const std::wstring& path, const Mesh& m) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") || !f) return false;
    uint32_t hdr[3] = {uint32_t(m.verts.size()), uint32_t(m.triCount()), m.triColor.empty() ? 0u : 1u};
    bool ok = fwrite(kMagic, 4, 1, f) == 1 && fwrite(hdr, sizeof(hdr), 1, f) == 1;
    if (ok && !m.verts.empty()) ok = fwrite(m.verts.data(), sizeof(V3), m.verts.size(), f) == m.verts.size();
    if (ok && !m.idx.empty()) ok = fwrite(m.idx.data(), 4, m.idx.size(), f) == m.idx.size();
    if (ok && hdr[2]) ok = fwrite(m.triColor.data(), 4, m.triColor.size(), f) == m.triColor.size();
    ok = (fclose(f) == 0) && ok;
    return ok;
}

bool ReadMeshFile(const std::wstring& path, Mesh& m) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return false;
    char magic[4];
    uint32_t hdr[3];
    bool ok = fread(magic, 4, 1, f) == 1 && std::memcmp(magic, kMagic, 4) == 0 && fread(hdr, sizeof(hdr), 1, f) == 1 &&
              hdr[0] < (1u << 28) && hdr[1] < (1u << 28);
    if (ok) {
        try {
            m.verts.resize(hdr[0]);
            m.idx.resize(size_t(hdr[1]) * 3);
            m.triColor.resize(hdr[2] ? hdr[1] : 0);
        } catch (...) {
            ok = false;
        }
    }
    if (ok && hdr[0]) ok = fread(m.verts.data(), sizeof(V3), hdr[0], f) == hdr[0];
    if (ok && hdr[1]) ok = fread(m.idx.data(), 4, m.idx.size(), f) == m.idx.size();
    if (ok && hdr[2]) ok = fread(m.triColor.data(), 4, m.triColor.size(), f) == m.triColor.size();
    fclose(f);
    if (ok)
        for (uint32_t i : m.idx)
            if (i >= hdr[0]) return false;
    return ok;
}
