#!/bin/sh
# Makes the update for the Gotek from our FlashFloppy: flashfloppy-<version>.upd,
# and for a programmer, with the bootloader: flashfloppy-<chips>-<version>.hex
# Usage: installer/make_gotek.sh <FlashFloppy source> <work folder> <folder for the result>
# Needs: arm-none-eabi-gcc, srecord, and pip install crcmod intelhex
set -e
source=$(cd "$1" && pwd); mkdir -p "$2" "$3"; work=$(cd "$2" && pwd); to=$(cd "$3" && pwd)
version=$(git -C "$source" rev-parse --short=7 HEAD)
rm -f "$to"/flashfloppy-*.upd "$to"/flashfloppy-*.hex
for mcu in stm32f105 at32f435; do
    chips=at415-st105; [ $mcu = stm32f105 ] || chips=at435    # as FlashFloppy calls them
    for target in bootloader shugart; do
        make -C "$source" -j4 target O="$work" mcu=$mcu target=$target level=prod VER="$version" >"$work/log" 2>&1 ||
            { tail -20 "$work/log"; exit 1; }
    done
    python3 "$source/scripts/mk_update.py" new "$to/flashfloppy-$version.upd" \
        "$work/out/$mcu/prod/shugart/target.bin" $mcu
    cp "$work/out/$mcu/prod/shugart/target.hex" "$to/flashfloppy-$chips-$version.hex"
done
