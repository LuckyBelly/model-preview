# Copies the OpenCascade DLLs (and the VC++ runtime) that StepMesher.exe needs next to it.
# Walks the import tables with dumpbin, so only DLLs that are actually used get copied.
param(
    [Parameter(Mandatory)] [string] $Exe,
    [Parameter(Mandatory)] [string] $OcctBin
)
$ErrorActionPreference = 'Stop'
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$dumpbin = Get-ChildItem "$vs\VC\Tools\MSVC" -Recurse -Filter dumpbin.exe | Where-Object FullName -match 'Hostx64\\x64' | Select-Object -First 1 -ExpandProperty FullName
$dest = Split-Path $Exe

function Get-Imports([string] $file) {
    & $dumpbin /dependents $file | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '^\S+\.dll$' }
}

$seen = @{}
$queue = [System.Collections.Generic.Queue[string]]::new()
$queue.Enqueue($Exe)
while ($queue.Count) {
    foreach ($dll in Get-Imports $queue.Dequeue()) {
        $key = $dll.ToLower()
        if ($seen[$key]) { continue }
        $seen[$key] = $true
        $src = Join-Path $OcctBin $dll
        if (Test-Path $src) {
            Copy-Item $src $dest -Force
            $queue.Enqueue($src)
        }
    }
}

# App-local VC++ runtime so StepMesher works without the redistributable installed.
$redist = Get-ChildItem "$vs\VC\Redist\MSVC" -Recurse -Directory -Filter 'Microsoft.VC*.CRT' |
    Where-Object FullName -match '\\x64\\' | Select-Object -First 1
foreach ($dll in 'msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140_1.dll') {
    $src = Join-Path $redist.FullName $dll
    if ($seen[$dll] -and (Test-Path $src)) { Copy-Item $src $dest -Force }
}
$copied = Get-ChildItem $dest -Filter *.dll | Where-Object Name -ne 'ModelPreview.dll'
"{0} DLLs, {1:N1} MB" -f $copied.Count, (($copied | Measure-Object Length -Sum).Sum / 1MB)
