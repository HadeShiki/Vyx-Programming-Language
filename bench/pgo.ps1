#!/usr/bin/env pwsh
param(
  [string]$File = "examples/hello.vyx",
  [int]$Iterations = 50
)
$build = "build/pgo"
if (-not (Test-Path "$build/vyx.exe")) {
  cmake -S . -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVYX_BUILD_PGO=ON
  cmake --build $build
}
$exe = "$build/vyx.exe"
Write-Output "1: instrumented run"
for ($i = 0; $i -lt $Iterations; $i++) { & $exe run $File 2>$null | Out-Null }
Write-Output "2: PGO build"
cmake -S . -B build/pgo_release -G Ninja -DCMAKE_BUILD_TYPE=Release -DVYX_BUILD_PGO=OFF -DCMAKE_CXX_FLAGS="-fprofile-use" -DCMAKE_EXE_LINKER_FLAGS="-fprofile-use"
if (-not (Test-Path "build/pgo_release/CMakeCache.txt")) {
  cmake --build build/pgo_release
}
Write-Output "done; merge profiles with llvm-profdata merge -sparse default.profraw -o default.profdata if available"
