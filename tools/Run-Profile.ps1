param(
  [Parameter(Mandatory)][string]$Name,
  # Portable game folder whose resources\ holds the exe, DLLs and their PDBs.
  [Parameter(Mandatory)][string]$GameDir,
  [Parameter(Mandatory)][string]$OutDir,
  [string]$Sampler = (Join-Path $PSScriptRoot '..\out\audit\sampler.exe'),
  [string]$Renderer = 'native',
  [double]$Scale = 3,
  [bool]$VSync = $true,
  [int]$FrameRate = 60,
  [bool]$ShowFps = $false,
  [int]$Warmup = 25,
  [int]$Seconds = 20,
  [int]$Hz = 500,
  [string[]]$ExtraToml = @()
)
# Background sampling profile of a portable Boom Boom Rocket copy (title screen
# and attract mode, no input): sets the toml like Run-FrameBench.ps1, starts the
# game without activating it, samples every thread's stack with
# tools/sampler (sampler.cpp) and closes only the process it started.
$ErrorActionPreference = 'Stop'
$res = Join-Path $GameDir 'resources'
New-Item -ItemType Directory -Force $OutDir | Out-Null
$toml = Join-Path $res 'boom_boom_rocket.toml'
$set = [ordered]@{ fullscreen = 'false'; video_mode_width = '1280'; video_mode_height = '720';
  vsync = $(if ($VSync) { 'true' } else { 'false' }); show_fps = $(if ($ShowFps) { 'true' } else { 'false' });
  bbr_render_scale = "$Scale"; resolution_scale = "$([Math]::Max(1, [int]$Scale))"; bbr_renderer = "`"$Renderer`""; bbr_renderer_reset = "1"; frame_rate_limit = "$FrameRate" }
foreach ($e in $ExtraToml) { $kv = $e.Split('=', 2); $set[$kv[0].Trim()] = $kv[1].Trim() }
$lines = [Collections.Generic.List[string]](Get-Content $toml)
foreach ($k in $set.Keys) {
  $i = -1; for ($j = 0; $j -lt $lines.Count; $j++) { if ($lines[$j] -match "^\s*$k\s*=") { $i = $j } }
  $line = "$k = $($set[$k])"
  if ($i -ge 0) { $lines[$i] = $line } else { $lines.Add($line) }
}
[IO.File]::WriteAllLines($toml, $lines, [Text.UTF8Encoding]::new($false))
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class ProfWin { [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l); }
'@ -ErrorAction SilentlyContinue
$psi = New-Object Diagnostics.ProcessStartInfo (Join-Path $res 'boom_boom_rocket.exe')
$psi.WorkingDirectory = $res
$psi.UseShellExecute = $false
$psi.EnvironmentVariables['SDL_WINDOW_ACTIVATE_WHEN_SHOWN'] = '0'
$psi.EnvironmentVariables['SDL_WINDOW_ACTIVATE_WHEN_RAISED'] = '0'
$psi.EnvironmentVariables['_NT_SYMBOL_PATH'] = $res
$p = [Diagnostics.Process]::Start($psi)
try {
  Start-Sleep -Seconds $Warmup
  if ($p.HasExited) { throw "game exited ($($p.ExitCode))" }
  $out = Join-Path $OutDir "$Name.txt"
  $env:_NT_SYMBOL_PATH = $res
  & $Sampler $p.Id $Seconds $Hz $out
  "profile: $out"
} finally {
  if (-not $p.HasExited) {
    $p.Refresh()
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { [void][ProfWin]::PostMessage($p.MainWindowHandle, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
    if (-not $p.WaitForExit(15000)) { $p.Kill(); $p.WaitForExit() }
  }
}
