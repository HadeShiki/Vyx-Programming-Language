#!/usr/bin/env pwsh
param(
  [string]$File = "examples/hello.vyx",
  [int]$Iterations = 30
)
$root = (Get-Location).Path
$instr = "$root\build\pgo_instr"
$opt = "$root\build\pgo_opt"

if (-not (Test-Path "$instr\vyx.exe")) {
  cmake -S . -B $instr -G Ninja -DCMAKE_BUILD_TYPE=Release -DVYX_BUILD_PGO=ON
  cmake --build $instr
}
Write-Output "generating profiles (instrumented runs)"
for ($i = 0; $i -lt $Iterations; $i++) {
  & "$instr\vyx.exe" run $File 2>$null | Out-Null
}

if (-not (Test-Path "$opt\vyx.exe")) {
  cmake -S . -B $opt -G Ninja -DCMAKE_BUILD_TYPE=Release `
    -DVYX_BUILD_PGO=OFF `
    -DCMAKE_CXX_FLAGS="-fprofile-use -fprofile-dir=$instr" `
    -DCMAKE_EXE_LINKER_FLAGS="-fprofile-use -fprofile-dir=$instr"
  cmake --build $opt
}

$base = if (Test-Path "$root\build\release\vyx.exe") { "$root\build\release\vyx.exe" } else { $null }
$measure = {
  param($exe)
  $best = [double]::MaxValue
  for ($i = 0; $i -lt 10; $i++) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    & $exe run $File 2>$null | Out-Null
    $sw.Stop()
    if ($sw.Elapsed.TotalMilliseconds -lt $best) { $best = $sw.Elapsed.TotalMilliseconds }
  }
  return $best
}
$baseMs = if ($base) { & $measure $base } else { 0 }
$optMs = & $measure "$opt\vyx.exe"
Write-Output ("base={0:N1}ms pgo={1:N1}ms ratio={2:N1}x" -f $baseMs, $optMs, $(if ($baseMs -gt 0) { $baseMs / $optMs } else { 0 }))
