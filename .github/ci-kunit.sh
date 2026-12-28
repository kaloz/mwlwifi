#!/bin/sh
# Run the KUnit tests of mwlwifi in a virtual machine, without a card: the
# driver is built into a kernel.org release, and the kernel's own kunit.py
# starts it in qemu.
#
# usage: ci-kunit.sh <kernel version> [work dir]
set -eu

ver=$1
work=${2:-${TMPDIR:-/tmp}/mwlwifi-kunit}
src=$(cd "$(dirname "$0")/.." && pwd)
ksrc=$work/linux-$ver
marvell=$ksrc/drivers/net/wireless/marvell

mkdir -p "$work"
if [ ! -d "$ksrc" ]; then
	curl -sSfL "https://cdn.kernel.org/pub/linux/kernel/v${ver%%.*}.x/linux-$ver.tar.xz" |
		tar -xJ -C "$work"
fi

# The driver takes its place in the kernel tree.
rm -rf "$marvell/mwlwifi"
mkdir "$marvell/mwlwifi"
(cd "$src" && git ls-files -z '*.c' '*.h' Kconfig Makefile.kernel |
	xargs -0 cp --parents -t "$marvell/mwlwifi")
mv "$marvell/mwlwifi/Makefile.kernel" "$marvell/mwlwifi/Makefile"
grep -q mwlwifi "$marvell/Makefile" ||
	echo 'obj-$(CONFIG_MWLWIFI) += mwlwifi/' >> "$marvell/Makefile"
grep -q mwlwifi "$marvell/Kconfig" ||
	sed -i '/mwifiex\/Kconfig/a source "drivers/net/wireless/marvell/mwlwifi/Kconfig"' "$marvell/Kconfig"

cat > "$work/kunitconfig" <<X
CONFIG_KUNIT=y
CONFIG_PCI=y
CONFIG_NET=y
CONFIG_INET=y
CONFIG_NETDEVICES=y
CONFIG_WLAN=y
CONFIG_WLAN_VENDOR_MARVELL=y
CONFIG_CFG80211=y
CONFIG_MAC80211=y
CONFIG_DEBUG_FS=y
CONFIG_MWLWIFI=y
CONFIG_MWLWIFI_KUNIT_TEST=y
X

# kunit.py fails when a test fails, and when none ran.
cd "$ksrc"
./tools/testing/kunit/kunit.py run --arch=x86_64 --jobs="$(nproc)" --timeout=600 \
	--build_dir="$work/build-$ver" --kunitconfig="$work/kunitconfig" 'mwlwifi*'
