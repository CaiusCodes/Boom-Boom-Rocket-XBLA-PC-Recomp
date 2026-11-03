[CmdletBinding()]
param([int]$Jobs=6)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$sdk=Join-Path $root 'out/dependencies/rexglue-sdk'
$build=Join-Path $root 'out/sdk-build'
$install=Join-Path $root 'out/sdk-install'

# Get-Sdk pins upstream v0.9.0 and applies patches/sdk.json. The patch uses
# libmspack's real sources, so core.symlinks=false leaves no compiled stubs.
& (Join-Path $PSScriptRoot 'Get-Sdk.ps1') -Destination $sdk
& (Join-Path $PSScriptRoot 'Build-Sdk.ps1') -SdkDirectory $sdk -BuildDirectory $build -InstallDirectory $install -Jobs $Jobs
Write-Host "BBR SDK ready: $install"
