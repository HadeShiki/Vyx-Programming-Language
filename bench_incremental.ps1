$ErrorActionPreference = "Stop"
$root = "C:\Users\Lunar\source\repos\Vyx"
$vyx = "$root\build\release\vyx.exe"
Push-Location $root

function Time-It($label, $block) {
    $best = 1e9
    for ($i = 0; $i -lt 5; $i++) {
        $m = Measure-Command { & $block }
        if ($m.TotalMilliseconds -lt $best) { $best = $m.TotalMilliseconds }
    }
    Write-Output ("$label : " + [math]::Round($best, 1) + " ms (best of 5)")
}

Get-ChildItem -Recurse -Include *.vxxcache, *.vxxmerged, *.tmp -ErrorAction SilentlyContinue | Remove-Item
Remove-Item bench_all.vxx -ErrorAction SilentlyContinue

Write-Output "=== Correctness ==="
& $vyx build bench_all.vyx -o bench_all.vxx | Out-Null
$runSrc = & $vyx run bench_all.vyx 2>&1 | Out-String
$runBundle = & $vyx run-bundle bench_all.vxx 2>&1 | Out-String
$ok = $runSrc.Trim() -eq $runBundle.Trim()
Write-Output "run(source) == run(bundle): $ok"
if (-not $ok) { Write-Output "SRC: $runSrc"; Write-Output "BUNDLE: $runBundle" }

Write-Output ""
Write-Output "=== Timing (bench_all: 1 file + 8 stdlib imports) ==="
Time-It "build COLD (full)" { & $vyx build bench_all.vyx -o bench_all.vxx }
Time-It "build WARM (merged cache)" { & $vyx build bench_all.vyx -o bench_all.vxx }
Time-It "run WARM" { & $vyx run bench_all.vyx }

Write-Output ""
Write-Output "=== Single stdlib file edit (recompile 1 of 9) ==="
Copy-Item stdlib\math.vyx $env:TEMP\math_backup.vyx
Add-Content -Path stdlib\math.vyx -Value "// touch"
Time-It "build after 1-file edit" { & $vyx build bench_all.vyx -o bench_all.vxx }
Copy-Item $env:TEMP\math_backup.vyx stdlib\math.vyx -Force

Pop-Location
