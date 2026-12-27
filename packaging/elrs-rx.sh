#!/bin/sh
# The ELRS page's receiver, as root (packaging/wsdr-pocket.sudoers lets the app run this one file, without arguments): the board's
# Wi-Fi chip in SDR mode, the receiver, and the Wi-Fi back when it has ended, however it ended.
# In: the binding phrase and then the end. Out: the lines of src/elrs_rx.cpp.
cd "$(dirname "$(readlink -f "$0")")" || exit 1
exec 9> /run/wsdr-pocket-elrs.lock
flock -w 20 9 || { echo "error it is running already"; exit 1; } # (one that is just ending takes some seconds)
trap '' INT TERM HUP PIPE
echo "state starting"
if out=$(./sdr-up.sh "$PWD" 2>&1); then
    ./elrs-rx
else
    echo "error $(echo "$out" | tail -n 1)"
fi
./sdr-down.sh > /dev/null 2>&1
