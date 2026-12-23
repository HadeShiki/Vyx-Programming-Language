#!/usr/bin/env pwsh
param(
  [string]$File = "examples/hello.vyx",
  [int]$Iterations = 20
)
$exe = if (Test-Path "build/release/vyx.exe") { "build/release/vyx.exe" } else { "build/nogc/vyx.exe" }
$profile = $env:VYX_PROFILE_COMPILE
if (-not $profile) { $env:VYX_PROFILE_COMPILE = "1" }
$warm = $Iterations
$results = @()
for ($i = 0; $i -lt $Iterations; $i++) {
  $sw = [System.Diagnostics.Stopwatch]::StartNew()
  & $exe run $File 2>$null | Out-Null
  $sw.Stop()
  $results += $sw.Elapsed.TotalMilliseconds
}
$results = $results | Sort-Object
$median = $results[[int]($results.Length / 2)]
$best = $results[0]
Write-Output ("iterations={0} median={1:N1}ms best={2:N1}ms" -f $Iterations, $median, $best)
if ($profile) { Write-Output "set VYX_PROFILE_COMPILE=0 to disable profiling" }
