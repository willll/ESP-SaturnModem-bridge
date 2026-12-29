# Inside the US modem (Sega NetLink)

Photos of one US Sega Saturn NetLink (MK-80118), opened. The markings are read from the photos; what a chip does is from
its part number, unless said otherwise. The [Japanese modem](modem-japan.md) is a different design.

![Top side: cartridge edge on the left, phone jacks at the top right, two large Rockwell chips](modem-us-top.jpg)

The board is marked `G2883AAA-` (the rest is under a capacitor) and dated 9634: week 34 of 1996.

## Main chips

| Ref | Marking | What it is |
|---|---|---|
| U1 | Rockwell L39/U, L3903-57, 9628 | Modem controller: runs the AT commands |
| U5 | Rockwell RC288DPi, R6682-26, 9631 | Modem data pump, up to 28,800 bit/s (V.34) |
| U6 | Macronix 27C1000QC-55, MN60476 | 128 KB EPROM: most likely the controller's program |
| U8 | Winbond W24257AS-35 | 32 KB RAM |
| U2 | National 24C02 | 256-byte EEPROM: most likely the modem's saved settings |
| U3, U15 | Philips 74HCT245D | 8-bit bus buffers |
| U14 | Philips 74HCT27D | Three 3-input NOR gates |
| U12 | Philips 74HCT10D | Three 3-input NAND gates |
| U4 | HCT04A | Six inverters |
| U7 | National DM74LS03M | Four 2-input NAND gates, open collector |
| U13 | Not readable | 14-pin chip |
| Y1 | 14745 | Crystal, 14.745 MHz |
| Y2 | 4032000 | Crystal, 40.32 MHz |

U16 and the parts around it are not fitted.

## Phone line side

| Ref | Marking | What it is |
|---|---|---|
| T1 | Atech ATS-117 | Line transformer |
| - | NAiS DS2Y-S-DC5V | 5V relay, two contacts |
| U9 | Toshiba P620 | Optocoupler with an AC input |
| U10 | Toshiba P521 | Optocoupler |
| - | W06M | Bridge rectifier |

There are two phone jacks; the one next to the Rockwell chips is marked LINE.

## Photos

| Underside | Data pump (U5) and line side |
|:-:|:-:|
| ![Underside: RAM, EEPROM and the logic chips next to the cartridge edge](modem-us-bottom.jpg) | ![RC288DPi chip, line transformer, relay and phone jack](modem-us-datapump.jpg) |

| Controller (U1) | EPROM (U6) | RAM (U8) and EEPROM (U2) |
|:-:|:-:|:-:|
| ![L39/U controller with the 14745 crystal](modem-us-controller.jpg) | ![27C1000 EPROM, two optocouplers and the relay](modem-us-eprom.jpg) | ![Winbond RAM and 24C02 EEPROM on the underside](modem-us-sram.jpg) |

## With this project

This modem connects to the bridge as V.34 at 14,400 bit/s, with error correction (LAPM), in Daytona USA CCE NetLink
Edition.

## Why Japanese SegaNet games don't accept it

The discs of the ten Japanese SegaNet games look for the Japanese modem. Read from their code:

1. As the disc starts, it reads one byte at `0x25885029` and wants `0x11`. Any other value means "no modem", and the
   network part is skipped.
2. The network program then looks for an Atmel flash memory in the modem (maker `0x1F`, chip `0xD5`) to keep its settings.

This modem passes neither: it has no flash memory, and its answer at `0x25885029` is `0xFF`, measured on a Saturn with
[a small test program](../tools/modem-id/src/main.cxx):

| Address | Modem off (as the games read it) | Modem switched on |
|---|---|---|
| `0x25895001` to `0x2589501D`, every 4 bytes: the serial port | all `FF` | `7A 00 01 00 00 60 30 22` |
| `0x25885001` to `0x2588501D` | all `FF` | the same 8 values: the serial port again |
| `0x25885021` to `0x2588503D`, with the ID at `0x25885029` | all `FF` | all `FF` |

The console switches the modem on with its command `0x0A` and off with `0x0B`. US games do that before they use the
modem; the Japanese discs read the ID without it.

Making this board pass would take added logic that answers `0x11` at that address, and most likely a flash memory wired
as on the [Japanese modem](modem-japan.md). Changing the disc's software is simpler.
