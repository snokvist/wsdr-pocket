#!/bin/sh
# The ELRS page's receiver, as root (packaging/wsdr-pocket.sudoers lets the app run this one file, without arguments): the board's
# Wi-Fi chip in SDR mode, the receiver, and the Wi-Fi back when it has ended, however it ended.
# In: the binding phrase and then the end. Out: the lines of src/elrs_rx.cpp; after them "wifi TEXT" if the Wi-Fi did not come back.
cd "$(dirname "$(readlink -f "$0")")" || exit 1
trap '' INT TERM HUP PIPE
exec 9> /run/wsdr-pocket-elrs.lock
flock -w 20 9 || { echo "error it is running already"; exit 1; } # (one that is just ending takes some seconds)
./elrs-rx --wanted || exit 0 # (the page was left while this waited)
echo "state starting"
if out=$(./sdr-up.sh "$PWD" 2>&1); then
    ./elrs-rx
else
    echo "error $(echo "$out" | tail -n 1)"
    # refused before it touched anything (modules for another kernel, say): the Wi-Fi is as it was, leave it alone
    ls /sys/kernel/debug/ieee80211/phy*/wsdr_ops > /dev/null 2>&1 || ! ls -d /sys/bus/sdio/drivers/brcmfmac/*/net/* > /dev/null 2>&1 || exit 0
fi
out=$(./sdr-down.sh 2>&1) || echo "wifi $(echo "$out" | tail -n 1)"
