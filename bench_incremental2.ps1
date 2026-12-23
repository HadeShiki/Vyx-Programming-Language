$ErrorActionPreference = "Stop"
$root = "C:\Users\Lunar\source\repos\Vyx"
$vyx = "$root\build\release\vyx.exe"
Push-Location $root

function Time-It($label, $block) {
    $best = 1e9
    for ($i = 0; $i -lt 7; $i++) {
        $m = Measure-Command { & $block }
        if ($m.TotalMilliseconds -lt $best) { $best = $m.TotalMilliseconds }
    }
    Write-Output ("$label : " + [math]::Round($best, 1) + " ms (best of 7)")
}

Get-ChildItem -Recurse -Include *.vxxcache, *.vxxmerged, *.tmp -ErrorAction SilentlyContinue | Remove-Item
Remove-Item bench_det.vxx -ErrorAction SilentlyContinue
Get-ChildItem -Recurse -Directory -Filter .vyx-cache -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force

Write-Output "=== Correctness (cold) ==="
$src1 = & $vyx run bench_det.vyx 2>&1 | Out-String
$src2 = & $vyx run bench_det.vyx 2>&1 | Out-String
Write-Output "run twice identical: $($src1.Trim() -eq $src2.Trim())"
& $vyx build bench_det.vyx -o bench_det.vxx | Out-Null
$bun = & $vyx run-bundle bench_det.vxx 2>&1 | Out-String
Write-Output "run(source) == run(bundle): $($src1.Trim() -eq $bun.Trim())"

Write-Output ""
Write-Output "=== Timing ==="
Time-It "build COLD (full recompile)" { & $vyx build bench_det.vyx -o bench_det.vxx }
Time-It "build WARM (merged cache)" { & $vyx build bench_det.vyx -o bench_det.vxx }
Time-It "run WARM" { & $vyx run bench_det.vyx }

Write-Output ""
Write-Output "=== Edit one stdlib file (recompile 1 of 4) ==="
Copy-Item stdlib\math.vyx $env:TEMP\m.bak
Add-Content -Path stdlib\math.vyx -Value "// edit"
Time-It "build after 1-file edit" { & $vyx build bench_det.vyx -o bench_det.vxx }
$afterEdit = & $vyx run bench_det.vyx 2>&1 | Out-String
Write-Output "still correct after edit: $($afterEdit.Trim() -eq $src1.Trim())"
Copy-Item $env:TEMP\m.bak stdlib\math.vyx -Force

Write-Output ""
Write-Output "=== Edit the MAIN file (recompile root) ==="
Add-Content -Path bench_det.vyx -Value "// edit"
Time-It "build after main edit" { & $vyx build bench_det.vyx -o bench_det.vxx }
Copy-Item bench_det.vyx $env:TEMP\bd.bak
(Get-Content bench_det.vyx | Select-Object -SkipLast 1) | Set-Content bench_det.vyx -NoNewline

Pop-Location
