param(
  [Parameter(Mandatory)][string]$Tag,
  [Parameter(Mandatory)][string]$GameDir,
  [Parameter(Mandatory)][string]$OutDir,
  # Cases to run, in order; each runs once with the audit fixes off ("old") and once on ("new").
  [string[]]$Only = @(),
  [int]$Seconds = 45,
  [string]$KeyLatency = ''
)
# Gameplay A/B of the audit's frame-pacing fixes on one build: every case runs
# with the four switches off (the old behaviour) and on, back to back, so both
# see the same PC state. Needs the PC idle for the first run (Run-SongBench.ps1
# checks); later runs skip that check because the script's own keys reset the
# idle timer, and every run still stops at once if the mouse moves.
$ErrorActionPreference = 'Stop'
$old = @('gpu_wait_sleep = false', 'bbr_gpu_wait_sleep = false', 'ui_repaint_on_vblank_thread = false', 'vblank_precise_sleep = false', 'bbr_process_priority = "normal"')
$new = @('gpu_wait_sleep = true', 'bbr_gpu_wait_sleep = true', 'ui_repaint_on_vblank_thread = true', 'vblank_precise_sleep = true', 'bbr_process_priority = "above_normal"')
$cases = [ordered]@{
  'display-fps' = @{ FrameRate = -1; VSync = $true; ShowFps = $true }
  '60'          = @{ FrameRate = 60; VSync = $true; ShowFps = $false }
  # Timer-paced cases (vsync off) do not depend on the display.
  '60-novsync'  = @{ FrameRate = 60; VSync = $false; ShowFps = $false }
  '100-novsync' = @{ FrameRate = 100; VSync = $false; ShowFps = $true }
  '120-novsync' = @{ FrameRate = 120; VSync = $false; ShowFps = $true }
  '144-novsync' = @{ FrameRate = 144; VSync = $false; ShowFps = $false }
  '240-novsync' = @{ FrameRate = 240; VSync = $false; ShowFps = $false }
  # Your own setup: 1440p preset (a 2560x1440 window), Show FPS, Display.
  'display-1440' = @{ FrameRate = -1; VSync = $true; ShowFps = $true; Extra = @('video_mode_width = 2560', 'video_mode_height = 1440') }
  'display-fullscreen' = @{ FrameRate = -1; VSync = $true; ShowFps = $true; Extra = @('fullscreen = true') }
  'classic-display' = @{ FrameRate = -1; VSync = $true; ShowFps = $true; Renderer = 'classic' }
  'classic-60' = @{ FrameRate = 60; VSync = $true; ShowFps = $false; Renderer = 'classic' }
}
# A run straight after an earlier run of this script may skip the idle check
# (that run's keys reset the idle timer) only if the mouse is exactly where it
# was when that run ended, at most 5 minutes ago.
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class AbCursor {
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
  public static string Where() { POINT p; GetCursorPos(out p); return p.X + "," + p.Y; }
}
'@ -ErrorAction SilentlyContinue
$presence = Join-Path $OutDir 'last-run.txt'
$first = $true
if (Test-Path $presence) {
  $last = (Get-Content $presence -Raw).Trim().Split(' ')
  if ($last.Count -eq 2 -and $last[1] -eq [AbCursor]::Where() -and
      ((Get-Date) - [datetime]::FromFileTimeUtc([long]$last[0]).ToLocalTime()).TotalMinutes -lt 5) { $first = $false }
}
foreach ($name in $cases.Keys) {
  if ($Only.Count -and $Only -notcontains $name) { continue }
  foreach ($variant in 'old', 'new') {
    $c = $cases[$name]
    $run = @{ Name = "$Tag-$name-$variant"; GameDir = $GameDir; OutDir = $OutDir; Seconds = $Seconds
      FrameRate = $c.FrameRate; VSync = $c.VSync; ShowFps = $c.ShowFps
      ExtraToml = @($(if ($variant -eq 'old') { $old } else { $new })) + @($c.Extra | Where-Object { $_ }) }
    if ($c.Renderer) { $run.Renderer = $c.Renderer }
    if ($KeyLatency) { $run.KeyLatency = $KeyLatency }
    if (-not $first) { $run.SkipIdleCheck = $true }
    & (Join-Path $PSScriptRoot 'Run-SongBench.ps1') @run
    $code = $LASTEXITCODE
    if ($code -eq 2 -or $code -eq 3) { "stopped ($code): PC in use"; Remove-Item $presence -ErrorAction SilentlyContinue; exit $code }
    $first = $false
    "$((Get-Date).ToFileTimeUtc()) $([AbCursor]::Where())" | Set-Content $presence
  }
}
