# kyf31-isdbt

1seg (ISDB-T, one segment) reception on the KYF31 from userspace.

The KYF31's tuner is, going by the stock userspace, an FCI FC8180 (RF and demodulator on
one chip). The stock Android build drives it from a closed userspace library. This tool
uses FCI's own GPL driver code for the FC8180 instead, from a Samsung kernel tree
(`drivers/media/isdbt/fc8180_spi`), with the SPI layer replaced by spidev.

## Hardware (from the stock DT)

| | |
|---|---|
| Control and TS data | SPI: BLSP1 QUP6 (`spi@78ba000`, GPIO 8-11), chip select 0, mode 0, 12.5 MHz |
| Power | GPIO 56 enables the tuner's LDO (high, then 35 ms before the first access) |
| Interrupt | GPIO 90 (INTB), active low: TS data is ready |
| Crystal | 32 MHz (the stock library's clock setup is FCI's for 32 MHz, 6 MHz band) |

## Files

- `vendor/`: FCI's files, unchanged (GPL-2.0-or-later).
- `hal_spidev.c`: FCI's host interface over spidev, and its OS layer over libc.
- `main.c`: power, init, tuning, lock check, and the TS loop.

## Use

The KYF31 DT has the tuner on the SPI controller (`tuner@0` under `blsp_spi6`, with the
two GPIOs in `dtv_default`); bind spidev to it:

```sh
insmod spidev.ko bufsiz=16384
echo spidev > /sys/bus/spi/devices/spi0.0/driver_override
echo spi0.0 > /sys/bus/spi/drivers/spidev/bind
kyf31-isdbt -S                      # lock and RSSI on channels 13-62
kyf31-isdbt -c 27 -t 30 -o ch27.ts  # record 30 s of channel 27
```

spidev's buffer must take half the chip's TS buffer (6016 bytes) in one transfer, hence
`bufsiz`. The TS is unscrambled MPEG-TS (H.264 video and HE-AAC audio).
