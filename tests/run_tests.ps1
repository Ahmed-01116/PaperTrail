# run_tests.ps1 - Windows version of run_tests.sh.
# Runs every test script and compares its output with tests\expected\<name>.out.
# Only the "0 live" part of the allocation line is compared, because the
# allocation totals differ between compilers. The exit code is checked too:
# it must be 0 (a leak exits non-zero) unless expected\<name>.status says otherwise.
# Usage (from the project folder):
#   powershell -ExecutionPolicy Bypass -File tests\run_tests.ps1

Set-Location $PSScriptRoot
$bin = Join-Path $PSScriptRoot "..\papertrail.exe"
if (-not (Test-Path $bin)) {
    Write-Host "papertrail.exe not found in the project folder - build it first"
    exit 1
}

$pass = 0
$fail = 0
foreach ($t in Get-ChildItem -Filter *.txt) {
    $name = $t.BaseName
    $actual = @(& $bin $t.Name 2>&1 | ForEach-Object {
        "$_" -replace '^allocations: .* (\d+ live)$', 'allocations: $1'
    })
    $code = $LASTEXITCODE
    $want = 0
    if (Test-Path "expected\$name.status") { $want = [int](Get-Content "expected\$name.status" | Select-Object -First 1) }
    $expected = @(Get-Content "expected\$name.out")

    $a = ($actual -join "`n").TrimEnd()
    $e = ($expected -join "`n").TrimEnd()
    if ($a -ceq $e -and $code -eq $want) {
        $pass++
    } else {
        $fail++
        Write-Host "FAIL: $name"
        if ($code -ne $want) { Write-Host "  exit code $code, expected $want" }
        # show the first lines that differ
        $n = [Math]::Max($actual.Count, $expected.Count)
        $shown = 0
        for ($i = 0; $i -lt $n -and $shown -lt 5; $i++) {
            $x = if ($i -lt $expected.Count) { $expected[$i] } else { "<missing>" }
            $y = if ($i -lt $actual.Count) { $actual[$i] } else { "<missing>" }
            if ($x -cne $y) {
                Write-Host "  line $($i + 1)"
                Write-Host "    expected: $x"
                Write-Host "    got     : $y"
                $shown++
            }
        }
    }
}
Remove-Item fuzz_42.txt -ErrorAction SilentlyContinue
Write-Host "$pass passed, $fail failed"
if ($fail -gt 0) { exit 1 }
