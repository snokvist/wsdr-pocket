#!/bin/sh
# Install wsdr-pocket into the Cardputer Zero's launcher (run on the device, as root):
#   sudo ./install.sh [path/to/wsdr-pocket]      install or update
#   sudo ./install.sh --remove                   take it out again
# It installs the binary, the launcher entry and icon under /usr/share/APPLaunch, and the udev rule
# that lets the launcher's user (pi, in plugdev) open the adapter without root, and the sudo rule that lets
# the app turn fleet node mode (the wsdr-node service) on and off.
# With elrs-rx, the Wi-Fi driver's two modules and waybeam-sdr's cypress/tools beside this script (README, "ELRS"), the ELRS page too.
set -eu
here=$(dirname "$0")
A=/usr/share/APPLaunch
L=/usr/local/lib/wsdr-pocket
if [ "${1:-}" = "--remove" ]; then
    rm -f $A/bin/wsdr-pocket $A/bin/run-wsdr-pocket $A/applications/wsdr-pocket.desktop \
          $A/share/images/wsdr-pocket.png /etc/udev/rules.d/70-wsdr.rules /etc/sudoers.d/wsdr-pocket
    rm -rf $L
    udevadm control --reload
    echo "removed"
    exit 0
fi
bin=${1:-$here/wsdr-pocket}
install -m 755 "$bin" $A/bin/wsdr-pocket
install -m 755 "$here/run-wsdr-pocket" $A/bin/run-wsdr-pocket
install -m 644 "$here/wsdr-pocket.desktop" $A/applications/wsdr-pocket.desktop
install -m 644 "$here/wsdr-pocket.png" $A/share/images/wsdr-pocket.png
install -m 644 "$here/70-wsdr.rules" /etc/udev/rules.d/70-wsdr.rules
if [ -e "$here/elrs-rx" ]; then # (root runs these: nobody else may write them)
    install -d -m 755 $L
    install -m 755 "$here/elrs-rx" "$here/elrs-rx.sh" "$here/sdr-up.sh" "$here/sdr-down.sh" "$here/patch_fw.py" $L/
    install -m 644 "$here/chip.sh" $L/
    install -m 644 "$here/brcmfmac.ko" "$here/brcmfmac-cyw.ko" $L/
fi
visudo -cqf "$here/wsdr-pocket.sudoers" # (a broken file in sudoers.d breaks sudo)
install -m 440 "$here/wsdr-pocket.sudoers" /etc/sudoers.d/wsdr-pocket
udevadm control --reload
udevadm trigger --action=add --subsystem-match=usb --attr-match=idVendor=0bda || true
udevadm trigger --action=add --subsystem-match=usb --attr-match=idVendor=2357 || true
echo "installed: Wi-Fi SDR is in the launcher (replug the adapter if it was plugged in before)"
