// StepMesher: reads a STEP file with OpenCascade, tessellates it, and writes a .mpm mesh
// (see core/loaders.cpp) for the preview handler. Runs as its own process so a slow or
// crashing CAD import never takes down Explorer.
//
// Usage: StepMesher <in.step> <out.mpm>
// Exit codes: 0 ok, 2 usage, 3 unreadable, 4 no geometry, 5 write failed, 6 exception.
#include <windows.h>

#include <BRepBndLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <Bnd_Box.hxx>
#include <IGESCAFControl_Reader.hxx>
#include <Message.hxx>
#include <Message_Gravity.hxx>
#include <Message_PrinterOStream.hxx>
#include <Poly_Triangle.hxx>
#include <RWMesh_FaceIterator.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <Standard_Failure.hxx>
#include <TDF_LabelSequence.hxx>
#include <TDocStd_Document.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFPrs_DocumentExplorer.hxx>

#include <cstdio>
#include <string>

#include "../core/mesh.h"

namespace {

std::string Narrow(const wchar_t* w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

// IGES or STEP, judged from the file's start the same way the preview handler does.
bool IsIges(const wchar_t* path) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"rb") != 0 || !f) return false;
    uint8_t head[4096];
    size_t n = fread(head, 1, sizeof(head), f);
    fclose(f);
    return SniffKind(head, n) == FileKind::Iges;
}

int Run(const wchar_t* inPath, const wchar_t* outPath) {
    // Quiet: OpenCascade prints progress to stdout otherwise.
    for (auto& p : Message::DefaultMessenger()->Printers()) p->SetTraceLevel(Message_Fail);

    Handle(TDocStd_Document) doc;
    XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", doc);

    if (IsIges(inPath)) {
        IGESCAFControl_Reader reader;
        reader.SetColorMode(true);
        reader.SetNameMode(false);
        reader.SetLayerMode(false);
        if (reader.ReadFile(Narrow(inPath).c_str()) != IFSelect_RetDone) return 3;
        if (!reader.Transfer(doc)) return 3;
    } else {
        STEPCAFControl_Reader reader;
        reader.SetColorMode(true);
        reader.SetNameMode(false);
        reader.SetLayerMode(false);
        reader.SetPropsMode(false);
        reader.SetGDTMode(false);
        reader.SetMatMode(false);
        reader.SetViewMode(false);
        if (reader.ReadFile(Narrow(inPath).c_str()) != IFSelect_RetDone) return 3;
        if (!reader.Transfer(doc)) return 3;
    }

    // Scale to millimetres from whatever unit the document ended up in.
    double unitMeters = 0.001;
    double toMm = 1.0;
    if (XCAFDoc_DocumentTool::GetLengthUnit(doc, unitMeters) && unitMeters > 0) toMm = unitMeters * 1000.0;

    Handle(XCAFDoc_ShapeTool) shapes = XCAFDoc_DocumentTool::ShapeTool(doc->Main());
    TDF_LabelSequence roots;
    shapes->GetFreeShapes(roots);
    if (roots.IsEmpty()) return 4;

    // One tolerance for the whole model: fine enough to look smooth, coarse enough to stay quick.
    Bnd_Box box;
    for (Standard_Integer i = 1; i <= roots.Length(); i++) BRepBndLib::Add(XCAFDoc_ShapeTool::GetShape(roots(i)), box);
    if (box.IsVoid()) return 4;
    double diag = std::sqrt(box.SquareExtent());
    double deflection = std::max(diag * 0.0012, 1e-6);
    for (Standard_Integer i = 1; i <= roots.Length(); i++) {
        BRepMesh_IncrementalMesh mesher(XCAFDoc_ShapeTool::GetShape(roots(i)), deflection, false, 0.35, true);
    }

    Mesh mesh;
    bool anyColor = false;
    for (XCAFPrs_DocumentExplorer exp(doc, XCAFPrs_DocumentExplorerFlags_OnlyLeafNodes); exp.More(); exp.Next()) {
        const XCAFPrs_DocumentNode& node = exp.Current();
        for (RWMesh_FaceIterator face(node.RefLabel, node.Location, true, node.Style); face.More(); face.Next()) {
            if (face.IsEmptyMesh()) continue;
            uint32_t color = 0;
            if (face.HasFaceColor()) {
                Standard_Real r, g, b;
                face.FaceColor().GetRGB().Values(r, g, b, Quantity_TOC_sRGB);
                color = 0xFF000000u | (uint32_t(r * 255 + 0.5) << 16) | (uint32_t(g * 255 + 0.5) << 8) |
                        uint32_t(b * 255 + 0.5);
                anyColor = true;
            }
            const uint32_t base = uint32_t(mesh.verts.size());
            const int lower = face.NodeLower();
            for (int n = lower; n <= face.NodeUpper(); n++) {
                gp_Pnt p = face.NodeTransformed(n);
                mesh.verts.push_back({float(p.X() * toMm), float(p.Y() * toMm), float(p.Z() * toMm)});
            }
            for (int t = face.ElemLower(); t <= face.ElemUpper(); t++) {
                Standard_Integer a, b, c;
                face.TriangleOriented(t).Get(a, b, c);
                mesh.idx.push_back(base + uint32_t(a - lower));
                mesh.idx.push_back(base + uint32_t(b - lower));
                mesh.idx.push_back(base + uint32_t(c - lower));
                mesh.triColor.push_back(color);
            }
        }
    }
    if (!anyColor) mesh.triColor.clear();
    if (mesh.empty()) return 4;

    std::wstring tmp = std::wstring(outPath) + L".tmp" + std::to_wstring(GetCurrentProcessId());
    if (!WriteMeshFile(tmp, mesh)) return 5;
    if (!MoveFileExW(tmp.c_str(), outPath, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return 5;
    }
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    if (argc < 3) {
        fwprintf(stderr, L"usage: StepMesher <in.step> <out.mpm> [--delete-input]\n");
        return 2;
    }
    int rc;
    try {
        rc = Run(argv[1], argv[2]);
    } catch (const Standard_Failure& e) {
        fprintf(stderr, "OpenCascade error: %s\n", e.GetMessageString());
        rc = 6;
    } catch (...) {
        rc = 6;
    }
    if (argc > 3 && wcscmp(argv[3], L"--delete-input") == 0) DeleteFileW(argv[1]);
    if (rc == 3 || rc == 4 || rc == 6) {
        // Remember the failure so previews stop retrying this file.
        HANDLE h = CreateFileW((std::wstring(argv[2]) + L".failed").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    return rc;
}
