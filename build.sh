#!/bin/sh
# Usage: ./build.sh super-mini|jc3248 [idf.py arguments, default: build]
# Needs ESP-IDF 5.5: . ~/esp/esp-idf/export.sh
set -e
cd "$(dirname "$0")"
board=$1
[ -f "boards/$board.defaults" ] || { echo "Usage: $0 super-mini|jc3248 [idf.py arguments]"; exit 1; }
shift
[ $# -gt 0 ] || set -- build
idf.py -B "build-$board" -D "SDKCONFIG=build-$board/sdkconfig" \
    -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;boards/$board.defaults" "$@"

# Updates over the network refuse a file without the name of the board here
bin="build-$board/igotek.bin"
[ ! -f "$bin" ] || [ "$(dd if="$bin" bs=1 skip=304 count=${#board} 2>/dev/null)" = "$board" ] ||
    { echo "$bin does not say which board it is for"; exit 1; }
