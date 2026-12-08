<#
Install the add-on from an immutable source seal. Optional companion Gear and
expression preview additions form the same recoverable transaction. Existing
presets, configuration and preview bytes are preserved, except for the explicit
HDR search-path repair switch. The game must be closed;
this script never terminates or launches it. It does not install actor assets.
#>
param(
    [Parameter(Mandatory=$true)][string]$SourceSeal,
    [Parameter(Mandatory=$true)][string]$BackupDirectory,
    [Parameter(Mandatory=$true)][string]$PreviousVerification,
    [Parameter(Mandatory=$true)][ValidatePattern('^[A-Fa-f0-9]{64}$')][string]$ExpectedPreviousSha,
    [Parameter(Mandatory=$true)][ValidatePattern('^[A-Fa-f0-9]{64}$')][string]$ExpectedNewSha,
    [switch]$IncludeGear,
    [switch]$IncludeExpressionPreviews,
    [switch]$IncludeHdrEffect,
    [switch]$RepairHdrSearchPath,
    [string]$GameDirectory='Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection'
)
$ErrorActionPreference='Stop'
$addonName='UnchartedPhotoModeFix.addon64'
function FileHash([string]$path){(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash}
function BytesHash([byte[]]$bytes){
    $algorithm=[Security.Cryptography.SHA256]::Create()
    try{[BitConverter]::ToString($algorithm.ComputeHash($bytes)).Replace('-','')}
    finally{$algorithm.Dispose()}
}
function RepairHdrSearchPathBytes([byte[]]$bytes){
    # Latin-1 is used only as a reversible byte mapping: keep the original INI
    # encoding, BOM, comments and line endings. ReShade writes an ASCII/UTF-8 INI.
    if($bytes -contains 0){throw 'Unexpected INI encoding; refusing search-path repair.'}
    $encoding=[Text.Encoding]::GetEncoding(28591)
    $text=$encoding.GetString($bytes)
    $general=[regex]::Matches($text,'(?ms)^\[GENERAL\]\r?\n(?<body>.*?)(?=^\[|\z)')
    if($general.Count -ne 1){throw 'Expected one GENERAL section in ReShade.ini.'}
    $body=$general[0].Groups['body']
    $setting=[regex]::Matches($body.Value,'(?m)^EffectSearchPaths=(?<paths>[^\r\n]*)')
    if($setting.Count -ne 1){throw 'Expected one EffectSearchPaths setting.'}
    $value=$setting[0].Groups['paths']
    $entries=$value.Value.Split(',')
    $old='.\reshade-shaders\Shaders\**\**'
    $correct='.\reshade-shaders\Shaders\**'
    $found=$false
    for($index=0;$index -lt $entries.Length;++$index){
        if($entries[$index] -eq $old){$entries[$index]=$correct;$found=$true}
        elseif($entries[$index] -eq $correct){$found=$true}
    }
    if(!$found){throw 'HDR search paths differ from the known configuration; refusing to guess.'}
    $start=$body.Index+$value.Index
    $repaired=$text.Substring(0,$start)+($entries -join ',')+$text.Substring($start+$value.Length)
    return ,$encoding.GetBytes($repaired)
}
function ChildPath([string]$root,[string]$relative){
    if([IO.Path]::IsPathRooted($relative)){throw 'Expected a relative manifest path.'}
    $prefix=[IO.Path]::GetFullPath($root).TrimEnd('\')+'\'
    $result=[IO.Path]::GetFullPath((Join-Path $root $relative))
    if(!$result.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Manifest path leaves its root.'}
    $result
}
function AtomicReplace([string]$source,[string]$target,[string]$expected){
    $temporary=$target+'.install-'+[guid]::NewGuid().ToString('N')
    try{
        [IO.File]::Copy($source,$temporary,$false)
        # Validate the bytes that will actually be committed. Checking the
        # source before copying cannot detect a build changing during the copy.
        if((FileHash $temporary) -ne $expected){throw 'Replacement changed during copy; installed file is untouched.'}
        [IO.File]::Replace($temporary,$target,[System.Management.Automation.Language.NullString]::Value)
    }
    finally{if(Test-Path -LiteralPath $temporary){Remove-Item -LiteralPath $temporary}}
}
function WriteRecord($value,[string]$target){
    $temporary=$target+'.write-'+[guid]::NewGuid().ToString('N')
    try{
        [IO.File]::WriteAllText($temporary,($value | ConvertTo-Json -Depth 6),[Text.UTF8Encoding]::new($false))
        if(Test-Path -LiteralPath $target){[IO.File]::Replace($temporary,$target,[System.Management.Automation.Language.NullString]::Value)}
        else{[IO.File]::Move($temporary,$target)}
    }finally{if(Test-Path -LiteralPath $temporary){Remove-Item -LiteralPath $temporary}}
}
function CreateOnly([string]$source,[string]$target,[string]$expected){
    $temporary=$target+'.install-'+[guid]::NewGuid().ToString('N')
    try{
        [IO.File]::Copy($source,$temporary,$false)
        if((FileHash $temporary) -ne $expected){throw 'Preview changed during copy.'}
        [IO.File]::Move($temporary,$target)
    }finally{if(Test-Path -LiteralPath $temporary){Remove-Item -LiteralPath $temporary}}
}
if(Get-Process tll -ErrorAction SilentlyContinue){throw 'Game is running; no installation performed.'}
$backupRoot=Join-Path (Split-Path -Parent $PSScriptRoot) 'Backups'
$backup=[IO.Path]::GetFullPath($BackupDirectory)
if(!$backup.StartsWith(([IO.Path]::GetFullPath($backupRoot).TrimEnd('\')+'\'),[StringComparison]::OrdinalIgnoreCase)){
    throw 'The backup must be inside the staging Backups directory.'
}
if(Test-Path -LiteralPath $backup){throw 'Backup already exists; inspect its record before retrying.'}
$installed=Join-Path $GameDirectory $addonName
$candidate=Join-Path $SourceSeal ('build\'+$addonName)
if((FileHash (Join-Path $GameDirectory 'tll.exe')) -ne 'D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A'){throw 'Unsupported game executable.'}
if((FileHash $installed) -ne $ExpectedPreviousSha){throw 'Installed add-on changed.'}
if((FileHash $candidate) -ne $ExpectedNewSha){throw 'Candidate add-on changed.'}
$manifest=Get-Content -LiteralPath (Join-Path $SourceSeal 'snapshot-manifest.json') -Raw | ConvertFrom-Json
if($manifest.binarySha256 -ne $ExpectedNewSha -or !$manifest.files){throw 'Source seal identity mismatch.'}
foreach($entry in $manifest.files){
    if((FileHash (ChildPath $SourceSeal $entry.path)) -ne $entry.sha256){throw "Source seal changed: $($entry.path)"}
}
$previous=Get-Content -LiteralPath $PreviousVerification -Raw | ConvertFrom-Json
if($previous.status -ne 'installed_verified' -or $previous.installed_sha256 -ne $ExpectedPreviousSha -or !$previous.protected_files){
    throw 'Use the full previous installation receipt with protected_files, not its compact status summary.'
}
$replacements=[Collections.Generic.List[object]]::new()
$replacements.Add([pscustomobject]@{path=$addonName;source=$candidate;before=$ExpectedPreviousSha;after=$ExpectedNewSha})
$hdrConfigBytes=$null
if($RepairHdrSearchPath){
    $configBytes=[IO.File]::ReadAllBytes((ChildPath $GameDirectory 'ReShade.ini'))
    $hdrConfigBytes=RepairHdrSearchPathBytes $configBytes
    $configBefore=BytesHash $configBytes
    $configAfter=BytesHash $hdrConfigBytes
    if($configBefore -ne $configAfter){
        $replacements.Add([pscustomobject]@{path='ReShade.ini';source=(ChildPath $backup 'install-candidates\ReShade.ini');before=$configBefore;after=$configAfter})
    }
}
if($IncludeGear){
    $gearName='UnchartedChloeGear.addon64'
    $gearSource=ChildPath $SourceSeal ('companion-gear\build\'+$gearName)
    $gearBefore=@($previous.protected_files | Where-Object path -eq $gearName)
    $gearSealed=@($manifest.files | Where-Object {$_.path.Replace('/','\') -eq ('companion-gear\build\'+$gearName)})
    if($gearBefore.Count -ne 1 -or $gearSealed.Count -ne 1){throw 'Companion Gear needs both previous and sealed identities.'}
    if((FileHash (ChildPath $GameDirectory $gearName)) -ne $gearBefore[0].sha256){throw 'Installed companion Gear changed.'}
    $replacements.Add([pscustomobject]@{path=$gearName;source=$gearSource;before=$gearBefore[0].sha256;after=$gearSealed[0].sha256})
}
$additions=[Collections.Generic.List[object]]::new()
if($IncludeHdrEffect){
    $effectSource=ChildPath $SourceSeal 'src\shaders\ChloeHDR.fx'
    $effectRelative='reshade-shaders\Shaders\ChloePhotoStudio\ChloeHDR.fx'
    $effectTarget=ChildPath $GameDirectory $effectRelative
    $effectHash=FileHash $effectSource
    if(Test-Path -LiteralPath $effectTarget){
        $effectBefore=FileHash $effectTarget
        if($effectBefore -ne $effectHash){
            # Only replace the exact effect recorded by the last verified
            # installation. A user's edited shader remains a hard refusal.
            $effectPrevious=@($previous.protected_files | Where-Object {$_.path.Replace('/','\') -eq $effectRelative})
            if($effectPrevious.Count -ne 1 -or $effectPrevious[0].sha256 -ne $effectBefore){
                throw 'The installed HDR effect differs from the previous receipt; no replacement is authorized.'
            }
            $replacements.Add([pscustomobject]@{path=$effectRelative;source=$effectSource;before=$effectBefore;after=$effectHash})
        }
    }else{
        $additions.Add([pscustomobject]@{path=$effectRelative;source=$effectSource;sha256=$effectHash})
    }
}
if($IncludeExpressionPreviews){
    $previewRoot=ChildPath $SourceSeal 'preview-bundles\expression'
    $previewManifest=Join-Path $previewRoot 'manifest.json'
    $preview=Get-Content -LiteralPath $previewManifest -Raw | ConvertFrom-Json
    if($preview.schema -ne 1 -or $preview.kind -ne 'original_daz_source_previews' -or !$preview.poses){throw 'Invalid expression preview manifest.'}
    $images=@($preview.poses | Where-Object image_file | Select-Object -ExpandProperty image_file -Unique)
    foreach($name in $images){
        if($name -notmatch '^[a-fA-F0-9]{64}\.png$'){throw 'Preview must have a content-addressed PNG filename.'}
        $source=ChildPath $previewRoot $name
        if((FileHash $source) -ne $name.Substring(0,64)){throw 'Preview bytes do not match their name.'}
        $relative='UnchartedPhotoModeFix.ExpressionPreviews\'+$name
        $target=ChildPath $GameDirectory $relative
        if(Test-Path -LiteralPath $target){if((FileHash $target) -ne (FileHash $source)){throw 'Existing preview changed; refusing overwrite.'}}
        else{$additions.Add([pscustomobject]@{path=$relative;source=$source;sha256=(FileHash $source)})}
    }
    # Keep old catalog metadata. Runtime reads its compiled catalog, so new
    # provenance gets a unique filename instead of replacing an older manifest.
    $metadata='UnchartedPhotoModeFix.ExpressionPreviews\catalog-'+(FileHash $previewManifest).ToLowerInvariant()+'.json'
    if(Test-Path -LiteralPath (ChildPath $GameDirectory $metadata)){
        if((FileHash (ChildPath $GameDirectory $metadata)) -ne (FileHash $previewManifest)){throw 'Existing preview catalog changed; refusing overwrite.'}
    }else{
        $additions.Add([pscustomobject]@{path=$metadata;source=$previewManifest;sha256=(FileHash $previewManifest)})
    }
}
$paths=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
foreach($entry in $previous.protected_files){[void]$paths.Add($entry.path)}
$gameRoot=[IO.Path]::GetFullPath($GameDirectory).TrimEnd('\')+'\'
# Captured face previews are paired with Expressions.txt but have their own
# create-only basename. Preserve them with the store, including recoverable
# older previews; installation must never separate a recipe from its image.
$owned=@(Get-ChildItem -LiteralPath $GameDirectory -Filter 'UnchartedPhotoModeFix*')+
       @(Get-ChildItem -LiteralPath $GameDirectory -Filter 'chloe-face-*.png' -File)+
       @(Get-ChildItem -LiteralPath $GameDirectory -Filter 'chloe-pose-*.png*' -File)
if($IncludeGear){$owned+=@(Get-ChildItem -LiteralPath $GameDirectory -Filter 'UnchartedChloeGear*')}
if($RepairHdrSearchPath){$owned+=@(Get-Item -LiteralPath (ChildPath $GameDirectory 'ReShade.ini'))}
foreach($item in $owned){
    $files=if($item.PSIsContainer){@(Get-ChildItem -LiteralPath $item.FullName -File -Recurse)}else{@($item)}
    foreach($file in $files){
        if($file.FullName -ne $installed){[void]$paths.Add($file.FullName.Substring($gameRoot.Length))}
    }
}
$protected=@($paths | Sort-Object | ForEach-Object {
    $path=ChildPath $GameDirectory $_
    [pscustomobject]@{path=$_;bytes=(Get-Item -LiteralPath $path).Length;sha256=(FileHash $path)}
})
New-Item -ItemType Directory -Path $backup | Out-Null
if($null -ne $hdrConfigBytes){
    $configCandidate=ChildPath $backup 'install-candidates\ReShade.ini'
    New-Item -ItemType Directory -Path (Split-Path -Parent $configCandidate) | Out-Null
    [IO.File]::WriteAllBytes($configCandidate,$hdrConfigBytes)
}
foreach($item in $owned){Copy-Item -LiteralPath $item.FullName -Destination (Join-Path $backup $item.Name) -Recurse}
# A recorded replacement may live outside the add-on's root-name family,
# such as its nested FX. Back it up before publishing any replacements.
foreach($entry in $replacements){
    $replacementBackup=ChildPath $backup $entry.path
    if(!(Test-Path -LiteralPath $replacementBackup)){
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $replacementBackup) | Out-Null
        Copy-Item -LiteralPath (ChildPath $GameDirectory $entry.path) -Destination $replacementBackup
    }
}
if((FileHash (Join-Path $backup $addonName)) -ne $ExpectedPreviousSha){throw 'Backup binary failed verification.'}
foreach($entry in $replacements){
    if((FileHash (ChildPath $backup $entry.path)) -ne $entry.before){throw "Replacement backup failed verification: $($entry.path)"}
}
foreach($entry in $protected){
    if(($entry.path.StartsWith('UnchartedPhotoModeFix',[StringComparison]::OrdinalIgnoreCase) -or
        ($IncludeGear -and $entry.path.StartsWith('UnchartedChloeGear',[StringComparison]::OrdinalIgnoreCase)) -or
        $entry.path.StartsWith('chloe-face-',[StringComparison]::OrdinalIgnoreCase) -or
        $entry.path.StartsWith('chloe-pose-',[StringComparison]::OrdinalIgnoreCase)) -and
       (FileHash (ChildPath $backup $entry.path)) -ne $entry.sha256){throw "Backup failed verification: $($entry.path)"}
}
$record=[ordered]@{utc=[DateTime]::UtcNow.ToString('o');status='backed_up';installed_sha256=$ExpectedNewSha;previous_sha256=$ExpectedPreviousSha;source_seal=$SourceSeal;protected_file_count=$protected.Count;protected_files=$protected;replacements=$replacements.ToArray();additions=$additions.ToArray()}
$recordPath=Join-Path $backup 'installation-verification.json'
WriteRecord $record $recordPath
$changed=[Collections.Generic.List[object]]::new()
$created=[Collections.Generic.List[object]]::new()
try{
    if(Get-Process tll -ErrorAction SilentlyContinue){throw 'Game started during backup.'}
    if((FileHash $installed) -ne $ExpectedPreviousSha -or (FileHash $candidate) -ne $ExpectedNewSha){throw 'A binary changed during backup.'}
    foreach($entry in $protected){if((FileHash (ChildPath $GameDirectory $entry.path)) -ne $entry.sha256){throw "File changed during backup: $($entry.path)"}}
    foreach($entry in $additions){
        $target=ChildPath $GameDirectory $entry.path
        New-Item -ItemType Directory -Path (Split-Path -Parent $target) -Force | Out-Null
        CreateOnly $entry.source $target $entry.sha256
        $created.Add($entry)
        if((FileHash $target) -ne $entry.sha256){throw 'Added preview failed verification.'}
    }
    foreach($entry in $replacements){
        $target=ChildPath $GameDirectory $entry.path
        if(Get-Process tll -ErrorAction SilentlyContinue){throw 'Game started during installation.'}
        if((FileHash $target) -ne $entry.before -or (FileHash $entry.source) -ne $entry.after){throw 'A replacement changed during installation.'}
        AtomicReplace $entry.source $target $entry.after
        $changed.Add($entry)
        if((FileHash $target) -ne $entry.after){throw 'Installed replacement failed verification.'}
    }
    $finalProtected=@(foreach($entry in $protected){
        $replacement=@($replacements | Where-Object path -eq $entry.path)
        $expected=if($replacement.Count){$replacement[0].after}else{$entry.sha256}
        $target=ChildPath $GameDirectory $entry.path
        if((FileHash $target) -ne $expected){throw "Protected file changed: $($entry.path)"}
        [pscustomobject]@{path=$entry.path;bytes=(Get-Item -LiteralPath $target).Length;sha256=$expected}
    })
    $finalProtected+=@(foreach($entry in $created){[pscustomobject]@{path=$entry.path;bytes=(Get-Item -LiteralPath (ChildPath $GameDirectory $entry.path)).Length;sha256=$entry.sha256}})
    $record.protected_files=$finalProtected;$record.protected_file_count=$finalProtected.Count
    $record.status='installed_verified'
}catch{
    $installationFailure=$_
    $record.status='failed';$record.failure=$installationFailure.Exception.Message
    $rollbackFailures=[Collections.Generic.List[string]]::new()
    if(!(Get-Process tll -ErrorAction SilentlyContinue)){
        $restored=$true
        for($index=$changed.Count-1;$index -ge 0;--$index){
            $entry=$changed[$index];$target=ChildPath $GameDirectory $entry.path
            try{
                if(Get-Process tll -ErrorAction SilentlyContinue){throw 'Game started; remaining rollback requires it to close.'}
                if((FileHash $target) -ne $entry.after){throw 'Installed bytes changed after this transaction; preserving them.'}
                AtomicReplace (ChildPath $backup $entry.path) $target $entry.before
                if((FileHash $target) -ne $entry.before){throw 'Restored binary failed verification.'}
            }catch{
                $restored=$false
                $rollbackFailures.Add($entry.path+': '+$_.Exception.Message)
            }
        }
        # If a new binary remains installed, retain its added previews too.
        # Never turn a partial binary rollback into a missing-resource install.
        if($restored){
            foreach($entry in $created){
                $target=ChildPath $GameDirectory $entry.path
                try{
                    if(Get-Process tll -ErrorAction SilentlyContinue){throw 'Game started; added files are retained.'}
                    if((FileHash $target) -ne $entry.sha256){throw 'Added file changed after this transaction; preserving it.'}
                    Remove-Item -LiteralPath $target
                }catch{
                    $restored=$false
                    $rollbackFailures.Add($entry.path+': '+$_.Exception.Message)
                }
            }
        }
        if($restored){$record.status='failed_rolled_back'}
    }else{$rollbackFailures.Add('Game is running; binaries and preview additions are retained for manual recovery.')}
    $record.rollback_failures=$rollbackFailures.ToArray()
    throw $installationFailure
}finally{
    WriteRecord $record $recordPath
}
[pscustomobject]@{Status=$record.status;SHA256=$ExpectedNewSha;ProtectedFiles=$record.protected_file_count;NewPreviews=$created.Count;Backup=$backup}
