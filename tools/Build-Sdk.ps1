# -March must match BBR_X86_MARCH in CMakeLists.txt (x86-64-v2: SSE4.2 + POPCNT,
# no AVX). Every SDK object, DLLs and static libraries, is built at this level;
# the level is recorded in share/rexglue/bbr-x86-march.txt for CMakeLists.txt.
[CmdletBinding()]
param([string]$SdkDirectory,[string]$BuildDirectory,[string]$InstallDirectory,[int]$Jobs=6,[string]$March='x86-64-v2')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
if(-not $SdkDirectory){$SdkDirectory=Join-Path $root 'out/dependencies/rexglue-sdk'}
if(-not $BuildDirectory){$BuildDirectory=Join-Path $root 'out/sdk-build'}
if(-not $InstallDirectory){$InstallDirectory=Join-Path $root 'out/sdk-install'}
$SdkDirectory=[IO.Path]::GetFullPath($SdkDirectory)
$BuildDirectory=[IO.Path]::GetFullPath($BuildDirectory)
$InstallDirectory=[IO.Path]::GetFullPath($InstallDirectory)
& (Join-Path $PSScriptRoot 'Apply-SourcePatches.ps1') -Directory $SdkDirectory -Manifest (Join-Path $root 'patches/sdk.json')
$sourceMap=$SdkDirectory.Replace('\','/')
$buildMap=$BuildDirectory.Replace('\','/')
# Company, product and version details for rexruntime.dll and rexgpu-xenos.dll.
$versionInfo=(Join-Path $root 'cmake/version_info.cmake').Replace('\','/')
$flags="-march=$March -ffile-prefix-map=$sourceMap/=rexglue-sdk/ -ffile-prefix-map=$buildMap/=sdk-build/"
& cmake -S $SdkDirectory -B $BuildDirectory -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags" "-DCMAKE_INSTALL_PREFIX=$InstallDirectory" -DREXGLUE_USE_D3D12=ON -DREXGLUE_USE_VULKAN=ON -DREXGLUE_BUILD_TESTS=OFF "-DCMAKE_PROJECT_ReXGlue_INCLUDE=$versionInfo"
if($LASTEXITCODE -ne 0){throw 'SDK configure failed'}
& cmake --build $BuildDirectory --parallel $Jobs
if($LASTEXITCODE -ne 0){throw 'SDK build failed'}
& cmake --install $BuildDirectory
if($LASTEXITCODE -ne 0){throw 'SDK install failed'}
$marker=Join-Path $InstallDirectory 'share/rexglue/bbr-x86-march.txt'
New-Item -ItemType Directory -Force -Path (Split-Path $marker -Parent) | Out-Null
[IO.File]::WriteAllText($marker,"$March`n")
Write-Host "SDK installed: $InstallDirectory"
