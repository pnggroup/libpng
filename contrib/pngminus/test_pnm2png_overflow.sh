#!/bin/sh
# Regression tests for oversized PNM dimensions in pnm2png.
#
# Both cases wrap the row size when it is computed in 32 bits, so a short row
# is allocated and the fill loop then writes past it.  The converter must
# reject each file with an ordinary error status.  A success status, a signal
# (status above 128) or a sanitizer report is a failure.

set -u

tmp=${TMPDIR:-/tmp}/pnm2png-overflow.$$
failed=0

trap 'rm -f "$tmp".*' 0 1 2 15

check_case()
{
    name=$1
    header=$2
    ppm="$tmp.$name.ppm"
    png="$tmp.$name.png"
    log="$tmp.$name.log"

    printf "$header" > "$ppm"
    dd if=/dev/zero bs=64 count=1 >> "$ppm" 2>/dev/null

    ./pnm2png "$ppm" "$png" > "$log" 2>&1
    status=$?

    if [ "$status" -eq 0 ]; then
        echo "FAIL: $name: oversized PNM accepted"
        failed=1
    elif [ "$status" -gt 128 ]; then
        echo "FAIL: $name: died on a signal ($status)"
        failed=1
    elif grep -q -e 'AddressSanitizer' -e 'runtime error' "$log"; then
        echo "FAIL: $name: sanitizer report"
        cat "$log"
        failed=1
    else
        echo "PASS: $name: rejected with status $status"
    fi
}

# 8-bit RGB: 1431655766 * 3 wraps to 2.
check_case 8bit 'P6\n1431655766 1\n255\n'

# 16-bit RGB: 2147483649 * 3 * 2 wraps to 6.
check_case 16bit 'P6\n2147483649 1\n65535\n'

exit $failed
