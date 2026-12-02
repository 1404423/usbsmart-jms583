# USBSmart for the JMicron JMS583 (USB-NVMe bridge): NVMe SMART while the disk stays mounted

This is a fork of [JoeMatt/usbsmart](https://github.com/JoeMatt/usbsmart) (MIT, base commit `0ef18e1`) with one addition: **NVMe SMART / Health through a JMicron JMS583 bridge (USB `152d:0562`)**, read from user space while the volume stays mounted. All credit for the driver design goes to the upstream author; the upstream README is below this folder's files unchanged.

**Status: works on one setup, not yet signed by anyone.** There is no signed build, so you need to sign it yourself (see "Sign it").

## What was built
| Piece | Change against upstream |
|---|---|
| `Driver/USBSmartDevice.cpp`, `.iig`, `USBSmartShared.h` | New command 6 `kUSBSmartNVMeSmartLog`: NVMe *Get Log Page*, log id 2 (SMART / Health), 512 bytes, through the JMicron framing of smartmontools `sntjmicron` (three `0xA1` transfers: the NVMe command out, the log in, the bridge's reply in). Sent with `UserSendCDB`. |
| Allowlist | The only NVMe payload that can leave the driver is Get Log Page, LID 2, NSID `0xFFFFFFFF`, every other word zero (`IsAllowedNVMePayload`); the three CDBs are checked byte by byte (`IsAllowedJMicronCDB`). The bridge's reply must carry the `NVMe` signature and status 0, otherwise no data is returned. Nothing is written to the drive. |
| `CLI/NVMe.swift`, `CLI/main.swift`, `CLI/Driver.swift` | `usbsmart <disk> --nvme` prints temperature, spare, % used, data units written, power-on hours, unsafe shutdowns, media errors. |
| `jms583/trim_personalities.py` | Upstream's `Info.plist` has 91 USB ids (listed as SATA bridges; `152d:0562` is among them, but this bridge is NVMe). The build keeps **only** `152d:0562`, so this driver cannot attach to any other disk. |
| `scripts/build-jms583.sh`, `scripts/sign-jms583.sh` | Reproducible unsigned build; signing helper. |

## Names (so that it does not collide with upstream)
| | Upstream | This fork |
|---|---|---|
| App | `USBSmart.app`, id `com.joemattiello.USBSmart` | `USBSmartJMS583.app`, id `io.github.1404423.usbsmart-jms583` |
| Driver bundle id | `com.joemattiello.USBSmart.driver` | `io.github.1404423.usbsmart-jms583.driver` |
| USB id the driver attaches to | 91 ids | **only `152d:0562`** |
| Command | `usbsmart` | `usbsmart` (same name; do not put both on your PATH) |
The upstream team id is removed from `project.yml`: bundle ids belong to the team that registers them, so you must build with your own `DEVELOPMENT_TEAM`. `packaging/`, `docs/` and `tests/` are upstream's release tooling for its own ids and were not adapted.

## Result on the author's drive (macOS 27.2, Apple silicon, Xcode 27.2 / DriverKit SDK 27.2)
- Drive: 2 TB NVMe SSD in a JMS583 enclosure, USB `152d:0562`; macOS mounts it over UAS.
- `usbsmart <disk> --nvme` while the volume was mounted: critical warning 0, 42 C, available spare 100 % (threshold 1 %), used 0 %, 23,455,528 data units written (about 12.0 TB), 8941 power-on hours, 93 unsafe shutdowns, 0 media errors. The same drive read with libusb (volume unmounted, Bulk-Only) a week earlier gave consistent numbers (11.6 TB, 8748 h).
- Re-test of the published release zip (`v0.5.1-jms583.1`, with the renamed bundle ids; SHA-256 checked after download, signed ad hoc with `scripts/sign-jms583.sh`, SIP off, 2026-12-02): activated, attached after re-plugging, `usbsmart <disk> --nvme` read the SMART log with the volume mounted (41 C, spare 100 %, used 0 %, 0 media errors; unsafe shutdowns unchanged at 93 because the volume was unmounted properly).
- So the vendor `0xA1` CDBs **do pass `UserSendCDB` on the UAS path** of this bridge, and no USB transport entitlement is needed (the driver sits above Apple's mass-storage driver, as upstream describes).
- Not tested: other JMS583 firmware or `152d:a583`, other macOS versions, ASMedia / Realtek NVMe bridges (they use other framings), the developer-signed path (profiles), long-term use, behaviour under heavy I/O (the volume was idle during the read).

## How the author ran it (free account, "Sign to Run Locally")
Apple DTS says a free account cannot get the DriverKit entitlements; locally one signs ad hoc and turns SIP off. That was enough here (AMFI untouched):
1. Recovery: `csrutil disable`, reboot; `systemextensionsctl developer on`.
2. `scripts/build-jms583.sh`, unzip, `scripts/sign-jms583.sh adhoc USBSmartJMS583.app`, copy to `/Applications`, open it, *Driver Setup* > activate, approve in System Settings > General > Login Items & Extensions > Driver Extensions.
3. Unmount the volume, unplug and re-plug the cable; the driver takes the disk (volume mounts again). `usbsmart` lists the disk, `usbsmart <disk> --nvme` reads it.
Turn SIP back on (`csrutil enable`) and Apple's driver returns; this ad-hoc build does not load with SIP on.

## Sign it
- **Paid Apple Developer team (recommended, untested here):** upstream says Xcode's automatic signing adds the needed entitlements to a development profile without a request to Apple. Build with your team (`DEVELOPMENT_TEAM=<id>` in `xcodebuild`, or `scripts/sign-jms583.sh team USBSmartJMS583.app "<identity>"` with profiles for the app and the dext), and notarize if you distribute. Distribution entitlements: see upstream `packaging/`.
- **Free account:** the ad-hoc route above (SIP off). Not something to do on a machine you do not control.

## Safety: read this first
- The driver **replaces Apple's disk driver for that disk**. Ordinary reads and writes still go through Apple's code (the kernel half is unchanged), but test with a drive whose data you can lose, or with a current backup, and stop other services that use the volume while you activate it.
- Do **not** use upstream's released DMG with this drive: its `bridges.json` lists `152d:0562` as a SATA bridge (an unverified entry) and it would send ATA commands to an NVMe bridge.
- Uninstall: deactivate the extension in System Settings (or delete the app and reboot); re-plug the disk.

## Build
`brew install xcodegen`, then `scripts/build-jms583.sh` (Xcode with the DriverKit SDK required). Output: `dist/USBSmart-jms583-unsigned.zip` and its SHA-256. A prebuilt unsigned zip is attached to the release; it will not run until you sign it.

License: MIT, as upstream (see `LICENSE`).
