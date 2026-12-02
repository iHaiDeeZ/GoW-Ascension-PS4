# Builds and runs gpu_light_d3d12.c on this Windows PC (Visual Studio's clang-cl and the Windows SDK): the GPU lighting's
# compute shader on D3D12 (the default adapter, then WARP) against its C reference; then (v00.36) the second shader
# (GOWA_EDGE_GPU_BIN: the binormal made on the GPU) the same way. The headers come from the tree this script is in
# (host/spu for edge_gowa\gpu_light_ref.h, ps3kit\libs\video for rsx_edge_light_hlsl.h and rsx_edge_light_bin_hlsl.h);
# -Inc adds a folder searched first.
#   powershell -ExecutionPolicy Bypass -File run_gpu_light_d3d12.ps1 [-Segments 600] [-Inc <folder>]
param([string]$Inc = "", [int]$Segments = 600)
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$spu = (Resolve-Path (Join-Path $here "..\..")).ProviderPath
$video = (Resolve-Path (Join-Path $here "..\..\..\..\..\ps3kit\libs\video")).ProviderPath
$out = Join-Path $env:TEMP "gowa-egpu-d3d12"
New-Item -ItemType Directory -Force $out | Out-Null
$vcvars = Get-ChildItem "$env:ProgramFiles\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvars64.bat" |
          Sort-Object FullName -Descending | Select-Object -First 1
if (-not $vcvars) { throw "no Visual Studio (vcvars64.bat)" }
$incs = @()
if ($Inc) { $incs += "/I`"$Inc`"" }
$incs += "/I`"$spu`"", "/I`"$video`""
$cmd = "`"$($vcvars.FullName)`" >nul 2>nul && clang-cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS $($incs -join ' ') `"$here\gpu_light_d3d12.c`" /Fe`"$out\gpu_light_d3d12.exe`" /Fo`"$out\\`" d3d12.lib dxgi.lib d3dcompiler.lib dxguid.lib"
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { throw "build failed" }
$fail = 0
foreach ($mode in @(@(), @("bin"))) {
    & "$out\gpu_light_d3d12.exe" @mode $Segments
    if ($LASTEXITCODE -ne 0) { $fail = 1 }
    & "$out\gpu_light_d3d12.exe" warp @mode $Segments
    if ($LASTEXITCODE -ne 0) { $fail = 1 }
}
exit $fail
