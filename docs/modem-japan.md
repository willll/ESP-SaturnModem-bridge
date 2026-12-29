# Inside the Japanese modem

Photos of one Japanese Sega Saturn Modem (sold as HSS-0127), opened. The markings are read from the photos; what a chip
does is from its part number, unless said otherwise. The [US modem](modem-us.md) is a different design.

![Top side: phone jacks on the left, a black cover in the middle, the Rockwell, Sega and Atmel chips above the cartridge edge](modem-japan-top.jpg)

The board is marked `EAAB10001-5` and stamped `K626`. The chips are dated from the end of 1995 to early 1996.

## Main chips

| Ref | Marking | What it is |
|---|---|---|
| IC6 | Rockwell RCV144ACFW-P, R6725-13, 9549 | Modem chip, up to 14,400 bit/s (V.32bis) |
| IC2 | Sega 315-5959, 70G21F0036, 9608 | Custom Sega chip, between the cartridge edge and the rest |
| IC4 | Atmel AT29C010A-12JC, 9608 | 128 KB flash memory |
| IC7 | Sega OPR-18836 | ROM: most likely the modem chip's program |
| IC5 | UMC UM62256EM-70LL, 9609 | 32 KB RAM |
| IC8 | Not readable | Small chip near the line side |
| X1 | KDK 35.2512 | Crystal, 35.2512 MHz |

The black cover in the middle is marked U1; what is under it was not opened. IC1, IC3 and SP1 (a round part, by its place
and name a speaker) are not fitted.

## Phone line side

| Ref | Marking | What it is |
|---|---|---|
| TRS1 | TDK A10-01 | Line transformer |
| RLY1 | Not readable | Relay (blue) |
| PC1 | NEC 2505 | Optocoupler with an AC input |
| PC2 | NEC 2501 | Optocoupler |
| CN1, CN2 | | Phone jacks |

Two orange LEDs sit on the edge opposite the cartridge connector.

## Photos

| Underside | Sega chip (IC2) and flash memory (IC4) |
|:-:|:-:|
| ![Underside: ROM, RAM and the places of the parts not fitted](modem-japan-bottom.jpg) | ![Sega 315-5959 and Atmel AT29C010A next to the cartridge edge](modem-japan-sega-chip.jpg) |

| Rockwell modem chip (IC6) and line side | ROM (IC7) and RAM (IC5) |
|:-:|:-:|
| ![RCV144ACFW-P, crystal, optocouplers and phone jacks](modem-japan-rockwell.jpg) | ![Sega OPR-18836 ROM and UM62256 RAM](modem-japan-rom.jpg) |

## Compared with the US modem

| | Japanese modem | [US modem](modem-us.md) |
|---|---|---|
| Highest speed | 14,400 bit/s, V.32bis | 28,800 bit/s, V.34 |
| Connection to the bridge | V.32bis, 14,400 bit/s, LAPM | V.34, 14,400 bit/s, LAPM |
| Modem chips | One (RCV144ACFW-P) | Two (L39/U and RC288DPi) |
| Link to the console | Custom Sega chip 315-5959 | Ordinary logic chips |
| Memory for settings | 128 KB flash, used by the games | 256-byte EEPROM |
| US NetLink games tried | Daytona, Duke Nukem 3D, Saturn Bomberman and Sega Rally connect | The same |
| Original Japanese SegaNet games | Made for this modem | Refused |

## How Japanese SegaNet games recognise it

Read from the discs' code, not measured on the modem:

| Address | Use |
|---|---|
| `0x25885029` | The disc reads one byte as it starts and wants `0x11`; else it skips the network part |
| `0x25885021`, `0x25885025` | One byte written, one read: next to the flash memory's code |
| `0x25885031` | Control byte; the program writes `0x80` there when it finds no flash memory |
| `0x25895001` and up | Serial port to the modem chip, at the same place as on the US modem |

The network program asks the flash memory who it is and wants maker `0x1F`, chip `0xD5`: Atmel's AT29C010A, the very chip
fitted as IC4. The `0x11` most likely comes from the custom Sega chip.

These games also need Sega's old matching server, which is gone: a Japanese modem alone doesn't bring them back online.
