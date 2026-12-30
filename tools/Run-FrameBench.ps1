param(
  [Parameter(Mandatory)][string]$Name,
  # Portable game folder (the one holding resources\boom_boom_rocket.exe).
  [Parameter(Mandatory)][string]$GameDir,
  [Parameter(Mandatory)][string]$OutDir,
  [string]$Renderer = 'native',
  [double]$Scale = 3,
  [bool]$VSync = $true,
  # frame_rate_limit: 60, 90, 120, ... ; -1 display; 0 unlimited.
  [int]$FrameRate = 60,
  [bool]$ShowFps = $false,
  [int]$Width = 1280,
  [int]$Height = 720,
  [int]$Warmup = 25,
  [int]$Seconds = 60,
  # Extra toml settings, "key=value" (value as written in the toml).
  [string[]]$ExtraToml = @(),
  [hashtable]$Env = @{}
)
# Background benchmark of a portable Boom Boom Rocket copy: starts the game
# without activating its window and without input (title screen and attract
# mode), records a BBR_FRAME_TRACE, per-thread CPU time, GPU load and memory,
# then closes only the process it started.
$ErrorActionPreference = 'Stop'
$res = Join-Path $GameDir 'resources'
New-Item -ItemType Directory -Force $OutDir | Out-Null
$trace = Join-Path $OutDir "$Name.csv"
Remove-Item $trace -ErrorAction SilentlyContinue

Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class Bench {
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
}
'@ -ErrorAction SilentlyContinue

$toml = Join-Path $res 'boom_boom_rocket.toml'
$set = [ordered]@{ fullscreen = 'false'; video_mode_width = "$Width"; video_mode_height = "$Height";
  bbr_aspect_ratio = '"16:9"'; vsync = $(if ($VSync) { 'true' } else { 'false' });
  show_fps = $(if ($ShowFps) { 'true' } else { 'false' }); bbr_render_scale = "$Scale";
  resolution_scale = "$([Math]::Max(1, [int]$Scale))"; bbr_renderer = "`"$Renderer`""; bbr_renderer_reset = "1"; frame_rate_limit = "$FrameRate" }
foreach ($e in $ExtraToml) { $kv = $e.Split('=', 2); $set[$kv[0].Trim()] = $kv[1].Trim() }
$lines = [Collections.Generic.List[string]](Get-Content $toml)
foreach ($k in $set.Keys) {
  $i = -1; for ($j = 0; $j -lt $lines.Count; $j++) { if ($lines[$j] -match "^\s*$k\s*=") { $i = $j } }
  $line = "$k = $($set[$k])"
  if ($i -ge 0) { $lines[$i] = $line } else { $lines.Add($line) }
}
[IO.File]::WriteAllLines($toml, $lines, [Text.UTF8Encoding]::new($false))

$logsBefore = @(Get-ChildItem (Join-Path $res 'logs') -Filter *.log -ErrorAction SilentlyContinue | ForEach-Object FullName)
$psi = New-Object Diagnostics.ProcessStartInfo (Join-Path $res 'boom_boom_rocket.exe')
$psi.WorkingDirectory = $res
$psi.UseShellExecute = $false
$psi.EnvironmentVariables['SDL_WINDOW_ACTIVATE_WHEN_SHOWN'] = '0'
$psi.EnvironmentVariables['SDL_WINDOW_ACTIVATE_WHEN_RAISED'] = '0'
$psi.EnvironmentVariables['BBR_FRAME_TRACE'] = $trace
foreach ($k in $Env.Keys) { $psi.EnvironmentVariables[$k] = [string]$Env[$k] }
$p = [Diagnostics.Process]::Start($psi)
$t0 = Get-Date
$result = [ordered]@{ name = $Name; renderer = $Renderer; scale = $Scale; vsync = $VSync; frame_rate = $FrameRate;
  show_fps = $ShowFps; width = $Width; height = $Height; warmup = $Warmup; seconds = $Seconds; extra = ($ExtraToml -join ' ') }

function Get-ThreadTimes([Diagnostics.Process]$proc) {
  $proc.Refresh(); $h = @{}
  foreach ($t in $proc.Threads) { try { $h[[int]$t.Id] = $t.TotalProcessorTime.TotalSeconds } catch {} }
  $h
}
try {
  while (((Get-Date) - $t0).TotalSeconds -lt $Warmup) { if ($p.HasExited) { throw "game exited during warmup ($($p.ExitCode))" }; Start-Sleep -Milliseconds 250 }
  $before = Get-ThreadTimes $p
  $cpu0 = $p.TotalProcessorTime.TotalSeconds
  $w0 = Get-Date
  $gpu = @(); $ded = @()
  while (((Get-Date) - $w0).TotalSeconds -lt $Seconds) {
    if ($p.HasExited) { throw "game exited during the run ($($p.ExitCode))" }
    try {
      $s = (Get-Counter "\GPU Engine(pid_$($p.Id)*engtype_3D)\Utilization Percentage" -ErrorAction Stop).CounterSamples | Measure-Object CookedValue -Sum
      $gpu += $s.Sum
      $m = (Get-Counter "\GPU Process Memory(pid_$($p.Id)*)\Dedicated Usage" -ErrorAction Stop).CounterSamples | Measure-Object CookedValue -Sum
      $ded += $m.Sum
    } catch { Start-Sleep -Milliseconds 1000 }
  }
  $elapsed = ((Get-Date) - $w0).TotalSeconds
  $after = Get-ThreadTimes $p
  $p.Refresh()
  $result.cpu_cores_used = [math]::Round(($p.TotalProcessorTime.TotalSeconds - $cpu0) / $elapsed, 3)
  $result.gpu_3d_percent = if ($gpu.Count) { [math]::Round(($gpu | Measure-Object -Average).Average, 1) } else { $null }
  $result.vram_mb = if ($ded.Count) { [math]::Round(($ded | Measure-Object -Maximum).Maximum / 1MB, 0) } else { $null }
  $result.working_set_mb = [math]::Round($p.WorkingSet64 / 1MB, 0)
  $result.private_mb = [math]::Round($p.PrivateMemorySize64 / 1MB, 0)
  $threads = @()
  foreach ($id in $after.Keys) {
    $b = if ($before.ContainsKey($id)) { $before[$id] } else { 0 }
    $load = ($after[$id] - $b) / $elapsed
    if ($load -gt 0.02) { $threads += [pscustomobject]@{ id = $id; load = [math]::Round($load, 3) } }
  }
  $result.threads = $threads | Sort-Object load -Descending
} finally {
  if (-not $p.HasExited) {
    $p.Refresh()
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { [void][Bench]::PostMessage($p.MainWindowHandle, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
    if (-not $p.WaitForExit(15000)) { $p.Kill(); $p.WaitForExit() }
  }
}
Start-Sleep -Milliseconds 500
$newLog = Get-ChildItem (Join-Path $res 'logs') -Filter *.log | Where-Object { $logsBefore -notcontains $_.FullName } | Sort-Object LastWriteTime | Select-Object -Last 1
if ($newLog) {
  Copy-Item $newLog.FullName (Join-Path $OutDir "$Name.log") -Force
  # Name the busy threads from the log's "XThread::Execute ... 'Name' ... native=HEX" lines.
  $names = @{}
  foreach ($l in Get-Content $newLog.FullName) {
    if ($l -match "XThread::Execute thid \d+ \(handle=[0-9A-F]+, '([^']+)', native=([0-9A-F]+)") { $names[[Convert]::ToInt32($Matches[2], 16)] = $Matches[1] }
    elseif ($l -match '\[t(\d+)\].*BBR: title screen reached') { if (-not $names.ContainsKey([int]$Matches[1])) { $names[[int]$Matches[1]] = 'guest main (title)' } }
  }
  foreach ($t in $result.threads) { $t | Add-Member name $(if ($names.ContainsKey($t.id)) { $names[$t.id] } else { '?' }) }
  $result.crash = [bool](Get-ChildItem (Join-Path $res 'logs') -Filter 'crash_*' -ErrorAction SilentlyContinue | Where-Object LastWriteTime -gt $t0)
}
$py = Join-Path $PSScriptRoot 'Analyze-FrameTrace.py'
$json = Join-Path $OutDir "$Name.json"
& python $py $trace --start $($Warmup - 1) --end $($Warmup - 1 + $Seconds) --json "$json.trace" | Out-Null
$result.trace = Get-Content "$json.trace" -Raw | ConvertFrom-Json
Remove-Item "$json.trace"
$result | ConvertTo-Json -Depth 6 | Set-Content $json -Encoding utf8
$g = $result.trace.game; $c = $result.trace.command_processor; $pr = $result.trace.present
"{0}: game {1:N1} fps (1% {2:N1}, 0.1% {3:N1}, p99 {4:N2} ms, spikes/min {5:N1}); guest busy {6:N2} ms; CP busy {7:N2} ms; presents {8:N1}/s; GPU {9}%; CPU {10} cores; VRAM {11} MB; WS {12} MB" -f `
  $Name, $g.avg_fps, $g.low_1pct_fps, $g.low_0_1pct_fps, $g.frame_ms_p99, $g.spikes_per_minute, $g.guest_busy_ms_avg, $c.busy_ms_avg, $pr.avg_per_s, `
  $result.gpu_3d_percent, $result.cpu_cores_used, $result.vram_mb, $result.working_set_mb
"  threads: " + (($result.threads | Select-Object -First 6 | ForEach-Object { "$($_.name)=$($_.load)" }) -join ', ')
