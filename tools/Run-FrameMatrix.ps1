param(
  # Prefix for the result names, e.g. "base" or "fix1".
  [Parameter(Mandatory)][string]$Tag,
  [Parameter(Mandatory)][string]$GameDir,
  [Parameter(Mandatory)][string]$OutDir,
  # Which cases to run: names from the table below (default: all).
  [string[]]$Only = @(),
  [int]$Warmup = 25,
  [int]$Seconds = 30
)
# Runs Run-FrameBench.ps1 over a fixed set of renderer / frame rate / vsync
# cases so before and after builds are measured the same way, and prints one
# summary line per case. Results: <OutDir>\<Tag>-<case>.json/.csv/.log.
$ErrorActionPreference = 'Stop'
$cases = [ordered]@{
  'native-60'          = @{ Renderer = 'native'; FrameRate = 60;  VSync = $true }
  'native-90'          = @{ Renderer = 'native'; FrameRate = 90;  VSync = $true }
  'native-display'     = @{ Renderer = 'native'; FrameRate = -1;  VSync = $true }
  'native-120'         = @{ Renderer = 'native'; FrameRate = 120; VSync = $true }
  'native-144'         = @{ Renderer = 'native'; FrameRate = 144; VSync = $true }
  'native-unlimited'   = @{ Renderer = 'native'; FrameRate = 0;   VSync = $true }
  'native-120-novsync' = @{ Renderer = 'native'; FrameRate = 120; VSync = $false }
  'native-144-novsync' = @{ Renderer = 'native'; FrameRate = 144; VSync = $false }
  'native-165-novsync' = @{ Renderer = 'native'; FrameRate = 165; VSync = $false }
  'native-180-novsync' = @{ Renderer = 'native'; FrameRate = 180; VSync = $false }
  'native-240-novsync' = @{ Renderer = 'native'; FrameRate = 240; VSync = $false }
  'native-unl-novsync' = @{ Renderer = 'native'; FrameRate = 0;   VSync = $false }
  'native-60-fps'      = @{ Renderer = 'native'; FrameRate = 60;  VSync = $true; ShowFps = $true }
  'native-display-fps' = @{ Renderer = 'native'; FrameRate = -1;  VSync = $true; ShowFps = $true }
  'native-60-scale1'   = @{ Renderer = 'native'; FrameRate = 60;  VSync = $true; Scale = 1 }
  'classic-60'         = @{ Renderer = 'classic'; FrameRate = 60; VSync = $true }
  'classic-display'    = @{ Renderer = 'classic'; FrameRate = -1; VSync = $true }
  'classic-144-novsync'= @{ Renderer = 'classic'; FrameRate = 144; VSync = $false }
  'classic-unl-novsync'= @{ Renderer = 'classic'; FrameRate = 0;  VSync = $false }
}
$bench = Join-Path $PSScriptRoot 'Run-FrameBench.ps1'
foreach ($name in $cases.Keys) {
  if ($Only.Count -and $Only -notcontains $name) { continue }
  $c = $cases[$name]
  $args = @{ Name = "$Tag-$name"; GameDir = $GameDir; OutDir = $OutDir; Warmup = $Warmup; Seconds = $Seconds }
  foreach ($k in $c.Keys) { $args[$k] = $c[$k] }
  try { & $bench @args } catch { "${Tag}-${name}: FAILED: $_" }
}
