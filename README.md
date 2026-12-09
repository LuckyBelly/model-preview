# Model Preview: STL, 3MF and STEP in Windows Explorer

Brings back 3D previews in File Explorer now that Windows no longer ships 3D Viewer:

- **Thumbnails** for `.stl`, `.3mf`, `.step` and `.stp` files (transparent background, shaded, ink outlines).
- **Preview pane** (Alt+P): drag to rotate, right-drag to pan, scroll to zoom, double-click to reset.
  Shows the size in mm and the triangle count.

What it reads:

| Format | Details |
|---|---|
| STL | Binary and ASCII. |
| 3MF | Core spec, components, production extension (multi-file projects), base materials and colour groups. Bambu Studio and OrcaSlicer projects: filament colours, modifier parts skipped, multi-plate projects show plate 1. Sliced `.gcode.3mf` with no model falls back to the slicer's own plate image. |
| STEP | Meshed by `StepMesher.exe` (OpenCascade 7.8.1) in its own process, with face and part colours. Results are cached in `%USERPROFILE%\AppData\LocalLow\ModelPreview\cache` (capped at about 512 MB), so a file is only meshed once. |

Rendering is a multithreaded CPU rasterizer, so it does not depend on the GPU or driver. A 3.4-million-triangle, 162 MB STL loads in about 70 ms and renders in about 220 ms.

## Install on a PC

1. Download `ModelPreviewSetup-<version>.exe` from the repo's **Releases** page (sign in to GitHub first; the repo is private).
2. Run it and approve the administrator prompt. Windows SmartScreen may warn that the app is unrecognised,
   because the installer is not code-signed: click **More info → Run anyway**.
3. In File Explorer press Alt+P for the preview pane. If previews don't appear, sign out and back in.

Uninstall from Settings → Apps → *Model Preview*. Installing a newer version over an old one just upgrades it.

## Release a new version

1. Bump `AppVersion` in `installer\ModelPreview.iss`.
2. Run `.\package.cmd`: it builds everything and writes `dist\ModelPreviewSetup-<version>.exe`
   (needs Inno Setup 6: `winget install JRSoftware.InnoSetup`).
3. Publish it: `gh release create v<version> dist\ModelPreviewSetup-<version>.exe --generate-notes`.

## Build

Needs Visual Studio 2022+ Build Tools (C++ workload, which includes CMake and Ninja).

```powershell
.\build.cmd                                   # STL and 3MF only
.\build.cmd C:\code\model-preview\third_party\occt   # also StepMesher.exe
.\tools\copy-deps.ps1 -Exe .\build\StepMesher.exe -OcctBin .\third_party\occt\bin
```

`third_party\occt` holds `include\`, `lib\` and `bin\` from the PyPI wheels
`netgen-occt-devel==7.8.1` and `netgen-occt==7.8.1` (unzip them; the files are under `*.data\data\`).

## Install from a build folder (development)

```powershell
.\install.ps1 -ClearThumbnailCache
```

Copies the files to `%LOCALAPPDATA%\Programs\ModelPreview\<version>` and registers the handlers machine-wide,
which takes one administrator approval. A per-user registration is not enough on Windows 11:

- Explorer's preview host (`prevhost.exe`) and its isolated thumbnail host only load machine-wide COM classes.
- Explorer only follows machine-wide file type mappings (`HKLM\Software\Classes\.stl\shellex\...`), even though
  other programs, and `AssocQueryString`, see per-user ones. With only per-user mappings, the pane falls back to
  "Microsoft Preview Creator", which just shows the file's thumbnail.

If another tool already owns the thumbnail or preview mapping for `.stl`, `.3mf`, `.step` or `.stp`, its entry
is saved under `HKLM\Software\ModelPreview\ReplacedHandlers` and put back on uninstall.

`-ClearThumbnailCache` restarts Explorer and deletes cached thumbnails, so files another tool already
thumbnailed get new ones. Without it, those files keep their old thumbnails until they change.

`.\uninstall.ps1` removes everything (one administrator approval).

To diagnose the handlers inside Explorer, create an empty
`%USERPROFILE%\AppData\LocalLow\ModelPreview\debug.txt`; calls are appended to it while it exists. (In testing
the `prevhost.exe` instance did not manage to write to it, so this covers the thumbnail host and the test tools.)

## Testing tools

- `build\modelrender.exe <model> <out.png> [size] [yawDeg pitchDeg]` renders a file exactly as the thumbnail would.
- `build\previewhost.exe <model> <outPrefix>` resolves the registered handlers the way Explorer does, hosts the
  preview handler, simulates a drag, and saves `_pane.png`, `_drag.png` and `_thumb.png`.

## Layout

- `src/core`: ZIP and inflate, STL and 3MF readers, renderer (no Windows dependencies beyond the CRT).
- `src/shell`: the COM DLL: preview handler, thumbnail provider, STEP bridge, registration.
- `src/stepmesher`: the OpenCascade mesher process.
- `src/tools`: the two test tools.
