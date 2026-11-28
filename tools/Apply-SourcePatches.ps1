[CmdletBinding()]
param([Parameter(Mandatory)][string]$Directory,[Parameter(Mandatory)][string]$Manifest,[switch]$RecordPendingHashes)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$utf8=[Text.UTF8Encoding]::new($false)
function Digest([string]$text) {
 $sha=[Security.Cryptography.SHA256]::Create()
 try{([BitConverter]::ToString($sha.ComputeHash($utf8.GetBytes($text)))).Replace('-','')}finally{$sha.Dispose()}
}
$root=[IO.Path]::GetFullPath($Directory)
$spec=Get-Content -LiteralPath $Manifest -Raw | ConvertFrom-Json
if($spec.schemaVersion -ne 1){throw 'Unsupported patch manifest'}
$pending=@()
# A manifest entry whose patchedSha256 is "PENDING" has edits that were written
# without the private raw source. Its raw hash is still checked as usual; with
# -RecordPendingHashes the result hash is computed once and saved to the
# manifest. Without the switch, a pending entry stops the run.
$recorded=@()
foreach($file in $spec.files) {
 if($file.file -match '(^/|^[A-Za-z]:|\.\.)'){throw 'Invalid patch filename'}
 $path=[IO.Path]::GetFullPath((Join-Path $root $file.file))
 if(-not $path.StartsWith($root+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Patch escaped root'}
 $text=[IO.File]::ReadAllText($path).Replace("`r`n","`n")
 $hash=Digest $text
 if($hash -eq $file.patchedSha256){continue}
 if($hash -ne $file.rawSha256) {
  # A git checkout patched by an older manifest (for example the SDK under
  # out/dependencies): take the file back to its committed revision, and use
  # it only if that is exactly the expected raw source.
  $restored=$false
  if(Test-Path -LiteralPath (Join-Path $root '.git')) {
   & git -C $root checkout HEAD -- $file.file 2>$null
   if($LASTEXITCODE -eq 0) {
    $text=[IO.File]::ReadAllText($path).Replace("`r`n","`n")
    $hash=Digest $text
    $restored=($hash -eq $file.rawSha256)
   }
  }
  if(-not $restored){throw "Unexpected source revision: $($file.file). No files were changed."}
  Write-Host "Restored the committed $($file.file) before patching it again."
 }
 $lines=[Collections.Generic.List[string]]::new()
 $lines.AddRange([string[]]$text.Split([char]10))
 foreach($edit in ($file.edits | Sort-Object index -Descending)) {
  if($edit.index -lt 0 -or $edit.remove -lt 0 -or $edit.index+$edit.remove -gt $lines.Count){throw 'Invalid patch range'}
  $lines.RemoveRange($edit.index,$edit.remove)
  $lines.InsertRange($edit.index,[string[]]$edit.insert)
 }
 $result=$lines -join "`n"
 if($file.patchedSha256 -eq 'PENDING') {
  if(-not $RecordPendingHashes){throw "Patched hash not yet recorded: $($file.file). Run tools/Regenerate.ps1 -RecordPendingHashes once, then commit patches/generated.json. No files were changed."}
  $file.patchedSha256=Digest $result
  $recorded+=$file.file
 }
 if((Digest $result) -ne $file.patchedSha256){throw "Patched hash mismatch: $($file.file). No files were changed."}
 $pending+=@{path=$path;text=$result}
}
# Validate every file before writing any, so mismatched regeneration cannot
# silently replace only part of the working title/dependency.
foreach($file in $pending){[IO.File]::WriteAllText($file.path,$file.text,$utf8)}
if($recorded.Count) {
 # Rewrite only the PENDING placeholders, leaving the rest of the manifest byte-identical.
 $manifestText=[IO.File]::ReadAllText($Manifest)
 foreach($file in $spec.files | Where-Object { $recorded -contains $_.file }) {
  $pattern='("file":\s*"'+[regex]::Escape($file.file)+'",\s*"rawSha256":\s*"[0-9A-F]{64}",\s*"patchedSha256":\s*)"PENDING"'
  $updated=[regex]::Replace($manifestText,$pattern,('${1}"'+$file.patchedSha256+'"'))
  if($updated -eq $manifestText){throw "Could not record the patched hash for $($file.file)."}
  $manifestText=$updated
 }
 [IO.File]::WriteAllText($Manifest,$manifestText,$utf8)
 Write-Host "Recorded patched hashes in $(Split-Path $Manifest -Leaf): $($recorded -join ', '). Commit this file."
}
Write-Host "Verified $($spec.files.Count) files; applied $($pending.Count) deterministic patches."
