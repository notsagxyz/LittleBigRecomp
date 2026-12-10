#!/bin/sh
# Compila y ejecuta el runtime en PC. Uso: tools/run.sh [segundos] [nivel_log]
cd "$(dirname "$0")/.."
export PATH="$LOCALAPPDATA/Microsoft/WinGet/Links:$PATH"
cmake --build build/pc 2>&1 | grep -E "error|FAILED" && exit 1
cd build/pc
LBP_DUMP_FRAMES=1 timeout ${1:-20} ./lbp_runtime.exe --iso "${LBP_ISO:?definí LBP_ISO con la ruta de tu ISO}" --image ../../generated/image.bin --log ${2:-debug} > out.txt 2>&1
grep -a -E "FATAL|fallo" out.txt | head -14
