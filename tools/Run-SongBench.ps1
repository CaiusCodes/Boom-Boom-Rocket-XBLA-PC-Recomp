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
  # Keys to reach a song: "key:seconds-to-wait-after". The default picks the
  # first song (Smooth Operetta) on Easy from a fresh profile's title screen.
  [string[]]$Steps = @('Return:3', 'Return:3', 'Return:3', 'Return:3', 'Return:6'),
  [int]$TitleWait = 25,
  # Seconds of play measured (no input; the song plays on and notes are missed).
  [int]$Seconds = 45,
  [string[]]$ExtraToml = @(),
  [hashtable]$Env = @{},
  # Only straight after another run of this script (whose keys reset the idle timer).
  [switch]$SkipIdleCheck,
  # Path of keylat.exe: also press W (the Up button) every 180-420 ms during the
  # measured play, for Analyze-KeyLatency.py.
  [string]$KeyLatency = ''
)
# Gameplay benchmark of a portable Boom Boom Rocket copy: like Run-FrameBench.ps1
# (frame trace, per-thread CPU, GPU load, memory) but it brings the game to the
# front and presses keys to start a song. It only runs while the PC is
# unattended (no input for 10 minutes) and stops at once if the mouse moves or
# the game loses focus. Always closes the game it started.
$ErrorActionPreference = 'Stop'
$res = Join-Path $GameDir 'resources'
New-Item -ItemType Directory -Force $OutDir | Out-Null
$trace = Join-Path $OutDir "$Name.csv"
Remove-Item $trace -ErrorAction SilentlyContinue

Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class SongBench {
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
  [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] static extern uint MapVirtualKey(uint code, uint type);
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  [StructLayout(LayoutKind.Sequential)] struct LII { public uint cbSize; public uint dwTime; }
  [DllImport("user32.dll")] static extern bool GetLastInputInfo(ref LII p);
  public static uint IdleMs() { var l = new LII(); l.cbSize = 8; GetLastInputInfo(ref l); return (uint)Environment.TickCount - l.dwTime; }
  public static void Key(byte vk, bool extended) {
    byte scan = (byte)MapVirtualKey(vk, 0);
    uint ext = extended ? 1u : 0u;
    keybd_event(vk, scan, ext, UIntPtr.Zero);
    System.Threading.Thread.Sleep(80);
    keybd_event(vk, scan, ext | 2u, UIntPtr.Zero);
  }
}
'@ -ErrorAction SilentlyContinue
$vk = @{ Return = 0x0D; Space = 0x20; Escape = 0x1B; Left = 0x25; Up = 0x26; Right = 0x27; Down = 0x28 }
$extended = @{ Left = $true; Up = $true; Right = $true; Down = $true }

$idleMin = [SongBench]::IdleMs() / 60000
if (-not $SkipIdleCheck -and $idleMin -lt 10) { "PC not idle ($([int]$idleMin) min): not starting"; exit 2 }

$toml = Join-Path $res 'boom_boom_rocket.toml'
$set = [ordered]@{ fullscreen = 'false'; video_mode_width = '1280'; video_mode_height = '720';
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
$psi.EnvironmentVariables['BBR_FRAME_TRACE'] = $trace
foreach ($k in $Env.Keys) { $psi.EnvironmentVariables[$k] = [string]$Env[$k] }
$p = [Diagnostics.Process]::Start($psi)
$t0 = Get-Date
$result = [ordered]@{ name = $Name; renderer = $Renderer; scale = $Scale; vsync = $VSync; frame_rate = $FrameRate;
  show_fps = $ShowFps; seconds = $Seconds; extra = ($ExtraToml -join ' ') }
$stopped = $false
function Get-ThreadTimes([Diagnostics.Process]$proc) {
  $proc.Refresh(); $h = @{}
  foreach ($t in $proc.Threads) { try { $h[[int]$t.Id] = $t.TotalProcessorTime.TotalSeconds } catch {} }
  $h
}
try {
  while (((Get-Date) - $t0).TotalSeconds -lt $TitleWait) { if ($p.HasExited) { throw "game exited ($($p.ExitCode))" }; Start-Sleep -Milliseconds 250 }
  $p.Refresh(); $hwnd = $p.MainWindowHandle
  if ($hwnd -eq [IntPtr]::Zero) { throw 'no game window' }
  [void][SongBench]::SetForegroundWindow($hwnd)
  Start-Sleep -Milliseconds 700
  $cursor = New-Object SongBench+POINT; [void][SongBench]::GetCursorPos([ref]$cursor)
  foreach ($step in $Steps) {
    $parts = $step.Split(':'); $key = $parts[0]; $wait = [double]$parts[1]
    if ($p.HasExited) { throw 'game exited' }
    $now = New-Object SongBench+POINT; [void][SongBench]::GetCursorPos([ref]$now)
    if ($now.X -ne $cursor.X -or $now.Y -ne $cursor.Y) { $stopped = $true; throw 'mouse moved: user present, stopping' }
    if ([SongBench]::GetForegroundWindow() -ne $hwnd) { $stopped = $true; throw 'game lost focus: stopping' }
    if ($key -ne 'wait') { [SongBench]::Key([byte]$vk[$key], [bool]$extended[$key]) }
    Start-Sleep -Milliseconds ([int]($wait * 1000))
  }
  $result.play_start_s = ((Get-Date) - $t0).TotalSeconds
  $before = Get-ThreadTimes $p
  $cpu0 = $p.TotalProcessorTime.TotalSeconds
  $w0 = Get-Date
  $gpu = @(); $ded = @(); $mem = @()
  $kl = $null
  if ($KeyLatency) {
    $klOut = Join-Path $OutDir "$Name.keys.csv"
    $kl = Start-Process -FilePath $KeyLatency -ArgumentList @($p.Id, [int]($Seconds * 1000 / 330), "`"$klOut`"") -PassThru -WindowStyle Hidden
  }
  while (((Get-Date) - $w0).TotalSeconds -lt $Seconds) {
    if ($p.HasExited) { throw "game exited during the run ($($p.ExitCode))" }
    $now = New-Object SongBench+POINT; [void][SongBench]::GetCursorPos([ref]$now)
    if ($now.X -ne $cursor.X -or $now.Y -ne $cursor.Y) { $stopped = $true; throw 'mouse moved: user present, stopping' }
    try {
      $s = (Get-Counter "\GPU Engine(pid_$($p.Id)*engtype_3D)\Utilization Percentage" -ErrorAction Stop).CounterSamples | Measure-Object CookedValue -Sum
      $gpu += $s.Sum
      $m = (Get-Counter "\GPU Process Memory(pid_$($p.Id)*)\Dedicated Usage" -ErrorAction Stop).CounterSamples | Measure-Object CookedValue -Sum
      $ded += $m.Sum
    } catch { Start-Sleep -Milliseconds 1000 }
    $p.Refresh(); $mem += [pscustomobject]@{ t = ((Get-Date) - $w0).TotalSeconds; ws = $p.WorkingSet64; priv = $p.PrivateMemorySize64 }
  }
  $elapsed = ((Get-Date) - $w0).TotalSeconds
  if ($kl) {
    if (-not $kl.WaitForExit(20000)) { $kl.Kill() }
    if ($kl.ExitCode -eq 3) { $stopped = $true; throw 'keylat: user present, stopping' }
  }
  $after = Get-ThreadTimes $p
  $p.Refresh()
  $result.cpu_cores_used = [math]::Round(($p.TotalProcessorTime.TotalSeconds - $cpu0) / $elapsed, 3)
  $result.gpu_3d_percent = if ($gpu.Count) { [math]::Round(($gpu | Measure-Object -Average).Average, 1) } else { $null }
  $result.vram_mb = if ($ded.Count) { [math]::Round(($ded | Measure-Object -Maximum).Maximum / 1MB, 0) } else { $null }
  $result.working_set_mb = [math]::Round($p.WorkingSet64 / 1MB, 0)
  $result.private_mb = [math]::Round($p.PrivateMemorySize64 / 1MB, 0)
  if ($mem.Count -gt 4) {
    # Memory over the run: first and last 10% of samples, for leak checks.
    $k = [math]::Max(1, [int]($mem.Count / 10))
    $result.private_mb_start = [math]::Round(($mem[0..($k - 1)] | Measure-Object priv -Average).Average / 1MB, 1)
    $result.private_mb_end = [math]::Round(($mem[($mem.Count - $k)..($mem.Count - 1)] | Measure-Object priv -Average).Average / 1MB, 1)
    $result.working_set_mb_max = [math]::Round(($mem | Measure-Object ws -Maximum).Maximum / 1MB, 0)
  }
  $threads = @()
  foreach ($id in $after.Keys) {
    $b = if ($before.ContainsKey($id)) { $before[$id] } else { 0 }
    $load = ($after[$id] - $b) / $elapsed
    if ($load -gt 0.02) { $threads += [pscustomobject]@{ id = $id; load = [math]::Round($load, 3) } }
  }
  $result.threads = $threads | Sort-Object load -Descending
} catch {
  $result.error = "$_"
  "${Name}: $_"
} finally {
  if (-not $p.HasExited) {
    $p.Refresh()
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { [void][SongBench]::PostMessage($p.MainWindowHandle, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
    if (-not $p.WaitForExit(15000)) { $p.Kill(); $p.WaitForExit() }
  }
}
if ($stopped) { exit 3 }
Start-Sleep -Milliseconds 500
$newLog = Get-ChildItem (Join-Path $res 'logs') -Filter *.log | Where-Object { $logsBefore -notcontains $_.FullName } | Sort-Object LastWriteTime | Select-Object -Last 1
if ($newLog) {
  Copy-Item $newLog.FullName (Join-Path $OutDir "$Name.log") -Force
  $names = @{}
  foreach ($l in Get-Content $newLog.FullName) {
    if ($l -match "XThread::Execute thid \d+ \(handle=[0-9A-F]+, '([^']+)', native=([0-9A-F]+)") { $names[[Convert]::ToInt32($Matches[2], 16)] = $Matches[1] }
  }
  foreach ($t in $result.threads) { $t | Add-Member name $(if ($names.ContainsKey($t.id)) { $names[$t.id] } else { '?' }) }
  $result.crash = [bool](Get-ChildItem (Join-Path $res 'logs') -Filter 'crash_*' -ErrorAction SilentlyContinue | Where-Object LastWriteTime -gt $t0)
}
if ($result.play_start_s) {
  # Trace times count from the first guest swap, a few seconds after launch.
  $py = Join-Path $PSScriptRoot 'Analyze-FrameTrace.py'
  $json = Join-Path $OutDir "$Name.json"
  & python $py $trace --from-end $Seconds --json "$json.trace" | Out-Null
  $result.trace = Get-Content "$json.trace" -Raw | ConvertFrom-Json
  Remove-Item "$json.trace"
  & python (Join-Path $PSScriptRoot 'Analyze-SongClock.py') $trace --json "$json.clock" 2>$null | Out-Null
  if (Test-Path "$json.clock") { $result.song_clock = Get-Content "$json.clock" -Raw | ConvertFrom-Json; Remove-Item "$json.clock" }
  $keys = Join-Path $OutDir "$Name.keys.csv"
  if ($KeyLatency -and (Test-Path $keys)) {
    & python (Join-Path $PSScriptRoot 'Analyze-KeyLatency.py') $trace $keys --json "$json.keys" | Out-Null
    if (Test-Path "$json.keys") { $result.key_latency = Get-Content "$json.keys" -Raw | ConvertFrom-Json; Remove-Item "$json.keys" }
  }
  $result | ConvertTo-Json -Depth 6 | Set-Content $json -Encoding utf8
  $g = $result.trace.game; $c = $result.trace.command_processor; $pr = $result.trace.present
  "{0}: game {1:N1} fps (1% {2:N1}, 0.1% {3:N1}, p99 {4:N2} ms, spikes/min {5:N1}); guest busy {6:N2} ms; CP busy {7:N2} ms; presents {8:N1}/s; GPU {9}%; CPU {10} cores; VRAM {11} MB; WS {12} MB" -f `
    $Name, $g.avg_fps, $g.low_1pct_fps, $g.low_0_1pct_fps, $g.frame_ms_p99, $g.spikes_per_minute, $g.guest_busy_ms_avg, $c.busy_ms_avg, $pr.avg_per_s, `
    $result.gpu_3d_percent, $result.cpu_cores_used, $result.vram_mb, $result.working_set_mb
  if ($result.song_clock) { $sc = $result.song_clock; "  song clock: speed {0:N5}, drift {1:N2} -> {2:N2} ms, step error stdev {3:N3} ms (raw {4:N3}), max {5:N2} ms" -f $sc.speed, $sc.smoothed_minus_raw_ms_first_third, $sc.smoothed_minus_raw_ms_last_third, $sc.step_error_ms_stdev_smoothed, $sc.step_error_ms_stdev_raw, $sc.step_error_ms_max_smoothed }
  if ($result.key_latency) { $k = $result.key_latency; "  keys: {0} pressed; window {1:N2} ms, poll {2:N2} ms (p95 {3:N2}, stdev {4:N2}), shown {5:N2} ms" -f $k.presses, $k.window.avg_ms, $k.poll.avg_ms, $k.poll.p95_ms, $k.poll.stdev_ms, $k.shown.avg_ms }
  "  threads: " + (($result.threads | Select-Object -First 6 | ForEach-Object { "$($_.name)=$($_.load)" }) -join ', ')
}
