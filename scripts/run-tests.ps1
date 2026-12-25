param(
    [string]$NativeExe,
    [string]$AdvancedImage,
    # Run only these tests (names as printed in the summary).
    [string[]]$Only,
    [int]$TimeoutSeconds = 60,
    [int]$MaxParallel = [Math]::Max(1, [Math]::Min(8, [Environment]::ProcessorCount - 1))
)

# Runs the Gforth test suite (the "checkone" and "check-nofast" targets of
# Makefile.in) and the Windows tests in test/windows with the native build.
#
# Exit code: 0 when there is no new failure, 1 otherwise.  A test listed in
# $knownFailures is reported as KNOWN and does not fail the run; when it starts
# to pass it is reported as FIXED and its entry should be removed.
#
# Outputs are kept in build/test-results.  Not covered: the prims2x check of
# Makefile.in, which compares generated engine sources, not the running system.

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if (-not $NativeExe) { $NativeExe = Join-Path $RepoRoot "build\native\gforth.exe" }
if (-not $AdvancedImage) { $AdvancedImage = Join-Path $RepoRoot "build\native\gforth-advanced.fi" }
$NativeExe = (Resolve-Path $NativeExe).Path
$AdvancedImage = (Resolve-Path $AdvancedImage).Path

$knownFailures = @{
    "read-line"               = "this fork also treats LF CR as one line end (gforth_win32_newline_pair_mate)"
    "math-trig-exp"           = "UCRT functions are not correctly rounded (GitHub issue #1)"
}

# --- working copy of test/ -------------------------------------------------
$resultRoot = Join-Path $RepoRoot "build\test-results"
$work = Join-Path $resultRoot "work"
if (Test-Path $work) { Remove-Item -LiteralPath $work -Recurse -Force }
New-Item -ItemType Directory -Force -Path $work | Out-Null
Copy-Item -LiteralPath (Join-Path $RepoRoot "test") -Destination $work -Recurse
# checkans.fs loads ../wordsets.fs.
Copy-Item -LiteralPath (Join-Path $RepoRoot "wordsets.fs") -Destination $work
# A symbolic link upstream, checked out as a one-line file on Windows.
Copy-Item -LiteralPath (Join-Path $work "test\ttester.fs") -Destination (Join-Path $work "test\fp\ttester.fs") -Force

# Arguments must not contain double quotes.  Paths are relative to $work.
$regexp = (Join-Path $RepoRoot "regexp.fs")
$core = @("tester.fs", "coretest.fs", "postpone.fs", "dbltest.fs", "string.fs", "float.fs", "complex.fs",
    "deferred.fs", "coreext.fs", "search.fs") | ForEach-Object { "test/$_" }
$tests = @(
    @{ Name = "core"; Args = @($core[0], "-e", "warnings off") + $core[1..9]; Expected = "test/coretest.out" }
    @{ Name = "other"; Args = @("test/other.fs") }
    @{ Name = "signals"; Args = @("test/signals.fs") }
    @{ Name = "gforth"; Args = @("test/coremore.fs", "test/gforth.fs", "test/macros.fs"); Expected = "test/gforth.out"; WithStderr = $true }
    @{ Name = "xchar"; Args = @("test/xchar.fs") }
    @{ Name = "checkans"; Args = @("test/checkans.fs"); Expected = "test/checkans.out" }
    @{ Name = "fp"; Args = @("test/fp/runfptests.fth"); Expected = "test/fp/fptest.out" }
    @{ Name = "read-line"; Args = @("test/read-line.fs"); Expected = "test/read-line.out" }
    @{ Name = "regexp"; Args = @("-e", "fpath= .|~+", $regexp, "test/regexp-test.fs"); Expected = "test/regexp.out" }
    @{ Name = "nofast"; Args = @("test/gforth-nofast.fs") }
    @{ Name = "include"; Args = @("test/windows/include.fs") }
    @{ Name = "exceptions"; Args = @("test/windows/exceptions.fs") }
    @{ Name = "math-expm1-log1p-exp10"; Args = @("test/windows/math-expm1-log1p-exp10.fs") }
    @{ Name = "math-trig-exp"; Args = @("test/windows/math-trig-exp.fs") }
)
if ($Only) {
    $Only = @($Only -split "," | ForEach-Object { $_.Trim() } | Where-Object { $_ }) # -File passes "a,b" as one string
    $unknown = @($Only | Where-Object { $_ -notin $tests.Name })
    if ($unknown) { throw "Unknown test: $($unknown -join ', '). Known: $($tests.Name -join ', ')" }
    $tests = @($tests | Where-Object { $_.Name -in $Only })
}

function Start-GforthTest {
    param($Test)

    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $NativeExe
    $info.Arguments = (@("-i", $AdvancedImage) + $Test.Args + @("-e", "bye") | ForEach-Object { '"' + $_ + '"' }) -join " "
    $info.WorkingDirectory = $work
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardInput = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $process = [System.Diagnostics.Process]::Start($info)
    $process.StandardInput.Close()
    return @{
        Test = $Test; Process = $process; Watch = [System.Diagnostics.Stopwatch]::StartNew()
        Out = $process.StandardOutput.ReadToEndAsync(); Err = $process.StandardError.ReadToEndAsync()
    }
}

function Get-Normalized {
    param([string]$Text)
    return $Text.Replace("`r", "").TrimEnd("`n")
}

function Complete-GforthTest {
    param($Job)

    $test = $Job.Test
    $timedOut = -not $Job.Process.HasExited
    if ($timedOut) { $Job.Process.Kill() }
    $Job.Process.WaitForExit()
    $out = $Job.Out.Result
    $err = $Job.Err.Result
    [System.IO.File]::WriteAllText((Join-Path $resultRoot "$($test.Name).out"), $out)
    [System.IO.File]::WriteAllText((Join-Path $resultRoot "$($test.Name).err"), $err)

    $problem = $null
    if ($timedOut) {
        $problem = "timed out after $TimeoutSeconds s"
    } elseif ($Job.Process.ExitCode -ne 0) {
        $problem = "exit code $($Job.Process.ExitCode)"
    } elseif ($test.Expected) {
        $actual = if ($test.WithStderr) { $out + $err } else { $out }
        $want = (Get-Normalized ([System.IO.File]::ReadAllText((Join-Path $work $test.Expected)))) -split "`n"
        $have = (Get-Normalized $actual) -split "`n"
        for ($i = 0; $i -lt [Math]::Max($want.Count, $have.Count); $i++) {
            if ($want[$i] -cne $have[$i]) {
                $problem = "line $($i + 1) differs from $($test.Expected): expected '$($want[$i])', got '$($have[$i])'"
                break
            }
        }
    }
    $known = $knownFailures[$test.Name]
    $status = if ($problem) { if ($known) { "KNOWN" } else { "FAIL" } } elseif ($known) { "FIXED" } else { "PASS" }
    return [pscustomobject]@{
        Name = $test.Name; Status = $status; Seconds = [Math]::Round($Job.Watch.Elapsed.TotalSeconds, 1)
        Problem = $problem; Reason = $known
    }
}

# --- run in parallel; every test is a separate process ----------------------
$pending = New-Object System.Collections.Queue (, $tests)
$running = @()
$results = @()
while ($pending.Count -gt 0 -or $running.Count -gt 0) {
    while ($pending.Count -gt 0 -and $running.Count -lt $MaxParallel) {
        $running += Start-GforthTest $pending.Dequeue()
    }
    Start-Sleep -Milliseconds 20
    $still = @()
    foreach ($job in $running) {
        if ($job.Process.HasExited -or $job.Watch.Elapsed.TotalSeconds -gt $TimeoutSeconds) {
            $results += Complete-GforthTest $job
        } else {
            $still += $job
        }
    }
    $running = $still
}

$colors = @{ PASS = "Green"; FIXED = "Cyan"; KNOWN = "Yellow"; FAIL = "Red" }
foreach ($test in $tests) {
    $r = $results | Where-Object { $_.Name -eq $test.Name }
    Write-Host ("{0,-6} {1,-24} {2,5} s" -f $r.Status, $r.Name, $r.Seconds) -ForegroundColor $colors[$r.Status]
    if ($r.Problem) { Write-Host "       $($r.Problem)" }
    if ($r.Status -eq "KNOWN") { Write-Host "       known: $($r.Reason)" }
    if ($r.Status -eq "FIXED") { Write-Host "       now passes; remove it from `$knownFailures" }
}
$failed = @($results | Where-Object { $_.Status -eq "FAIL" })
Write-Host ""
Write-Host ("{0} tests: {1} passed, {2} known failures, {3} fixed, {4} new failures. Outputs: {5}" -f $results.Count,
    @($results | Where-Object { $_.Status -eq "PASS" }).Count, @($results | Where-Object { $_.Status -eq "KNOWN" }).Count,
    @($results | Where-Object { $_.Status -eq "FIXED" }).Count, $failed.Count, $resultRoot)
if ($failed.Count -gt 0) { exit 1 }
exit 0
