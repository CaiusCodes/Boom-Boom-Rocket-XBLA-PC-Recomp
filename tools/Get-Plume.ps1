# Fetches Plume (the renderer library the experimental native renderer uses)
# at a pinned commit and applies BBR's patch (share the SDK's D3D12 device and
# queue). Only needed when building with -DBBR_NATIVE_RENDERER=ON.
[CmdletBinding()]
param([string]$Destination)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
if(-not $Destination){$Destination=Join-Path $root 'out/dependencies/plume'}
$Destination=[IO.Path]::GetFullPath($Destination)
$pin='7b112a685a30fab8534a4d249995514cd9143dab'
function GitRun([string[]]$Arguments){ & git @Arguments;if($LASTEXITCODE -ne 0){throw "Git failed: $($Arguments[0])"} }
if(-not (Test-Path -LiteralPath (Join-Path $Destination '.git'))) {
 if(Test-Path -LiteralPath $Destination){throw 'Choose a new empty Plume destination; existing files are never replaced.'}
 GitRun @('clone','--no-checkout','https://github.com/renderbag/plume.git',$Destination)
 GitRun @('-C',$Destination,'checkout','--detach',$pin)
 # Only D3D12MemoryAllocator is used on Windows.
 GitRun @('-C',$Destination,'submodule','update','--init','--','contrib/D3D12MemoryAllocator')
}
$head=& git -C $Destination rev-parse HEAD
if($head -ne $pin){throw 'Plume checkout does not match the pinned commit.'}
$patch=Join-Path $root 'patches/plume/0001-share-d3d12-device.patch'
# Windows PowerShell 5.1 turns native stderr into a terminating error under Stop.
$ErrorActionPreference='Continue'
& git -C $Destination apply --check --reverse $patch 2>$null
$reverseCheck=$LASTEXITCODE
$ErrorActionPreference='Stop'
if($reverseCheck -ne 0){GitRun @('-C',$Destination,'apply',$patch)}
Write-Host "Pinned Plume ready: $Destination"
