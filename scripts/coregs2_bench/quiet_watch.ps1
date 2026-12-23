# Tells whether something else kept this PC busy during a timing run: compilers and build tools (Rust, C++, Android, shaders) and any
# other processor use. Another project may be building here, and a timing taken meanwhile says nothing about the game.
# It only reads: it never stops or slows another process.
# usage: quiet_watch.ps1 -Wait [-QuietSeconds 10] [-TimeoutSeconds 600]   waits for a quiet PC; exit 0 quiet, 1 still busy
#        quiet_watch.ps1 -Log <file> -StopFile <file> [-MaxSeconds 3600]  samples once a second until the stop file appears, then
#                                                                         writes and prints the verdict; exit 0 clean, 1 polluted
# with-quiet.sh runs a command under both.
param(
    [switch]$Wait,
    [int]$QuietSeconds = 10,
    [int]$TimeoutSeconds = 600,
    [string]$Log = '',
    [string]$StopFile = '',
    [int]$MaxSeconds = 3600,
    [double]$OthersLimit = 12,   # percent of the whole processor used by everything but the game, in one sample
    [int]$PollutedPercent = 3    # percent of busy samples a clean run may have
)
$ErrorActionPreference = 'Stop'
# Names of compilers, linkers and build drivers. The drivers that stay resident without work (daemons) count only while they use the processor.
$compilers = 'cl', 'c1', 'c1xx', 'c2', 'link', 'lib', 'clang', 'clang++', 'clang-cl', 'lld-link', 'gcc', 'g++', 'cc1', 'cc1plus', 'ld', 'rustc', 'rust-lld', 'cargo', 'ninja', 'cmake', 'make', 'nmake', 'jom',
    'msbuild', 'ml64', 'nasm', 'go', 'compile', 'javac', 'csc', 'vbcscompiler', 'glslc', 'glslangvalidator', 'dxc', 'fxc', 'nvcc', 'cicc', 'ptxas', 'swiftc', 'zig', 'tsc', 'esbuild', 'ctest',
    # Android: Gradle, the Kotlin compiler and D8/R8 run inside java; the rest are the SDK's, the NDK's and Flutter's own tools and the emulator.
    'java', 'aapt', 'aapt2', 'aidl', 'zipalign', 'apksigner', 'llvm-strip', 'llvm-ar', 'ndk-build', 'gen_snapshot', 'dart', 'dartvm', 'dartaotruntime', 'flutter', 'emulator', 'qemu-system-x86_64', 'node'
$daemons = 'java', 'node', 'python', 'pythonw', 'dotnet', 'msbuild', 'vbcscompiler', 'cargo', 'cmake', 'ninja', 'make', 'esbuild', 'ctest', 'go', 'aapt2', 'dart', 'dartvm', 'dartaotruntime', 'emulator', 'qemu-system-x86_64'
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class SystemClock { [DllImport("kernel32.dll")] public static extern bool GetSystemTimes(out long idle, out long kernel, out long user); }
"@
$cores = [Environment]::ProcessorCount
$script:last = $null
function Get-Sample {
    $idle = $kernel = $user = [long]0
    [void][SystemClock]::GetSystemTimes([ref]$idle, [ref]$kernel, [ref]$user)
    $now = @{ Time = [DateTime]::UtcNow; Idle = $idle; Total = $kernel + $user; Cpu = @{} }  # kernel time includes the idle time
    $names = @{}
    foreach ($process in [Diagnostics.Process]::GetProcesses()) {
        $names[$process.Id] = $process.ProcessName.ToLowerInvariant()
        try { $now.Cpu[$process.Id] = $process.TotalProcessorTime.TotalSeconds } catch { }  # a protected process
        $process.Dispose()
    }
    $previous = $script:last
    $script:last = $now
    if (!$previous) { return $null }
    $seconds = ($now.Time - $previous.Time).TotalSeconds
    $all = 100.0 * (1 - ($now.Idle - $previous.Idle) / [Math]::Max(1, $now.Total - $previous.Total))
    $ours = 0.0
    $games = 0
    $found = @()
    foreach ($id in $names.Keys) {
        $name = $names[$id]
        $before = if ($previous.Cpu.ContainsKey($id)) { $previous.Cpu[$id] } else { 0 }
        $busy = if ($previous.Cpu.ContainsKey($id) -and $now.Cpu.ContainsKey($id)) { ($now.Cpu[$id] - $before) / $seconds } else { 0 }  # in cores
        if ($name -like 'gt4*' -or $id -eq $PID) { if ($id -ne $PID) { $games++ }; $ours += 100.0 * $busy / $cores; continue }
        $isCompiler = $compilers -contains $name
        $isDaemon = $daemons -contains $name
        if (($isCompiler -and !$isDaemon) -or ($isDaemon -and $busy -gt 0.3)) { $found += '{0}({1:N1})' -f $name, $busy }
    }
    $others = [Math]::Max(0, $all - $ours)
    return @{ Others = $others; Compilers = @($found | Sort-Object); Games = $games; Busy = ($found.Count -gt 0 -or $others -gt $OthersLimit) }
}
function Format-Sample($sample) { '{0:HH:mm:ss} others={1:N0}% games={2} {3}' -f (Get-Date), $sample.Others, $sample.Games, ($sample.Compilers -join ' ') }

[void](Get-Sample)
if ($Wait) {
    $end = (Get-Date).AddSeconds($TimeoutSeconds)
    $quiet = 0
    $said = [DateTime]::MinValue
    while ((Get-Date) -lt $end) {
        Start-Sleep -Milliseconds 1000
        $sample = Get-Sample
        if ($sample.Busy -or $sample.Games) {  # a game of ours still running is no quiet PC either
            $quiet = 0
            if (((Get-Date) - $said).TotalSeconds -gt 30) { "waiting: $(Format-Sample $sample)"; $said = Get-Date }
        }
        elseif (++$quiet -ge $QuietSeconds) { "quiet for $QuietSeconds s"; exit 0 }
    }
    "still busy after $TimeoutSeconds s"
    exit 1
}
if (!$Log -or !$StopFile) { throw 'give -Wait, or -Log and -StopFile' }
$lines = [Collections.Generic.List[string]]::new()
$samples = 0; $busySamples = 0; $worst = 0.0; $seen = @{}
$end = (Get-Date).AddSeconds($MaxSeconds)
while (!(Test-Path -LiteralPath $StopFile) -and (Get-Date) -lt $end) {
    Start-Sleep -Milliseconds 1000
    $sample = Get-Sample
    $samples++
    $worst = [Math]::Max($worst, $sample.Others)
    if ($sample.Busy) {
        $busySamples++
        $lines.Add((Format-Sample $sample))
        foreach ($entry in $sample.Compilers) { $seen[$entry.Split('(')[0]] = $true }
    }
}
$polluted = $samples -eq 0 -or 100.0 * $busySamples / $samples -gt $PollutedPercent
$verdict = '{0}: {1} of {2} samples busy, others up to {3:N0}% of the processor, build tools: {4}' -f `
    $(if ($polluted) { 'POLLUTED' } else { 'CLEAN' }), $busySamples, $samples, $worst, $(if ($seen.Count) { ($seen.Keys | Sort-Object) -join ' ' } else { 'none' })
$lines.Add($verdict)
Set-Content -LiteralPath $Log -Value $lines
$verdict
exit [int]$polluted
