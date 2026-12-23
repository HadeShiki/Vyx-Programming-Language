$ErrorActionPreference = "Stop"
$root = "C:\Users\Lunar\source\repos\Vyx"
Push-Location $root
$vyx = "$root\build\release\vyx.exe"
$f = "$root\tests\stdlib_depth_test.vyx"
$out = "$root\bench_out.vxx"
function Time-It($label, $block) {
    $best = 1e9
    for ($i = 0; $i -lt 7; $i++) {
        $m = Measure-Command { & $block }
        if ($m.TotalMilliseconds -lt $best) { $best = $m.TotalMilliseconds }
    }
    Write-Output ("$label : " + [math]::Round($best, 1) + " ms (best of 7)")
}
Remove-Item *.vxx -ErrorAction SilentlyContinue
Time-It "build cold" { & $vyx build $f -o $out }
Time-It "check" { & $vyx check $f }
Time-It "run" { & $vyx run $f }
Time-It "build (warm cache, 2nd)" { & $vyx build $f -o $out }
Time-It "build (warm cache, 3rd)" { & $vyx build $f -o $out }
Pop-Location
