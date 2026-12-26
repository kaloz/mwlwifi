# mwlwifi

Linux mac80211 driver for Marvell's 802.11ac chips 88W8864, 88W8964, 88W8897 and 88W8997 on PCIe.
The first two are the main radios of the Linksys WRT1200AC, WRT1900AC, WRT1900ACS, WRT3200ACM and
WRT32X.

This driver is made for the [open-source firmwares](#the-two-open-firmwares) of the 88W8864
([88w8864-open](https://github.com/jbsky/88w8864-open)) and the 88W8964
([88w8964-open](https://github.com/jbsky/88w8964-open)), and takes Marvell's too.  It stands on the
work of [Rosen Penev](https://github.com/neheb/mwlwifi), who wrote most of its commits, and holds the
fixes that others proposed to [kaloz/mwlwifi](https://github.com/kaloz/mwlwifi), each with its author.

> **On a WRT1900AC, keep a way back:** this branch ran on a v1 for less than two hours at a time,
> after a warm restart: encrypted meshes, access point, 5 GHz client and airtime fairness worked.  A
> start after a power cut, Marvell's firmware and radar channels are still to be tried there with this
> revision.  On a v2, one user ran each radio as an access point, ten minutes of traffic each, without
> trouble.  It was tested at length on a WRT3200ACM.

## What works on which chip

| | 88W8864 | 88W8964 | 88W8897 | 88W8997 |
|---|---|---|---|---|
| Routers in OpenWrt | WRT1200AC, WRT1900AC v1 and v2, WRT1900ACS | WRT3200ACM, WRT32X | none | none |
| Firmware | the [open one](#the-two-open-firmwares), or Marvell's | the [open one](#the-two-open-firmwares), or Marvell's | Marvell's | Marvell's |
| 802.11s mesh, encrypted by the chip | **mesh ready** with the open firmware | **mesh ready** with the open firmware | no | never tried |
| Access points, client, WDS | yes | yes | never tried | never tried |
| Widest channel | 80 MHz | 160 MHz | 80 MHz | 80 MHz |
| Encrypted by the chip | WEP, TKIP, CCMP | WEP, TKIP, CCMP, CCMP-256, GCMP, GCMP-256 | WEP, TKIP, CCMP | WEP, TKIP, CCMP |
| Beacons built by mac80211 | with the open firmware | with the open firmware | no | no |
| Airtime fairness between clients | yes | yes | no | no |
| Radar channels (DFS) | detector on, never tried | detector on, [no real radar to prove it](#limits) | never tried | never tried |
| MU-MIMO | no | works, [not turned on](#limits) | never tried | never tried |

"Never tried" means that nobody working on this branch owns the chip: the code is compiled, nothing
more.

### Limits

**All chips.**  A radio has one channel at a time: its access points, its meshes and its client
share it.  A radio takes 16 interfaces, of which at most four meshes and one client.  TKIP is held
to 54 Mbit/s by the 802.11n standard, and deprecated.  The transmit power comes from the calibration
data of the router or from its device tree: a setting made with `iw` or LuCI changes nothing.

**88W8864.**  The firmware in this tree is the open one.  Marvell's still works, without the mesh: see
[how to go back to it](#go-back-to-marvells-or-compare).  An open firmware older than 7.2.240.14 is
refused.  No 160 MHz and no MU-MIMO.

**88W8964.**  The firmware in this tree is the open one here too, and
[Marvell's still works](#go-back-to-marvells-or-compare).  With Marvell's, a mesh works without
encryption only: that firmware takes the group frames of a mesh peer for those of a foreign network
and does not decrypt them.  With the open one a radio takes up to 18 mesh peers; its clients use the
same places, so that a radio with many clients takes fewer.  With both firmwares:

- an interface added while others are in use may stop their reception until they start again: seen now
  and then with an address of the router's own range, as OpenWrt gives them, always with a foreign one;
- the RTS threshold has no effect on aggregates, and the 5 GHz radio does not work with a single
  antenna;
- MU-MIMO is not turned on.  The firmware can send to two clients at once, and does with two that
  decode it.  Measured with a group made by hand: 0 to 9 % more with one stream per client, 13 % less
  with two and one, and the firmware refuses a group of clients with more.  A client that announces
  MU-MIMO without decoding it (seen with a MediaTek MT7986) receives nothing once in a group;
- radar detection: the detector is on by itself on radar channels, and an access point leaves its
  channel when it reports a radar.  This was shown with pulses written where the chip notes the ones
  it receives: the test bench has no radar, reception by the antenna is not proven.

With Marvell's firmware, renewing the pairwise key of a client (`wpa_ptk_rekey`, off by default)
stops its traffic; the open one corrects that.

**88W8897.**  Marvell's firmware only.  A mesh interface is refused.

**88W8997.**  Marvell's firmware only.  The driver accepts a mesh interface, as it always has.

### To do

On both chips, a transmit power that can be lowered, never above the calibration of the router.

On the 88W8964:

- an interface added must not stop the reception of the others;
- beacons skipped at 2.4 GHz while the radio sends at full speed: 10 to 20 % of them;
- the RTS threshold on aggregates, and a single antenna at 5 GHz;
- TDLS, never tried.

On the 88W8864:

- a mesh that sometimes passes no traffic for some minutes after a start, although its link is up;
- a client that left without a word is never removed;
- group frames sometimes sent before the beacon that announces them;
- the real airtime of each frame reported by the open firmware: the driver works it out today, and a
  slow client still gets some more than its share at 5 GHz.

Not planned: MU-MIMO, for the reasons above, and a faster TKIP.

## The two open firmwares

The 88W8864 and the 88W8964 each have an open-source firmware (GPL-2.0), that anyone can read, build
(`make`) and change.  A pipeline builds them on every push and checks the image bit for bit.

| | 88W8864 | 88W8964 |
|---|---|---|
| Source | [88w8864-open](https://github.com/jbsky/88w8864-open), 7.2.240.x | [88w8964-open](https://github.com/jbsky/88w8964-open), 9.3.240.x |
| Routers | WRT1200AC, WRT1900AC, WRT1900ACS | WRT3200ACM, WRT32X |
| What it brings | a mesh encrypted by the chip; beacons and power save of the clients by mac80211; the fate of each frame given back to mac80211 | a mesh encrypted by the chip; beacons by mac80211; the fate of each frame given back to mac80211; traffic goes on when a pairwise key is renewed |
| Still Marvell's | tables of the hardware | tables of the hardware, and the microcode of the radio, which the build reads from Marvell's file |
| In this tree | `bin/firmware/88W8864.bin`, 7.2.240.39 | `bin/firmware/88W8964.bin`, 9.3.240.7 |

The driver finds out by itself which one it runs:

```sh
dmesg | grep -E 'firmware version|beacons built'
```

To change the firmware, replace `/lib/firmware/mwlwifi/88W8x64.bin`, then switch the router off and
on again: a reboot does not reset the radios.

### Go back to Marvell's, or compare

The driver takes both.  Marvell's, 7.2.9.27 for the 88W8864 and 9.3.2.12 for the 88W8964, are in the
original driver:

```sh
f=88W8964.bin	# 88W8864.bin on a WRT1200AC, WRT1900AC or WRT1900ACS
cd /lib/firmware/mwlwifi && cp $f /root/open-$f &&
wget -O $f https://github.com/kaloz/mwlwifi/raw/50ffca0/bin/firmware/$f && sync
```

Then switch the router off and on again.  `dmesg | grep 'beacons built'` now says `by the firmware`.
A mesh interface no longer starts on an 88W8864; on an 88W8964 it works without encryption only.  To
return to the open one, copy the file back.

## Install

What changed since the last version: [CHANGELOG.md](CHANGELOG.md).

Ready-made OpenWrt packages, with the way back to OpenWrt's own:
[openwrt-mwlwifi](https://github.com/jbsky/openwrt-mwlwifi).

To build this tree, see [docs/OPENWRT.md](docs/OPENWRT.md).  On a PC with Ubuntu or Linux Mint,
where nobody has tried it with a card yet: [docs/LINUX.md](docs/LINUX.md).

## Configure

### A mesh in OpenWrt

The `wpad-basic` package that OpenWrt installs has no mesh.  Replace it with `wpad-mesh-mbedtls`, then
in `/etc/config/wireless`:

```
config wifi-iface 'mesh0'
	option device 'radio0'
	option network 'lan'
	option mode 'mesh'
	option mesh_id 'my-mesh'
	option encryption 'sae'
	option key 'a long passphrase'
```

All the nodes need the same `mesh_id`, key, channel and width.

A mesh works on a radar (DFS) channel too, after the 60 seconds of listening, but prefer channels 36 to
48, which need none.  A channel switch asked on one node is announced and the others follow (tried
with an ath10k neighbour, both ways).  After a radar it is different: with European rules the new
channel may be one that needs listening first, and such a switch cannot be announced.  The node leaves
alone.  OpenWrt picks the same new channel on every node of a mesh, so that the nodes that heard the
radar meet again there; one that did not hear it stays behind.

### Country and DFS on the WRT3200ACM and WRT32X

160 MHz always takes radar (DFS) channels: 36 to 64, or 100 to 128.  The network appears after the
router has listened for radars, 60 seconds on the first ones and up to ten minutes on the others, and
the client has to know 160 MHz too.  WPA2 and WPA3 both work with it.  When it does not start, look at
the country first.

These routers carry their region in their calibration data.  The driver sets the country from it and
refuses another one.  Their third radio belongs to another driver, mwifiex, and may ask for another
country: the two then disagree, Linux keeps no radar rules, and no access point starts on a DFS
channel, so nothing at 160 MHz either.  `iw reg get` shows it: `country 98: DFS-UNSET`.  Give the
third radio the same country, in `/etc/modules.d/mwifiex-sdio`, then reboot:

```
mwifiex reg_alpha2=FR
mwifiex_sdio
```

`FR` is for a router whose region code is 30, as the European ones.  The country has to be the one the
driver took from the router, even where you live in another country of the same region.  `dmesg | grep
'region code'` gives the code: 10 is `US`, 20 `CA`, 30 and 32 `FR`, 31 `ES`, 40 `JP`, 80 `TW`, 81 `AU`,
90 `CN`.  When `iw reg get` already shows that country, there is nothing to do.

### Ciphers

With TKIP and WEP the 802.11n and 802.11ac rates are not used.  Choose CCMP (AES) or better.

### Device tree

The properties go in the node of the PCI device, a child of the PCIe port with a matching `reg`:

```dts
&pcie1 {
	wifi@0,0 {
		reg = <0x0000 0 0 0 0>;
		ieee80211-freq-limit = <4900000 5900000>;
		marvell,chainmask = <4 4>;

		marvell,powertable {
			r0 {
				country = "AU";
				table = <...>;
			};
			r1 {
				regdomain = "ETSI";
				table = <...>;
			};
			r2 {
				table = <...>;
			};
		};
	};
};
```

| Property | Use |
|---|---|
| `ieee80211-freq-limit` | the band of the radio, in kHz: 5 GHz here, `<2400000 2500000>` for 2.4 GHz; a band left without channels is not registered |
| `marvell,chainmask` | antennas for transmission and reception, 4 and 4 by default; the WRT1200AC needs 2 and 2 |
| `marvell,powertable` | power tables, for the older devices that have none in their calibration data |

The first power table whose `country` or `regdomain` (FCC, ETSI or JP) matches is used, one without
either when nothing matches: put the countries before the regions.  An entry is
`<channel setcap power[16] cdd txantenna2>`.  The line `power table loaded from dts` of the file
`info`, [below](#look-inside), tells whether the device takes such a table.

The older form is still read: a node `mwlwifi` without `reg`, with `marvell,2ghz` or `marvell,5ghz` to
disable a band, and the power tables as properties of `marvell,powertable` (`FCC`, `ETSI` or a country
code).

## Look inside

Each radio has a directory `/sys/kernel/debug/ieee80211/phy*/mwlwifi/`:

| File | Content |
|---|---|
| `info` | driver, firmware, calibration data, antennas |
| `hostcmd_stats` | the commands sent to the firmware, those it refused and those it did not answer |
| `vif`, `sta`, `ampdu` | interfaces, stations and aggregation sessions |
| `tx_status`, `rx_status` | state of the queues, counters of reception |
| `ratetable`, `tx_hist`, `ba_hist` | rates tried and used, losses in the aggregates |
| `thermal` | temperature of the chip, in tenths of a degree on an 88W8964 (`sensors` reads it as `mwlwifi_hwmon`) |

A monitor interface shows what is on the air:

```sh
iw phy phy0 interface add mon0 type monitor
ip link set mon0 up
tcpdump -i mon0 -n
```

## Report a problem

Give the router, the version of OpenWrt, what you tried, and the output of

```sh
dmesg | grep -E 'mwlwifi|ieee80211 phy'
cat /sys/kernel/debug/ieee80211/phy*/mwlwifi/hostcmd_stats
```

## Thanks

To **Rosen Penev**, on whose branch this one is built.

To **David Lin**, who wrote this driver at Marvell and published it, with **Jinhua**; and to **Imre Kaloz**,
who has hosted and maintained it since.

To everyone whose code is in it.

[![Contributors](https://contrib.rocks/image?repo=kaloz/mwlwifi)](https://github.com/kaloz/mwlwifi/graphs/contributors)

To those who tested this driver or the open firmware, or kept asking for a mesh.

<!-- testers -->
<p>
<a href="https://github.com/stklcode"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/12963621&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Stefan Kalscheuer" title="Stefan Kalscheuer"></a>
<a href="https://github.com/rauar"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/1025455&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Alex Rau" title="Alex Rau"></a>
<a href="https://github.com/dmascord"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/1801667&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Damien Mascord" title="Damien Mascord"></a>
<a href="https://github.com/mikysal78"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/7560278&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Michele Salerno" title="Michele Salerno"></a>
<a href="https://github.com/belzebub40k"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/915117&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="BELzEBUB" title="BELzEBUB"></a>
<a href="https://github.com/giig1967g"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/21318099&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Plebs" title="Plebs"></a>
<a href="https://github.com/olimpiumarius"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/34411358&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Oli" title="Oli"></a>
<a href="https://github.com/WildByDesign"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/26308319&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="WildByDesign" title="WildByDesign"></a>
<a href="https://github.com/alanramone"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/373343578&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="alanramone" title="alanramone"></a>
</p>
<!-- /testers -->

To all who report problems and answer questions, here and in OpenWrt.

And to **Claude** (Anthropic), with whom jbsky wrote the open firmwares and much of this branch.

## License

The driver is under the GNU General Public License, version 2: see the head of each file.  Marvell's
firmware images in `bin/firmware` come with their own terms, `bin/firmware/Marvell_license.txt`.
The two open firmwares are under the GPL-2.0; the tables of the hardware, and the microcode of the
radio in the image of the 88W8964, stay under Marvell's terms.
