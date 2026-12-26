# Build this driver on Ubuntu or Linux Mint

This driver is made for access points, on the WRT routers: there, use [OpenWrt](OPENWRT.md).  This
page is for those who want to try it on a PC with an 88W8897, such as some Microsoft Surface.

**Before you start:**

- Nobody has reported a try on a laptop.  What is checked: the driver builds, installs and loads on
  Ubuntu 24.04.5 and 26.04.1 (kernel 7.0), on a machine without such a card.
- The firmware in `bin/firmware` was made for routers.  The card may not start, or work badly.
- Your system already has a driver for this chip, `mwifiex`, better suited to a laptop, but without
  monitor mode.  The steps below keep it: it comes back when you restart.
- Only for monitor mode?  A USB adapter that uses `mt76` or `ath9k_htc` is the simple way.

## 1. The kernel

The driver needs Linux 6.18 or newer (`uname -r`).  Ubuntu 26.04 has one.  On Ubuntu 24.04 and
Linux Mint 22, install the newer kernel, then restart:

```sh
sudo apt install linux-generic-hwe-24.04
```

## 2. Build and install

```sh
sudo apt install git dkms linux-headers-$(uname -r)
git clone --depth 1 -b open-firmware https://github.com/jbsky/mwlwifi
cd mwlwifi

# do not load it at startup, mwifiex keeps the card
echo "blacklist mwlwifi" | sudo tee /etc/modprobe.d/mwlwifi.conf

sudo install -D -m 644 -t /lib/firmware/updates/mwlwifi bin/firmware/88W8897.bin
sudo dkms add .
sudo dkms install mwlwifi/10.5.0.0
```

DKMS builds it again for each new kernel.  With Secure Boot, the installation asks for a password:
type it again in the blue screen (MOK) of the next start, or the kernel refuses the module.

To build it only, without installing anything: `make`.

## 3. Try it

The two drivers cannot share the card, and it must not have started with the other firmware.  You
have no Wi-Fi during the try, so keep this page at hand.

1. Switch the computer off, then on.
2. In the menu of GRUB (Esc or Shift at startup), press `e`, add `modprobe.blacklist=mwifiex_pcie`
   at the end of the line that starts with `linux`, then press Ctrl-X.  This is for one start only.
3. Load the driver and read what it says:

```sh
sudo modprobe mwlwifi
sudo dmesg | grep -i -e mwlwifi -e ieee80211
iw dev
```

If an interface appears, a monitor one goes with it (`wlan0`: the name that `iw dev` gives):

```sh
sudo iw dev wlan0 interface add mon0 type monitor
sudo ip link set mon0 up
sudo tcpdump -i mon0 -n
```

What it hears depends on the firmware, which was not made to listen to other networks.

To go back, switch the computer off, then on.

Whether it works or not, tell us in [issue 365](https://github.com/kaloz/mwlwifi/issues/365), with
the output of `dmesg` and `lspci -nn`.

## 4. Remove it

```sh
sudo dkms remove mwlwifi/10.5.0.0 --all
sudo rm -r /usr/src/mwlwifi-10.5.0.0 /lib/firmware/updates/mwlwifi /etc/modprobe.d/mwlwifi.conf
```
