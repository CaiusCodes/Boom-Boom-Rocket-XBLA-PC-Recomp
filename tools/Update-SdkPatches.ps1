[CmdletBinding()]
param(
 # A patched copy of the SDK whose changes should become patches/sdk.json.
 [Parameter(Mandatory)][string]$SdkDirectory,
 # The pinned SDK checkout: a git repository at the manifest's sdkCommit. Its
 # committed files are the raw sources the manifest patches.
 [string]$PinnedSdk = (Join-Path (Split-Path $PSScriptRoot -Parent) 'out/dependencies/rexglue-sdk'),
 # Extra SDK files to add to the manifest (paths relative to the SDK root).
 [string[]]$AddFiles = @(),
 [string]$Manifest = (Join-Path (Split-Path $PSScriptRoot -Parent) 'patches/sdk.json')
)
# Rewrites patches/sdk.json from a patched SDK copy: for every file the
# manifest lists (plus -AddFiles), the edits become the line diff between the
# pinned commit's version and the copy's version. Every record is checked by
# applying it back to the raw text before the manifest is written, and files
# keep their order in the manifest so a review diff stays small.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$utf8 = [Text.UTF8Encoding]::new($false)
function Digest([string]$text) {
 $sha = [Security.Cryptography.SHA256]::Create()
 try { ([BitConverter]::ToString($sha.ComputeHash($utf8.GetBytes($text)))).Replace('-', '') } finally { $sha.Dispose() }
}
$spec = Get-Content -LiteralPath $Manifest -Raw | ConvertFrom-Json
if ($spec.schemaVersion -ne 1) { throw 'Unsupported patch manifest' }
$pinned = (& git -C $PinnedSdk rev-parse HEAD).Trim()
if ($pinned -ne $spec.sdkCommit) { throw "Pinned SDK is at $pinned, the manifest wants $($spec.sdkCommit)." }
$copy = [IO.Path]::GetFullPath($SdkDirectory)
$files = @($spec.files | ForEach-Object { $_.file }) + @($AddFiles | Where-Object { $spec.files.file -notcontains $_ })
$work = Join-Path ([IO.Path]::GetTempPath()) ('bbr-sdk-patches-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
$records = @()
try {
 foreach ($file in $files) {
  if ($file -match '(^/|^[A-Za-z]:|\.\.)') { throw "Invalid patch filename: $file" }
  & git -C $PinnedSdk cat-file -e "HEAD:$file" 2>$null
  if ($LASTEXITCODE -ne 0) { throw "Not in the pinned SDK: $file (new SDK files are not supported)" }
  # Through a PowerShell pipeline git show would lose the final newline; take the blob as-is.
  $blob = Join-Path $work 'blob.txt'
  & cmd /c "git -C `"$PinnedSdk`" -c core.autocrlf=false show `"HEAD:$file`" > `"$blob`""
  $raw = [IO.File]::ReadAllText($blob).Replace("`r`n", "`n")
  $text = [IO.File]::ReadAllText((Join-Path $copy $file)).Replace("`r`n", "`n")
  if ($text -eq $raw) { Write-Host "Unchanged, dropped: $file"; continue }
  $old = $spec.files | Where-Object { $_.file -eq $file } | Select-Object -First 1
  if ($old -and $old.patchedSha256 -eq (Digest $text) -and $old.rawSha256 -eq (Digest $raw)) {
   # Already right: keep the record exactly as it was.
   $records += [ordered]@{ file = $file; rawSha256 = $old.rawSha256; patchedSha256 = $old.patchedSha256; edits = @($old.edits | ForEach-Object { [ordered]@{ index = $_.index; remove = $_.remove; insert = @($_.insert) } }) }
   continue
  }
  $rawPath = Join-Path $work 'raw.txt'; $newPath = Join-Path $work 'new.txt'
  [IO.File]::WriteAllText($rawPath, $raw, $utf8); [IO.File]::WriteAllText($newPath, $text, $utf8)
  $diff = @(& git -c core.autocrlf=false diff --no-index --no-color --unified=0 -- $rawPath $newPath)
  if ($LASTEXITCODE -gt 1) { throw 'SDK diff failed' }
  $ops = @(); $op = $null
  foreach ($line in $diff) {
   if ($line -match '^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@') {
    if ($op) { $ops += $op }
    $count = 1; if ($Matches.ContainsKey(2)) { $count = [int]$Matches[2] }
    $index = [int]$Matches[1]; if ($count -gt 0) { --$index }
    $op = [ordered]@{ index = $index; remove = $count; insert = @() }
   } elseif ($op -and $line.StartsWith('+') -and -not $line.StartsWith('+++')) { $op.insert += $line.Substring(1) }
  }
  if ($op) { $ops += $op }
  # Check: the edits must turn the raw text into exactly the copy's text.
  $lines = [Collections.Generic.List[string]]::new()
  $lines.AddRange([string[]]$raw.Split([char]10))
  foreach ($edit in ($ops | Sort-Object { $_.index } -Descending)) {
   $lines.RemoveRange($edit.index, $edit.remove)
   $lines.InsertRange($edit.index, [string[]]$edit.insert)
  }
  if (($lines -join "`n") -ne $text) { throw "Edits do not reproduce $file" }
  $records += [ordered]@{ file = $file; rawSha256 = (Digest $raw); patchedSha256 = (Digest $text); edits = $ops }
 }
} finally {
 Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
# Written by hand in the manifest's existing layout (2-space indent), the same
# on Windows PowerShell 5.1 and PowerShell 7.
function JStr([string]$s) {
 $b = [Text.StringBuilder]::new('"')
 foreach ($c in $s.ToCharArray()) {
  switch ([int]$c) {
   0x22 { [void]$b.Append('\"') } 0x5C { [void]$b.Append('\\') }
   0x0A { [void]$b.Append('\n') } 0x0D { [void]$b.Append('\r') } 0x09 { [void]$b.Append('\t') }
   0x08 { [void]$b.Append('\b') } 0x0C { [void]$b.Append('\f') }
   default { if ([int]$c -lt 0x20) { [void]$b.AppendFormat('\u{0:x4}', [int]$c) } else { [void]$b.Append($c) } }
  }
 }
 [void]$b.Append('"'); $b.ToString()
}
function JList([string[]]$items, [string]$pad) {
 if (-not $items -or $items.Count -eq 0) { return '[]' }
 "[`n" + (($items | ForEach-Object { "$pad  $_" }) -join ",`n") + "`n$pad]"
}
$fileText = foreach ($r in $records) {
 $edits = foreach ($e in $r.edits) {
  "{`n          `"index`": $($e.index),`n          `"remove`": $($e.remove),`n          `"insert`": " +
   (JList @($e.insert | ForEach-Object { JStr $_ }) '          ') + "`n        }"
 }
 "{`n      `"file`": $(JStr $r.file),`n      `"rawSha256`": $(JStr $r.rawSha256),`n      `"patchedSha256`": $(JStr $r.patchedSha256),`n      `"edits`": " +
  (JList @($edits) '      ') + "`n    }"
}
$json = "{`n  `"schemaVersion`": 1,`n  `"sdkCommit`": $(JStr $spec.sdkCommit),`n  `"files`": " + (JList @($fileText) '  ') + "`n}`n"
[IO.File]::WriteAllText($Manifest, $json, $utf8)
Write-Host "Wrote $($records.Count) SDK file records to $(Split-Path $Manifest -Leaf)."
