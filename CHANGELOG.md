# Changelog

What changes for those who use the driver.  The commits have the details, the measurements and the
names of those who wrote them.

## 10.5.0.0 - not released yet

### Before you update

- `bin/firmware` holds the open-source firmwares of the 88W8864 (7.2.240.39) and the 88W8964
  (9.3.240.7) in place of Marvell's.  Marvell's still work: [how to go back](README.md#go-back-to-marvells-or-compare).
- The module parameters are gone (`rate_adapt_mode`, `optimization_level`, `dwds_stamode`,
  `dump_hostcmd`, `feature`): the driver uses what were their default values.  So are the nl80211 vendor
  commands, which only set the beamforming mode.
- Some debugfs files are gone: `regrdwr`, `dfs_test`, `dfs_channel`, `dfs_radar`, `led_ctrl` and
  `fixed_rate`.  `iw set bitrates` takes over from the last one, on the 88W8864 with the open firmware
  only.
- The code for older kernels is gone.  The driver is built on Linux 6.18 and 7.3, and for OpenWrt 25.12.

### Added

- 802.11s mesh encrypted by the chip, on the 88W8864 and the 88W8964, with the open firmwares.  With
  Marvell's, an open mesh on the 88W8964.
- Airtime fairness, on the 88W8864 and the 88W8964: a slow client no longer holds back a fast one.
- CCMP-256, GCMP and GCMP-256 on the 88W8964, for WPA3-Enterprise 192-bit among others.
- With the open firmwares, beacons built by mac80211, and the fate of each frame given back to it.
- `iw set bitrates` on the 88W8864, with the open firmware.
- The MAC address and the band of a radio read from the standard properties of the device tree.  The
  older form is still read.
- `hostcmd_stats` in debugfs: what the firmware answered to each command.

### Fixed

- Radar channels: the detector stayed off on recent kernels, on every chip.  It is on, but its reception
  was not tried with a real radar.
- 88W8864: at 2.4 GHz, the client that opened its aggregation session first got most of the air.
- 88W8864: a stuck aggregation session is torn down again.
- 88W8964: frames sent in the clear when an access point started or when a key changed.
- 88W8964: protected management frames (802.11w), 4-address clients, group frames with TKIP, U-APSD.
- 88W8964: a TCP connection of the router itself could hang when its last segment was lost.
- 88W8964: a distant client got almost nothing for one to three seconds after it joined.
- Many memory errors, leaks and races, most of them in what the driver reads from the firmware, from
  the beacons and from debugfs.

### Known problems

The README lists [the limits](README.md#limits) and [what is left to do](README.md#to-do).  The first
one: a transmit power set with `iw` or LuCI changes nothing.

## 10.4.11.0 - August 2024

The last version before this file.  See the history of the repository.
