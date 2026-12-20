#!/bin/sh
# Use the same SDK, precompiled stack and object lists as TS004x.
set -eu
rev=12f874bd1b88c0d387b40f3e498bef1a90badadc
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
repo=${1:-"$tmp/source"}
if [ "$#" = 0 ]; then
    git clone --no-checkout https://github.com/bagaMann/tuya_battery_switch_ts004x_zed.git "$repo"
fi
git -C "$repo" archive -o "$tmp/base.tar" "$rev" tl_zigbee_sdk make tools/tl_check_fw.py
tar -xf "$tmp/base.tar"
