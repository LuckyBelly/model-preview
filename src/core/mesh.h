#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct V3 {
    float x, y, z;
};

// Triangle mesh in millimetres, world space, Z up (the 3D printing convention).
struct Mesh {
    std::vector<V3> verts;
    std::vector<uint32_t> idx;       // 3 per triangle
    std::vector<uint32_t> triColor;  // 0xAARRGGBB per triangle; empty = use default colour

    size_t triCount() const { return idx.size() / 3; }
    bool empty() const { return idx.empty(); }
};

struct Bounds {
    V3 min{0, 0, 0}, max{0, 0, 0};
    bool valid = false;
};

Bounds ComputeBounds(const Mesh& m);

// What a file turned into: a mesh, and/or a picture the file carries (3MF slicer thumbnails).
struct LoadedModel {
    Mesh mesh;
    std::vector<uint8_t> embeddedPng;  // used only when there is no mesh to draw
    std::string format;                // "STL", "3MF", "STEP", "IGES", "GLB", "glTF", "FBX", "OBJ", "PLY"
    std::string note;                  // e.g. "plate 1 of 3"
    std::string error;                 // set when nothing could be read
};

// Step and Iges are meshed out of process by StepMesher.exe; the rest are read here.
enum class FileKind { Unknown, Stl, ThreeMf, Step, Iges, Gltf, Fbx, Obj, Ply };

inline bool NeedsMesher(FileKind k) { return k == FileKind::Step || k == FileKind::Iges; }

FileKind SniffKind(const uint8_t* data, size_t size);

// Parses an in-memory file. Never throws; on failure LoadedModel::error is set.
// STEP is not handled here (it needs the out-of-process mesher); see step_bridge.h.
LoadedModel LoadModel(const uint8_t* data, size_t size);

bool LoadStl(const uint8_t* data, size_t size, Mesh& out);
bool Load3mf(const uint8_t* data, size_t size, LoadedModel& out);
bool LoadGltf(const uint8_t* data, size_t size, LoadedModel& out);  // GLB, or .gltf with embedded data
bool LoadFbx(const uint8_t* data, size_t size, LoadedModel& out);
bool LoadObj(const uint8_t* data, size_t size, LoadedModel& out);
bool LoadPly(const uint8_t* data, size_t size, LoadedModel& out);

// Compact binary mesh cache written by StepMesher.exe.
bool ReadMeshFile(const std::wstring& path, Mesh& out);
bool WriteMeshFile(const std::wstring& path, const Mesh& m);
