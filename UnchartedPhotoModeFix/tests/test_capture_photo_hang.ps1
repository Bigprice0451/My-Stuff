# Safe isolated capture-policy tests. No game process lookup, ProcDump execution,
# real dumps, synthetic desktop input, focus changes, or new dependencies.
$ErrorActionPreference = 'Stop'
# Load command modules before defining mocks: Windows PowerShell 5.1 can replace
# same-named test functions when a module containing script functions autoloads.
Import-Module Microsoft.PowerShell.Utility, Microsoft.PowerShell.Management, Microsoft.PowerShell.Security
$component = Split-Path -Parent $PSScriptRoot
. (Join-Path $component 'capture_photo_hang.ps1')
$realInvoke = ${function:Invoke-HangCommand}
$checks = 0
$scratch = Join-Path ([IO.Path]::GetTempPath()) ('photo-hang-tests-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $scratch | Out-Null

function Check([bool]$Condition, [string]$Message) {
    $script:checks++
    if (-not $Condition) { throw "CHECK FAILED: $Message" }
}
function Expect-Failure([scriptblock]$Action, [string]$Pattern) {
    $caught = $null
    try { & $Action | Out-Null } catch { $caught = $_.Exception.Message }
    Check ($null -ne $caught -and $caught -match $Pattern) "Expected failure '$Pattern', got '$caught'"
}
function New-FakeProcess([int]$TargetId = 987654) {
    $fake = [pscustomobject]@{
        Id = $TargetId; Handle = [IntPtr]123; HasExited = $false
        StartTime = [DateTime]::Parse('2026-09-05T12:00:00Z').ToUniversalTime()
        MainModule = [pscustomobject]@{FileName = $script:gamePath; BaseAddress = [IntPtr]0x140000000}
        Disposed = $false; Refreshes = 0
    }
    $fake | Add-Member ScriptMethod Refresh { $this.Refreshes++ }
    $fake | Add-Member ScriptMethod Dispose { $this.Disposed = $true }
    return $fake
}

# All process/signature queries below resolve only to controlled in-memory data.
$gamePath = 'Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe'
$gameHash = 'D6AEAFB1AD7EC428CC0B4849FD45B0DFB1349E00142B7911D63B407AA4C1A73A'
function Get-Process {
    param($Id, $Name, $ErrorAction)
    $script:processQueries++
    if ($null -ne $Id) {
        $found = @($script:candidates | Where-Object Id -eq $Id)
        if ($found.Count -eq 0) { throw 'No process with this ID.' }
        return $found[0]
    }
    return $script:candidates
}
function Resolve-Path { param($LiteralPath, $ErrorAction); [pscustomobject]@{ProviderPath=$LiteralPath} }
function Get-FileHash {
    param($LiteralPath, $Algorithm, $ErrorAction)
    if ($LiteralPath -like '*.dmp') {
        return Microsoft.PowerShell.Utility\Get-FileHash -LiteralPath $LiteralPath -Algorithm SHA256
    }
    [pscustomobject]@{Hash = $(if ($LiteralPath -ieq $script:gamePath) { $script:fileHash } else { 'TOOL-HASH' })}
}
function Get-AuthenticodeSignature {
    param($LiteralPath, $ErrorAction)
    [pscustomobject]@{Status=$script:signatureStatus; SignerCertificate=[pscustomobject]@{Subject=$script:signer}}
}
function Get-Item {
    param($LiteralPath, $ErrorAction)
    if ($LiteralPath -like '*procdump64.exe') {
        return [pscustomobject]@{VersionInfo=[pscustomobject]@{
            ProductName=$script:toolProduct; OriginalFilename='procdump'; FileVersion='test-only'}}
    }
    Microsoft.PowerShell.Management\Get-Item -LiteralPath $LiteralPath -ErrorAction Stop
}
function Reset-Fixture {
    $script:candidates = @((New-FakeProcess))
    $script:processQueries = 0
    $script:fileHash = $script:gameHash
    $script:signatureStatus = 'Valid'
    $script:toolProduct = 'ProcDump'
    $script:signer = 'CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US'
    $script:calls = [Collections.Generic.List[object]]::new()
    $script:faultStage = ''; $script:timeoutStage = ''; $script:exitAfterStage = ''
    $script:noDump = $false; $script:noReport = $false; $script:wrongStatePid = $false
    $script:dumpExit = 0; $script:completionMarkers = $true; $script:logUnicode = $true
    $script:badReport = ''
}
function Invoke-HangCommand {
    param($FilePath, [string[]]$Arguments, $Name, $Directory, $LimitSeconds)
    $call = [pscustomobject]@{
        name=$Name; file=$FilePath; arguments=$Arguments; limit=$LimitSeconds
        stdout=(Join-Path $Directory "$Name.log"); stderr=(Join-Path $Directory "$Name-errors.log")
        helper_pid=765432; exit_code=0; error=$null; timed_out=$false
    }
    $script:calls.Add($call)
    Set-Content -LiteralPath $call.stderr -Value ''
    if ($Name -like 'read_*_state') {
        $recordedPid = $(if ($script:wrongStatePid) { 1 } else { 987654 })
        [pscustomobject]@{pid=$recordedPid; sample='mock, no game process was opened'} |
            ConvertTo-Json | Set-Content -LiteralPath $call.stdout
    } else { Set-Content -LiteralPath $call.stdout -Value 'Mock command output' }
    if ($Name -eq 'procdump' -and -not $script:noDump) {
        [IO.File]::WriteAllBytes($Arguments[-1], [byte[]]::new(32))
        $call.exit_code = $script:dumpExit
        if ($call.exit_code -ne 0) { $call.error = "Helper exited with code $($call.exit_code)." }
        $log = $(if ($script:completionMarkers) { "[08:58:03]Dump 1 complete: 1 MB written in 0.1 seconds`r`n[08:58:04]Dump count reached.`r`n" } else { 'Dump 1 initiated; interrupted fixture.' })
        $encoding = $(if ($script:logUnicode) { [Text.Encoding]::Unicode } else { [Text.Encoding]::UTF8 })
        [IO.File]::WriteAllBytes($call.stdout, $encoding.GetBytes($log))
    }
    if ($Name -eq 'read_dump' -and -not $script:noReport) {
        $dump = $Arguments[1]
        $report = [pscustomobject]@{
            mock=$true; dump=$dump; bytes=32; architecture='AMD64'; parser_warnings=''
            sha256=(Microsoft.PowerShell.Utility\Get-FileHash -LiteralPath $dump -Algorithm SHA256).Hash
            header=@{streams=@(@{type=3})}; modules=@(@{name='tll.exe'})
            thread_snapshots=@(@{thread_id=123; context=@{Rip='0x12345678'}})
        }
        switch ($script:badReport) {
            'hash' { $report.sha256 = 'F' * 64 }
            'path' { $report.dump = 'C:\unrelated.dmp' }
            'threads' { $report.thread_snapshots = @() }
            'context' { $report.thread_snapshots = @(@{thread_id=123; context_error='invalid fixture context'}) }
            'architecture' { $report.architecture = 'X86' }
            'streams' { $report.header = @{} }
        }
        $report | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $Arguments[-1]
    }
    if ($Name -eq $script:faultStage) { $call.exit_code=5; $call.error='Synthetic helper failure' }
    if ($Name -eq $script:timeoutStage) { $call.exit_code=$null; $call.timed_out=$true; $call.error='Synthetic helper timeout' }
    if ($Name -eq $script:exitAfterStage) { $script:candidates[0].HasExited=$true }
    return $call
}
function Run-Fixture([string]$Name) {
    $root = Join-Path $script:scratch $Name
    Invoke-PhotoHangCapture 987654 $root 15 'python.exe' | Out-Null
    return $root
}
function Read-Manifest([string]$Name) {
    $files = @(Get-ChildItem -LiteralPath (Join-Path $script:scratch $Name) -Filter capture.json -Recurse)
    Check ($files.Count -eq 1) 'Exactly one new evidence manifest'
    return Get-Content -Raw -LiteralPath $files[0].FullName | ConvertFrom-Json
}

try {
    Reset-Fixture
    $expected = Get-HangProcessIdentity $candidates[0]
    Check ($expected.pid -eq 987654 -and $expected.base -eq '0x140000000') 'Current process identity collected'
    [void](Assert-HangIdentity $candidates[0] $expected)
    $candidates[0].StartTime = $candidates[0].StartTime.AddSeconds(1)
    Expect-Failure { Assert-HangIdentity $candidates[0] $expected } 'identity changed'
    $candidates[0].StartTime = $candidates[0].StartTime.AddSeconds(-1)
    $candidates[0].MainModule.BaseAddress = [IntPtr]0x150000000
    Expect-Failure { Assert-HangIdentity $candidates[0] $expected } 'identity changed'
    $candidates[0].HasExited = $true
    Expect-Failure { Get-HangProcessIdentity $candidates[0] } 'has exited'

    Reset-Fixture
    $selected = Select-HangTarget 0 $gamePath
    Check ([object]::ReferenceEquals($selected, $candidates[0])) 'Automatic selection retains the actual process object'
    $candidates = @((New-FakeProcess), (New-FakeProcess 987655))
    Expect-Failure { Select-HangTarget 0 $gamePath } 'found 2'
    Check ($candidates[0].Disposed -and $candidates[1].Disposed) 'Ambiguous candidates are disposed'
    $candidates = @()
    Expect-Failure { Select-HangTarget 0 $gamePath } 'found 0'
    Expect-Failure { Select-HangTarget 999 $gamePath } 'No process'
    Reset-Fixture
    $candidates[0].MainModule.FileName = 'C:\Other\tll.exe'
    Expect-Failure { Select-HangTarget 987654 $gamePath } 'not the supported'
    Check $candidates[0].Disposed 'Rejected explicit process handle is released'

    Reset-Fixture
    [void](Get-VerifiedHangProcDump 'C:\Mock\procdump64.exe')
    $signatureStatus = 'NotSigned'
    Expect-Failure { Run-Fixture 'unsigned' } 'valid Microsoft'
    Check ($processQueries -eq 0 -and $calls.Count -eq 0) 'Unsigned tool rejected before process selection'
    $signatureStatus = 'Valid'; $signer = 'CN=Microsoft Corporation, O=Unrelated Publisher, C=US'
    Expect-Failure { Run-Fixture 'publisher' } 'valid Microsoft'
    Reset-Fixture
    $toolProduct = 'Unrelated signed program'
    Expect-Failure { Run-Fixture 'product' } 'does not identify itself as the ProcDump'
    Check ($processQueries -eq 0 -and $calls.Count -eq 0) 'Different signed Microsoft program is rejected before target lookup'
    Reset-Fixture
    $fileHash = 'WRONG'
    Expect-Failure { Run-Fixture 'hash' } 'Unsupported game executable hash'
    Check ($calls.Count -eq 0 -and $candidates[0].Disposed) 'Wrong game hash attaches nothing and disposes handle'
    Reset-Fixture
    Expect-Failure { Invoke-PhotoHangCapture -1 $scratch 15 'python.exe' } 'Invalid PID'
    Expect-Failure { Invoke-PhotoHangCapture 987654 $scratch 0 'python.exe' } 'Invalid PID'
    Check ($processQueries -eq 0) 'Invalid arguments perform no process lookup'

    Reset-Fixture
    [void](Run-Fixture 'complete')
    $manifest = Read-Manifest 'complete'
    Check ($manifest.status -eq 'complete' -and $manifest.errors.Count -eq 0) 'Successful capture status'
    Check ($manifest.dump_completion.validated -and $manifest.dump_completion.thread_count -eq 1) 'Independent parser and dump hash establish completion'
    Check ($manifest.target.pid -eq 987654 -and $manifest.target.start_ticks -gt 0) 'Identity retained in report'
    Check ($manifest.stages.Count -eq 4 -and $calls.Count -eq 4) 'Two readers, one manual dump, one offline report'
    Check ($candidates[0].Disposed -and -not $candidates[0].HasExited) 'Only process handle disposed, process stays alive'
    $dumpCall = $calls[2]
    Check (($dumpCall.arguments[0..4] -join ' ') -eq '-accepteula -mm -at 15 987654') 'Exact immediate dump arguments'
    foreach ($forbidden in @('-h','-e','-f','-t','-w','-x','-k','-o','-cancel')) {
        Check ($dumpCall.arguments -notcontains $forbidden) "Forbidden capture switch omitted: $forbidden"
    }
    Check ($dumpCall.limit -eq 30) 'Native capture timeout plus bounded exit grace'
    Check ($calls[3].arguments -contains '--all-threads') 'Every captured thread requested'
    Check (Test-Path -LiteralPath (Join-Path $manifest.output 'read_clock_state.json')) 'Clock JSON retained'
    Check (Test-Path -LiteralPath (Join-Path $manifest.output 'read_camera_state.json')) 'Camera JSON retained'
    Check (Test-Path -LiteralPath (Join-Path $manifest.output 'threads.json')) 'Thread report retained'
    $firstEvidence = $manifest.output
    [void](Run-Fixture 'complete')
    $repeated = @(Get-ChildItem -LiteralPath (Join-Path $scratch 'complete') -Filter capture.json -Recurse)
    Check ($repeated.Count -eq 2) 'Repeated invocation creates separate fresh evidence'
    Check (Test-Path -LiteralPath (Join-Path $firstEvidence 'photo-hang.dmp')) 'Earlier dump preserved'

    Reset-Fixture
    $faultStage = 'read_clock_state'
    Expect-Failure { Run-Fixture 'reader-fail' } 'incomplete stages'
    $manifest = Read-Manifest 'reader-fail'
    Check ($manifest.status -eq 'incomplete' -and $manifest.stages.Count -eq 4) 'Reader failure still captures useful dump'
    Check (($manifest.errors -join ' ') -match 'Synthetic helper failure') 'Reader error preserved'
    Reset-Fixture
    $wrongStatePid = $true
    Expect-Failure { Run-Fixture 'reader-pid' } 'incomplete stages'
    $manifest = Read-Manifest 'reader-pid'
    Check (($manifest.errors -join ' ') -match 'no matching PID') 'Mismatched reader output rejected'

    Reset-Fixture
    $exitAfterStage = 'read_camera_state'
    Expect-Failure { Run-Fixture 'exited-before-dump' } 'has exited'
    $manifest = Read-Manifest 'exited-before-dump'
    Check ($calls.Count -eq 2 -and $candidates[0].Disposed) 'Target exit prevents dump launch and releases handle'
    Check ($manifest.status -eq 'incomplete') 'Exit preserves incomplete evidence'
    Reset-Fixture
    $exitAfterStage = 'procdump'
    Expect-Failure { Run-Fixture 'exited-after-dump' } 'incomplete stages'
    $manifest = Read-Manifest 'exited-after-dump'
    Check ($calls.Count -eq 4 -and $calls[3].name -eq 'read_dump') 'Offline analysis survives captured target exit'
    Check (($manifest.errors -join ' ') -match 'Target after capture') 'Target exit reported honestly'

    Reset-Fixture
    $timeoutStage = 'procdump'
    Expect-Failure { Run-Fixture 'dump-timeout' } 'has not exited'
    $manifest = Read-Manifest 'dump-timeout'
    Check ($calls.Count -eq 3 -and $manifest.stages[2].timed_out) 'Incomplete dump never analyzed'
    Check ($manifest.stages[2].helper_pid -eq 765432) 'Timed-out helper PID retained'
    Check (-not $candidates[0].HasExited) 'Timeout never kills target'
    Reset-Fixture
    $noDump = $true
    Expect-Failure { Run-Fixture 'no-dump' } 'did not produce'
    $manifest = Read-Manifest 'no-dump'
    Check ($calls.Count -eq 3) 'Missing dump stops offline analysis'
    Reset-Fixture
    $faultStage = 'procdump'
    Expect-Failure { Run-Fixture 'nonzero-dump' } 'incomplete stages'
    $manifest = Read-Manifest 'nonzero-dump'
    Check ($calls.Count -eq 4 -and $manifest.stages[2].exit_code -eq 5) 'Nonzero dump exit recorded while available evidence parsed'
    Check (-not $manifest.dump_completion.validated) 'Unknown nonzero exit remains incomplete despite a parser report'
    Reset-Fixture
    $dumpExit = 1
    [void](Run-Fixture 'code-one-complete')
    $manifest = Read-Manifest 'code-one-complete'
    Check ($manifest.status -eq 'complete' -and $manifest.dump_completion.validated) 'Observed code1 with complete UTF16 log and validated dump succeeds'
    Check ($manifest.warnings.Count -eq 1 -and $manifest.errors.Count -eq 0) 'Observed nonzero result is retained as a warning'
    Check ($manifest.stages[2].exit_code -eq 1 -and $manifest.stages[2].error -eq 'Helper exited with code 1.') 'Raw helper exit and error are preserved'
    Reset-Fixture
    $dumpExit = 1; $logUnicode = $false
    [void](Run-Fixture 'code-one-utf8')
    $manifest = Read-Manifest 'code-one-utf8'
    Check $manifest.dump_completion.validated 'UTF8 completion log is supported too'
    Reset-Fixture
    $dumpExit = 1; $completionMarkers = $false
    Expect-Failure { Run-Fixture 'code-one-unfinished' } 'incomplete stages'
    $manifest = Read-Manifest 'code-one-unfinished'
    Check (-not $manifest.dump_completion.validated) 'Code1 alone never establishes completion'
    foreach ($invalid in @('hash', 'path', 'threads', 'context', 'architecture', 'streams')) {
        Reset-Fixture
        $dumpExit = 1; $badReport = $invalid
        Expect-Failure { Run-Fixture "invalid-$invalid" } 'incomplete stages'
        $manifest = Read-Manifest "invalid-$invalid"
        Check (-not $manifest.dump_completion.validated) "Invalid parser $invalid blocks code1 completion"
    }
    Reset-Fixture
    $dumpExit = 1; $faultStage = 'read_dump'
    Expect-Failure { Run-Fixture 'code-one-parser-failed' } 'incomplete stages'
    $manifest = Read-Manifest 'code-one-parser-failed'
    Check (-not $manifest.dump_completion.validated) 'Parser failure blocks code1 even if an output file exists'
    Reset-Fixture
    $noReport = $true
    Expect-Failure { Run-Fixture 'no-report' } 'incomplete stages'
    $manifest = Read-Manifest 'no-report'
    Check (($manifest.errors -join ' ') -match 'produced no report') 'Missing thread report fails clearly'

    # Exercise the real subprocess boundary only with this temporary Python file.
    # Exact argv round-trip covers spaces, empty args, quotes, trailing slashes and
    # shell metacharacters; no shell interprets them and no game is involved.
    $python = (Get-Command python.exe -CommandType Application | Select-Object -First 1).Source
    $echoPath = Join-Path $scratch 'echo arguments.py'
    Set-Content -LiteralPath $echoPath -Encoding UTF8 -Value 'import json, sys; print(json.dumps(sys.argv[1:])); sys.exit(0)'
    $values = @('', 'with spaces', 'C:\space path\', 'a"b', 'two\\"quotes', '$(untouched)`literal&|')
    $result = & $realInvoke $python (@($echoPath) + $values) 'argv' $scratch 5
    Check ($result.exit_code -eq 0 -and $null -eq $result.error) "Real isolated helper exits successfully: $($result | ConvertTo-Json -Compress)"
    $actual = Get-Content -Raw -LiteralPath $result.stdout | ConvertFrom-Json
    Check ($actual.Count -eq $values.Count) 'Native argument count preserved'
    for ($index=0; $index -lt $values.Count; $index++) { Check ($actual[$index] -ceq $values[$index]) "Native argument $index preserved" }
    $result = & $realInvoke $python @('-c', 'raise SystemExit(7)') 'exit-seven' $scratch 5
    Check ($result.exit_code -eq 7 -and $null -ne $result.error) 'Actual nonzero helper exit is detected'
    $result = & $realInvoke (Join-Path $scratch 'missing.exe') @('unused') 'missing-helper' $scratch 5
    Check ($null -ne $result.error -and $null -eq $result.helper_pid) 'Launch failure reported without false helper PID'
    Expect-Failure { ConvertTo-HangNativeArgument ([string][char]0) } 'NUL'
    Write-Output "PASS: $checks isolated hang-capture checks; no game process lookup, ProcDump run, or desktop input."
} finally {
    # Test-owned directory only; verify its resolved location before recursive removal.
    $absolute = [IO.Path]::GetFullPath($scratch)
    $tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') + '\'
    if (-not $absolute.StartsWith($tempRoot, [StringComparison]::OrdinalIgnoreCase) -or
        (Split-Path -Leaf $absolute) -notlike 'photo-hang-tests-*') { throw 'Unsafe test cleanup path.' }
    Remove-Item -LiteralPath $absolute -Recurse -Force
}
