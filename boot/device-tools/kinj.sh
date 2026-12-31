#!/bin/sh
# SPDX-License-Identifier: MIT
# kinj.sh DEV CODE...: press and release each key code on an evdev node (32-bit input_event)
dev=$1; shift
oct() { printf '\\%03o' $1; }
ev() { printf "\0\0\0\0\0\0\0\0$(oct $1)\0$(oct $(($2 & 255)))$(oct $(($2 >> 8)))$(oct $3)\0\0\0"; }
for c in "$@"; do
	{ ev 1 $c 1; ev 0 0 0; } > $dev
	sleep 0.1
	{ ev 1 $c 0; ev 0 0 0; } > $dev
	sleep 0.3
done
