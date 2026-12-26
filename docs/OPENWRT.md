# Build this driver for OpenWrt

For the Linksys WRT1200AC, WRT1900AC v1 and v2, WRT1900ACS, WRT3200ACM and WRT32X (target
`mvebu/cortexa9`).  Tried with OpenWrt 25.12.6 on Linux x86-64.  Ready-made packages:
[openwrt-mwlwifi](https://github.com/jbsky/openwrt-mwlwifi).

## 1. The SDK of your version

A kernel module only loads in the kernel it was built for: take the SDK of the very version that
the router runs (`cat /etc/openwrt_release`).

```sh
V=25.12.6
T=https://downloads.openwrt.org/releases/$V/targets/mvebu/cortexa9
curl -O $T/openwrt-sdk-$V-mvebu-cortexa9_gcc-14.3.0_musl_eabi.Linux-x86_64.tar.zst
tar xf openwrt-sdk-$V-*.tar.zst
cd openwrt-sdk-$V-*/
./scripts/feeds update base
./scripts/feeds install mwlwifi
```

The SDK comes with every package of the release selected.  Keep these three only:

```sh
sed -i '/^config PACKAGE_/,/^$/d' Config-build.in
printf '%s\n' '# CONFIG_ALL is not set' CONFIG_PACKAGE_kmod-mwlwifi=m \
	CONFIG_PACKAGE_mwlwifi-firmware-88w8864=m \
	CONFIG_PACKAGE_mwlwifi-firmware-88w8964=m > .config
make defconfig
```

## 2. The driver

The recipe of OpenWrt builds a given commit, with patches of its own that this tree does not need.
Point it to this branch:

```sh
cd feeds/base/kernel/mwlwifi
rm -rf patches
C=$(git ls-remote https://github.com/jbsky/mwlwifi open-firmware | cut -f1)
sed -i "s|^PKG_SOURCE_URL:=.*|PKG_SOURCE_URL:=https://github.com/jbsky/mwlwifi|
	s|^PKG_SOURCE_DATE:=.*|PKG_SOURCE_DATE:=$(date +%F)|
	s|^PKG_SOURCE_VERSION:=.*|PKG_SOURCE_VERSION:=$C|
	s|^PKG_MIRROR_HASH:=.*|PKG_MIRROR_HASH:=skip|" Makefile
cd -
make package/mwlwifi/compile
ls bin/targets/mvebu/cortexa9/packages/*mwlwifi*.apk
```

The first time takes a few minutes: mac80211 is built too.  For a change of your own, commit it in a
clone, give `file:///path/of/the/clone` as the URL and that commit as the version, then run the last
`make` again.

## 3. On the router

```sh
scp -O bin/targets/mvebu/cortexa9/packages/kmod-mwlwifi-*.apk root@192.168.1.1:/tmp/
ssh root@192.168.1.1 'apk add --allow-untrusted /tmp/kmod-mwlwifi-*.apk'
```

Then the open firmware, in the same way: the package `mwlwifi-firmware-88w8964` for a WRT3200ACM or
WRT32X, `mwlwifi-firmware-88w8864` for a WRT1200AC, WRT1900AC or WRT1900ACS.  With Marvell's, which
the router already has, everything but the encrypted mesh works.

Then switch the router off and on again: a reboot does not reset the radios.
