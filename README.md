# wsdr-pocket

A pocket spectrum receiver for the **M5Stack Cardputer Zero**: a Realtek RTL8812BU, RTL8812CU or
RTL8812EU USB Wi-Fi adapter, run as a raw-IQ receiver by [wifi-sdr](https://github.com/snokvist/wifi-sdr),
drawn straight to the 320×170 LCD.

- **Spectrum page:** spectrum and waterfall, tuned by Wi-Fi channel, with fixed gain or the chip's AGC
  and max hold. What the adapter itself sees stays visible: the 8822C/E centre notch in gapped spans
  and the 8812BU's centre dip on 2.4 GHz at 10 MS/s and up are shaded and labelled, not hidden.
- **Band map:** sweeps all of 2.4 GHz or 5 GHz (5080–6165 MHz) and stacks one row per sweep, under a
  trace of the latest sweep. A cursor picks a frequency; Tab opens the spectrum page there.
- **ELRS page:** an ExpressLRS radio's sticks, link quality and level, heard by the board's **own Wi-Fi chip**, with no adapter ([below](#elrs)).
- **Receive only.** The app never transmits.

## What the Cardputer Zero can do (measured)

The Cardputer Zero (Raspberry Pi CM0) has one USB 2 port behind a hub. The adapter's sample stream
costs 8 bytes per sample, and this host carries about 41 MB/s of it. That gives:

| Span | How | On the Cardputer Zero |
|---|---|---|
| 2.5 MHz | continuous, in a 5 MHz channel | clean, about 13 % of one core; the channel filter keeps the floor 4.7 dB below a 20 MHz channel folded down |
| 5 MHz | continuous | **fails**: a bank ships in ~1694 µs against a 1618 µs budget. Packing samples on the chip cannot help: its CPU and USB DMA cannot share a ring bank (wifi-sdr FINDINGS "One master per ring bank") |
| 10 / 20 / 40 MHz | gapped (whole 8192-sample slices with gaps) | works; ~35 / 19 / 10 % of the time sampled |
| 80 MHz (8812BU) | gapped | ~5 % sampled, occasional restarts |

So the app offers 2.5 MHz continuous and the gapped spans. A gapped span only runs when you pick it
(S on the spectrum page, Enter on the band map). The cap is the launcher's `--max-cont-msps 2.5`
(`packaging/run-wsdr-pocket`); run directly, the app offers what the adapter streams. The band map
sweeps with wifi-sdr's `Receiver::sweep` (200 ms per step, a 30 ms idle gap between steps against the
8812BU's RX-DMA stalls). A 5 GHz sweep in 40 MHz gapped slices takes about 9 s, and 2.4 GHz about 1 s.

## Keys

| Key | Spectrum | Band map |
|---|---|---|
| `Z` / `C` (Fn: ← →) | tune one channel (Shift: ×4) | move the cursor |
| `F` / `X` (Fn: ↑ ↓) | gain ±2 dB (Shift: 6 dB) | |
| `S` | next span | next slice span |
| `Enter` | | start / stop the sweep |
| `G` | chip AGC / fixed gain | |
| `P` | max hold | max hold over sweeps |
| `B` | 2.4 / 5 GHz | 2.4 / 5 GHz |
| `H` | key help | |
| `E` | ELRS page | ELRS page |
| `Tab` | band map | spectrum (at the cursor) |
| `Fn`+`P` | screenshot to `~/wsdr-pocket-*.png` | same |
| `Esc` twice | exit | exit |

## ELRS

`E`, on any page, turns the Cardputer Zero's own Wi-Fi chip (a CYW43439) into a receiver and follows an ExpressLRS radio through its hops: both
sticks, how many of its packets arrive, how strong it is. `Tab` goes back. The board has **no Wi-Fi** while the page shows; it is back some seconds after. An adapter that is plugged in rests meanwhile, and takes its 5 s to open again.

- **ExpressLRS 3.x, 2.4 GHz, 50 Hz** packet rate; nothing else yet. Nothing is sent back, so the radio shows no telemetry.
- It needs the **binding phrase**: typed on the page the first time (`P` changes it), and kept in `~/.config/wsdr-pocket/elrs-phrase`, readable by you alone.
- It finds the radio within some seconds: it waits for a sync packet, which a 50 Hz link sends on one channel every 3.2 s.
- **Take the battery out of everything bound to the radio first.** The page only listens, but the radio is on.
- The level is an estimate, good to some 5 dB. How far it hears has not been tried.

The receiver, `elrs-rx`, is a program of its own that runs as root through one sudo rule (`packaging/elrs-rx.sh`, no arguments); the app has no more
rights than before. The decoder and the hop follower are [fpvNOW](https://github.com/snokvist/fpvNOW)'s, as a submodule; the radio is waybeam-sdr's `cypress/`.

To install it, put these beside `install.sh` before running it: `elrs-rx` (this build), waybeam-sdr's `cypress/tools/*`, and `brcmfmac.ko` and `brcmfmac-cyw.ko`
from its `cypress/driver/build.sh`. The two modules fit one kernel version only: after a kernel update the page says so, and they have to be built again.

## As a fleet node

When the board runs the `wsdr-node` service (wsdr-studio's `docs/NODE.md`), which lends its adapters to a
wsdr-studio hub, the app opens on a **Fleet node** page instead of the radio. The page shows the node's hub,
its adapters and how the link stands. To pair the node with a hub, first press **Add a node** in the
studio's Fleet view, then press **Enter** here. The app shows the code in large digits; press **Pair** in
the studio if it shows the same code. The page reads the node's local API
(`GET http://127.0.0.1:8073/api/node`). It starts pairing with the node's pair token
(`/run/wsdr-node/pair-token`), which members of `plugdev`, such as `pi`, can read. `--radio` opens the
radio anyway.

The app switches between the two modes itself. On the node page, **Tab** then **Enter** stops the node and
opens the radio. On the radio's pages, **N** twice closes the radio and starts the node. Either way the
choice lasts: the app runs `systemctl disable --now wsdr-node` or `enable --now`, through the sudo rule
that `install.sh` adds.

## Build

The device itself is too small to build devourer, so build on a desktop and copy the binary over.

```sh
git clone https://github.com/snokvist/wsdr-pocket && cd wsdr-pocket
git submodule update --init && git -C external/wifi-sdr submodule update --init external/devourer
cmake -S . -B build && cmake --build build -j                    # native (a desktop with a framebuffer)
```

Cross-building for the Cardputer Zero (Debian 13, arm64, glibc 2.41) needs `g++-aarch64-linux-gnu`,
`binutils-mipsel-linux-gnu` (the adapter's on-chip programs), and an arm64 sysroot holding the
device's `libusb-1.0.so.0`, `libudev.so.1`, `libfftw3f.so.3` and their headers, with pkg-config files.
Link libstdc++ statically (`-static-libstdc++ -static-libgcc`). If the host's glibc is newer than the
device's, check `aarch64-linux-gnu-objdump -T wsdr-pocket | grep GLIBC_`. Pin any symbol above 2.41 to
its baseline version with a `-Wl,--wrap=` shim; `remainder` and `log10f` needed it with glibc 2.43.

## Install on the Cardputer Zero

```sh
scp build-arm64/wsdr-pocket packaging/* pi@cardputer:/tmp/wsdr-pocket/
ssh pi@cardputer 'sudo /tmp/wsdr-pocket/install.sh'          # --remove takes it out again
```

The installer puts **Wi-Fi SDR** in the launcher (`/usr/share/APPLaunch`). While the app runs it owns
the LCD and the keyboard: it pauses the launcher (which draws to the same framebuffer), and when the app
ends, however it ends, a small watchdog process (`pocket-lease`) puts the launcher's screen back and lets
it run again. It also installs the udev
rule that lets the launcher's user (`pi`, in `plugdev`) open the adapter without root, and a sudo rule
(`/etc/sudoers.d/wsdr-pocket`) that allows only `systemctl enable --now wsdr-node` and
`systemctl disable --now wsdr-node`, so the app can turn fleet node mode on and off. Plug the
adapter into the USB-A port. The app takes the adapter over from the kernel's rtw88 driver while it
runs.

For testing over SSH, `--keys FIFO` makes the app read key names from a FIFO (`left`, `shift+right`,
`s`, `enter`, `tab`, `shot`, `q`, ...).

## Licence

GPL-2.0-only (it links wifi-sdr, devourer and fpvNOW's ExpressLRS decoder, all GPL-2.0). `src/dsp.*` is wsdr-studio's spectrum
DSP, used unchanged. `src/font_data.h` holds the printable ASCII glyphs of the Terminus font
(© Dimitar Zhekov, SIL Open Font License 1.1), made with `tools/psf2h.py`. This app shares no code
with zerosdr (GPL-3.0); it was only a reference for what a handheld SDR on this device looks like.
