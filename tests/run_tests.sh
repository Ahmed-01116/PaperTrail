#!/bin/sh
# Runs every test script and compares its output with tests/expected/<name>.out.
# The allocation counts differ between machines and compilers, so only the
# "0 live" part of the report line is compared.
# The program's exit status is checked too: it must be 0 (a leak exits
# non-zero), unless tests/expected/<name>.status holds another expected value.
# Use sh tests/run_tests.sh --update to regenerate the expected files.
cd "$(dirname "$0")" || exit 1
BIN=../papertrail
pass=0; fail=0
mkdir -p expected
for t in *.txt; do
    name=${t%.txt}
    raw=$($BIN "$t" 2>&1)
    status=$?
    actual=$(printf '%s\n' "$raw" | sed 's/^allocations: .* \([0-9]* live\)$/allocations: \1/')
    if [ "$1" = "--update" ]; then
        printf '%s\n' "$actual" > "expected/$name.out"
        if [ "$status" -ne 0 ]; then echo "$status" > "expected/$name.status"; else rm -f "expected/$name.status"; fi
        continue
    fi
    want=0
    [ -f "expected/$name.status" ] && want=$(cat "expected/$name.status")
    ok=1
    if ! printf '%s\n' "$actual" | diff -q - "expected/$name.out" > /dev/null; then ok=0; fi
    if [ "$status" -ne "$want" ]; then ok=0; fi
    if [ $ok -eq 1 ]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL: $name"
        [ "$status" -ne "$want" ] && echo "  exit status $status, expected $want"
        printf '%s\n' "$actual" | diff - "expected/$name.out" | head -10
    fi
done
rm -f fuzz_42.txt
[ "$1" = "--update" ] && { echo "expected outputs updated"; exit 0; }
echo "$pass passed, $fail failed"
[ $fail -eq 0 ]
