# mwlwifi

Linux mac80211 driver for Marvell's 802.11ac chips 88W8864, 88W8964, 88W8897 and 88W8997 on PCIe.
The first two are the main radios of the Linksys WRT1200AC, WRT1900AC, WRT1900ACS, WRT3200ACM and
WRT32X.

> **This branch is a draft ([#434](https://github.com/kaloz/mwlwifi/pull/434)).  On a WRT1900AC
> there is a good chance that it does not work as it is:** this revision has not run on an 88W8864
> yet, the chip of the WRT1200AC, WRT1900AC and WRT1900ACS.  Earlier revisions have.

## What works on which chip

| | 88W8864 | 88W8964 | 88W8897 | 88W8997 |
|---|---|---|---|---|
| Routers in OpenWrt | WRT1200AC, WRT1900AC v1 and v2, WRT1900ACS | WRT3200ACM, WRT32X | none | none |
| Firmware | the [open one](#open-firmware), or Marvell's | Marvell's, or the [open one](#open-firmware) | Marvell's | Marvell's |
| 802.11s mesh, encrypted by the chip | **mesh ready** with the open firmware | **mesh ready** with the open firmware | no | never tried |
| Access points, client, WDS | yes | yes | never tried | never tried |
| Widest channel | 80 MHz | 160 MHz | 80 MHz | 80 MHz |
| Encrypted by the chip | WEP, TKIP, CCMP | WEP, TKIP, CCMP, CCMP-256, GCMP, GCMP-256 | WEP, TKIP, CCMP | WEP, TKIP, CCMP |
| Beacons built by mac80211 | with the open firmware | with the open firmware | no | no |

"Never tried" means that nobody working on this branch owns the chip: the code is compiled, nothing
more.

### Limits

**All chips.**  A radio has one channel at a time: its access points, its meshes and its client
share it.  A radio takes 16 interfaces, of which at most four meshes and one client.  TKIP is held
to 54 Mbit/s by the 802.11n standard, and deprecated.

**88W8864.**  The firmware in this tree is the open one.  Marvell's still works, without the mesh: see
[how to go back to it](#go-back-to-marvells-or-compare).  An open firmware older than 7.2.240.14 is
refused.  No 160 MHz and no MU-MIMO.

**88W8964.**  With Marvell's firmware, the one in this tree, a mesh interface is refused: that
firmware takes the group frames of a mesh peer for those of a foreign network.  With the open
one a radio takes up to 18 mesh peers; its clients use the same places, so that a radio with many
clients takes fewer.  With both firmwares:

- the transmit power comes from the calibration data of the router, a setting made with `iw` or LuCI
  changes nothing;
- an interface added while others are in use may stop their reception until they start again: seen now
  and then with an address of the router's own range, as OpenWrt gives them, always with a foreign one;
- the RTS threshold has no effect on aggregates, and the 5 GHz radio does not work with a single
  antenna;
- the number of antennas is the one of the device tree: `iw phy set antenna` is not supported;
- MU-MIMO is not turned on.  The firmware can send to two clients at once, and does with two that
  decode it.  Measured with a group made by hand: 0 to 9 % more with one stream per client, 13 % less
  with two and one, and the firmware refuses a group of clients with more.  A client that announces
  MU-MIMO without decoding it (seen with a MediaTek MT7986) receives nothing once in a group;
- radar detection: the detector is on by itself on radar channels, and an access point leaves its
  channel when it reports a radar.  This was shown with pulses written where the chip notes the ones
  it receives: the test bench has no radar, reception by the antenna is not proven.

With Marvell's firmware, renewing the pairwise key of a client (`wpa_ptk_rekey`, off by default)
stops its traffic; the open firmware corrects that from 9.3.240.6 on.

**88W8897.**  Marvell's firmware only.  A mesh interface is refused.

**88W8997.**  Marvell's firmware only.  The driver accepts a mesh interface, as it always has.

## Open firmware

The 88W8864 and the 88W8964 each have an open-source firmware (GPL-2.0), that anyone can read, build
and change:

| Chip | Source | In this tree |
|---|---|---|
| 88W8864 | [88w8864-open](https://github.com/jbsky/88w8864-open), 7.2.240.x | yes, `bin/firmware/88W8864.bin` |
| 88W8964 | [88w8964-open](https://github.com/jbsky/88w8964-open), 9.3.240.x | no, `bin/firmware/88W8964.bin` is Marvell's |

The driver finds out by itself which one it runs:

```sh
dmesg | grep -E 'firmware version|beacons built'
```

To change the firmware, replace `/lib/firmware/mwlwifi/88W8x64.bin`, then switch the router off and
on again: a reboot does not reset the radios.

### Go back to Marvell's, or compare

The driver takes both.  On an 88W8864, Marvell's 7.2.9.27 is in the original driver:

```sh
cd /lib/firmware/mwlwifi && cp 88W8864.bin /root/88W8864-open.bin &&
wget -O 88W8864.bin https://github.com/kaloz/mwlwifi/raw/50ffca0/bin/firmware/88W8864.bin && sync
```

Then switch the router off and on again.  `dmesg | grep 'beacons built'` now says `by the firmware`,
and a mesh interface does not start.  To return to the open one, copy the file back.

## Install

Ready-made OpenWrt packages, with the way back to OpenWrt's own:
[openwrt-mwlwifi](https://github.com/jbsky/openwrt-mwlwifi).

To build this tree, see [docs/OPENWRT.md](docs/OPENWRT.md).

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

These routers carry their region in their calibration data.  The driver sets the country from it and
refuses another one.  Their third radio belongs to another driver, mwifiex, and may ask for another
country: the two then disagree, Linux keeps no radar rules, and no access point starts on a DFS
channel.  `iw reg get` shows it: `country 98: DFS-UNSET`.  Give the third radio the same country, in
`/etc/modules.d/mwifiex-sdio`, then reboot:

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

In the PCIe node of the radio:

| Property | Use |
|---|---|
| `marvell,2ghz = <0>;` | no 2.4 GHz |
| `marvell,5ghz = <0>;` | no 5 GHz |
| `marvell,chainmask = <2 2>;` | antennas for transmission and reception, 4 and 4 by default; the WRT1200AC needs 2 and 2 |
| `marvell,powertable { ... };` | power table, for the older devices that have none in their calibration data |

## Look inside

Each radio has a directory `/sys/kernel/debug/ieee80211/phy*/mwlwifi/`:

| File | Content |
|---|---|
| `hostcmd_stats` | the commands sent to the firmware, those it refused and those it did not answer |
| `vif`, `sta`, `ampdu` | interfaces, stations and aggregation sessions |
| `tx_status`, `rx_status` | state of the queues, counters of reception |
| `tx_hist`, `ba_hist` | rates used, losses in the aggregates |

On an 88W8964 do not read `info` while the radio is in use: it stops the radio until the next power
cycle.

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

To **David Lin**, who wrote this driver at Marvell and published it, with **Jinhua**; and to **Imre Kaloz**,
who has hosted and maintained it since.

<p>
<a href="https://github.com/yuhhaurlin"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/4169364&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="David Lin" title="David Lin"></a>
<a href="https://github.com/zjhmarvell"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/37920266&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Jinhua" title="Jinhua"></a>
<a href="https://github.com/kaloz"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/7490166&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Imre Kaloz" title="Imre Kaloz"></a>
</p>

To everyone whose code is in it.

<p>
<a href="https://github.com/a-a-ron-t"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/30362351&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Aaron Thompson" title="Aaron Thompson"></a>
<a href="https://github.com/AjkayAlan"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/14236618&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Alan Kay" title="Alan Kay"></a>
<a href="https://github.com/ingamedeo"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/3995857&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Amedeo Baragiola" title="Amedeo Baragiola"></a>
<a href="https://github.com/andersk"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/26471&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Anders Kaseorg" title="Anders Kaseorg"></a>
<a href="https://github.com/pesa1234"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/6216993&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Andrea Pesaresi" title="Andrea Pesaresi"></a>
<a href="https://github.com/bmork"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/953872&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Bjørn Mork" title="Bjørn Mork"></a>
<a href="https://github.com/borkra"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/20702552&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Boris Krasnovskiy" title="Boris Krasnovskiy"></a>
<a href="https://github.com/gpiszczek"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/733317&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Grzegorz Piszczek" title="Grzegorz Piszczek"></a>
<a href="https://github.com/jeolives"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/13980564&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Jose Olivera" title="Jose Olivera"></a>
<a href="https://github.com/nhed"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/513759&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Nevo Hed" title="Nevo Hed"></a>
<a href="https://github.com/LGA1150"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/9155358&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Qingfang Deng" title="Qingfang Deng"></a>
<a href="https://github.com/seragh"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/22872241&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Ralph Sennhauser" title="Ralph Sennhauser"></a>
<a href="https://github.com/robimarko"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/1360816&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Robert Marko" title="Robert Marko"></a>
<a href="https://github.com/neheb"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/2918873&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Rosen Penev" title="Rosen Penev"></a>
<a href="https://github.com/schm0"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/34918286&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="schm0" title="schm0"></a>
<a href="https://github.com/BrainSlayer"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/7693971&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Sebastian Gottschall" title="Sebastian Gottschall"></a>
<a href="https://github.com/stklcode"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/12963621&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Stefan Kalscheuer" title="Stefan Kalscheuer"></a>
<a href="https://github.com/stuwilkins"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/1297941&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Stuart B. Wilkins" title="Stuart B. Wilkins"></a>
</p>

To everyone who proposed changes or published patches for it.

<p>
<a href="https://github.com/rauar"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/1025455&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Alex Rau" title="Alex Rau"></a>
<a href="https://github.com/Ansuel"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/20289090&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Christian Marangi" title="Christian Marangi"></a>
<a href="https://github.com/thagabe"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/4410726&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Gabe Rodriguez" title="Gabe Rodriguez"></a>
<a href="https://github.com/hauke"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/78494&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Hauke Mehrtens" title="Hauke Mehrtens"></a>
<a href="https://github.com/hdiniz"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/5448927&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Henrique" title="Henrique"></a>
<a href="https://github.com/leifdavisson"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/8397918&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Leif Davisson" title="Leif Davisson"></a>
<a href="https://github.com/luinix"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/832161&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Luis Rivas Vañó" title="Luis Rivas Vañó"></a>
<a href="https://github.com/mzaferyahsi"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/4150565&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="M. Zafer Yahsi" title="M. Zafer Yahsi"></a>
<a href="https://github.com/mmilburn"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/3363087&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Mark" title="Mark"></a>
<a href="https://github.com/iitalics"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/1772927&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Milo" title="Milo"></a>
<a href="https://github.com/patrikx3"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/4770180&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="patrikx3" title="patrikx3"></a>
<a href="https://github.com/notnyt"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/1365428&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Rob Mosher" title="Rob Mosher"></a>
<a href="https://github.com/TheBlackPitcher"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/15467947&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Robert Peerenboom" title="Robert Peerenboom"></a>
<a href="https://github.com/rmandrad"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/5370860&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Rudy Andram" title="Rudy Andram"></a>
<a href="https://github.com/mrkmrtns"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/17471530&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="TheHumanoid" title="TheHumanoid"></a>
<a href="https://github.com/tiagogaspar8"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/39808643&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Tiago Gaspar" title="Tiago Gaspar"></a>
</p>

To those who tested the open firmware or kept asking for a mesh.

<p>
<a href="https://github.com/stklcode"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/12963621&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Stefan Kalscheuer" title="Stefan Kalscheuer"></a>
<a href="https://github.com/rauar"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/1025455&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Alex Rau" title="Alex Rau"></a>
<a href="https://github.com/dmascord"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/1801667&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Damien Mascord" title="Damien Mascord"></a>
<a href="https://github.com/mikysal78"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/7560278&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="Michele Salerno" title="Michele Salerno"></a>
<a href="https://github.com/belzebub40k"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/915117&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="belzebub40k" title="belzebub40k"></a>
<a href="https://github.com/giig1967g"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/21318099&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="giig1967g" title="giig1967g"></a>
<a href="https://github.com/olimpiumarius"><img src="https://images.weserv.nl/?url=avatars.githubusercontent.com/u/34411358&amp;w=96&amp;h=96&amp;fit=cover&amp;mask=circle&amp;output=png" width="48" height="48" alt="olimpiumarius" title="olimpiumarius"></a>
</p>

And to all who report problems and answer questions, here and in OpenWrt.

## License

The driver is under the GNU General Public License, version 2: see the head of each file.  Marvell's
firmware images in `bin/firmware` come with their own terms, `bin/firmware/Marvell_license.txt`.
The open 88W8864 firmware is under the GPL-2.0.
