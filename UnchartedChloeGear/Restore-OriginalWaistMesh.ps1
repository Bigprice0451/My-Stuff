param([Parameter(Mandatory)][string]$CurrentPak,
      [Parameter(Mandatory)][string]$OriginalPak,
      [Parameter(Mandatory)][string]$BackupDirectory)
$ErrorActionPreference = 'Stop'
if (Get-Process -Name tll,tll-l,u4,u4-l -ErrorAction SilentlyContinue) { throw 'Close the game first.' }
$originalHash = '38FAB45158B9210988771EC81FB7491B0714F6B8D4DEFD3D583F6636308B01D6'
$patchedHash = '39C538B186065D3901D77B61FA8C533E7A91FA3066F23DFD8A724E9EC4C59F0A'
$target = (Resolve-Path -LiteralPath $CurrentPak).Path
$source = (Resolve-Path -LiteralPath $OriginalPak).Path
if ([IO.Path]::GetFileName($target) -ne 'chloe.pak' -or $target -eq $source) { throw 'Select the installed Chloe PAK and its separate original.' }
if ((Get-FileHash -LiteralPath $source).Hash -ne $originalHash) { throw 'Original asset checksum mismatch.' }
$before = (Get-FileHash -LiteralPath $target).Hash
if ($before -eq $originalHash) { Write-Host 'Original waist geometry is already restored.'; return }
if ($before -ne $patchedHash) { throw 'Unknown asset modification; refusing to replace it.' }
$backup = [IO.Path]::GetFullPath($BackupDirectory)
if (Test-Path -LiteralPath $backup) { throw 'Use a new backup directory.' }
if ([IO.Path]::GetPathRoot($backup) -ne [IO.Path]::GetPathRoot($target)) { throw 'Atomic replacement needs the backup on the game volume.' }
New-Item -ItemType Directory -Path $backup | Out-Null
$old = Join-Path $backup 'chloe.mesh-only.before.pak'
$stage = Join-Path $backup 'chloe.original.staged.pak'
Copy-Item -LiteralPath $target -Destination $old
Copy-Item -LiteralPath $source -Destination $stage
if ((Get-FileHash -LiteralPath $old).Hash -ne $before -or (Get-FileHash -LiteralPath $stage).Hash -ne $originalHash) { throw 'Staged asset or backup verification failed; installed file unchanged.' }
$receipt = [ordered]@{target=$target;backup=$old;before_sha256=$before;after_sha256=$originalHash;status='prepared';utc=[DateTime]::UtcNow.ToString('o')}
$receiptPath = Join-Path $backup 'receipt.json'
$receipt | ConvertTo-Json | Set-Content -LiteralPath $receiptPath -Encoding utf8
try {
    # The backup parameter is explicit: an empty string is not a null path in
    # Windows PowerShell's File.Replace overload resolution.
    [IO.File]::Replace($stage,$target,(Join-Path $backup 'chloe.atomic-before.pak'))
    if ((Get-FileHash -LiteralPath $target).Hash -ne $originalHash) { throw 'Installed asset verification failed.' }
    $receipt.status='restored_original'
} catch {
    Copy-Item -LiteralPath $old -Destination $target -Force
    if ((Get-FileHash -LiteralPath $target).Hash -ne $before) { throw "Asset rollback failed; recover from $old" }
    $receipt.status='rolled_back'
    throw
} finally {
    $receipt | ConvertTo-Json | Set-Content -LiteralPath $receiptPath -Encoding utf8
}
Write-Host "Original waist geometry restored. Backup: $backup"
