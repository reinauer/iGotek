#!/bin/sh
# Runs the real FlashFloppy firmware against iGotek's virtual stick.
# Needs: arm-none-eabi-gcc, and pip install crcmod intelhex unicorn pyelftools
# Usage: test/gotek/run.sh <FlashFloppy source> <stick_tool> <work folder>
set -e
here=$(cd "$(dirname "$0")" && pwd); source=$(cd "$1" && pwd); tool=$2; work=$3
mkdir -p "$work"
git -C "$source" archive HEAD | tar -x -C "$work"
# Newer compilers warn about code that is not ours
sed -i.bak 's/-Werror/-Wno-error/' "$work/Rules.mk"
for target in bootloader shugart; do
    make -C "$work" -j4 target mcu=stm32f105 target=$target level=prod VER=ig-test >"$work/log" 2>&1 ||
        { tail -20 "$work/log"; exit 1; }
done
PYTHONDONTWRITEBYTECODE=1 python3 "$here/test_link.py" "$source" "$work/out/stm32f105/prod/shugart" "$tool"
