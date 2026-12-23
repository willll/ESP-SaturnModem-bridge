# ESP-SaturnModem-bridge

Put a Sega Saturn NetLink modem online over Wi-Fi with an ESP32-S3 and a USB modem. No phone line, and no
Raspberry Pi.

```
Saturn + NetLink ──phone cord── USB modem ──USB── ESP32-S3 ──Wi-Fi── Internet
```

The ESP32-S3 plays a dial tone, waits for the Saturn to dial and answers the call. Depending on the number, it then
either:

- **connects to the Internet**, for the NetLink web browser (PPP server with NAT), or
- **tunnels a NetLink game** to another player's bridge or DreamPi, by direct call or through the NetLink Revival
  match server.

## Hardware

- ESP32-S3 board with native USB on GPIO19/20 and 16 MB of flash, such as the DevKitC-1 N16R8
- Dell/Lenovo RD02-D400 USB modem (Conexant CX93010), with one cut trace
- A small 9V line voltage circuit (the "inducer" in [the article](https://willll.github.io/ssmodem_part1)), on the perfboard or inside the modem's case
- One 5V 2A USB charger, on its own USB-A power input
- Three status LEDs:
  - red: the board has power
  - green: connected to your Wi-Fi (off while the setup network is open)
  - yellow: a call is up, from the moment the modem answers the Saturn until it hangs up

The [build guide](docs/README.md) has the schematic, perfboard layout, modem change, BOM and bring-up steps for three
builds:

| Build | Line voltage circuit | Modem |
|-------|----------------------|-------|
| [Lead to the modem](docs/README.md#schematic) | On the perfboard, with a 2-wire lead to the modem | In its case, on USB |
| [Circuit inside the modem](docs/README.md#alternative-inducer-inside-the-modem-case) | Inside the modem's case | In its case, on USB |
| [Bare modem PCB](docs/README.md#alternative-bare-modem-pcb-on-the-perfboard) | On the perfboard | Out of its case, on the perfboard |

With the circuit inside, the modem is powered from its own USB cable and also works on a DreamPi. The bare PCB build
makes everything one board.

![Schematic of the main build](docs/schematic.svg)

> **Never connect the modified modem to a real phone line.** The line is tied to the board's ground, and a real line
> carries 48V plus a 90V ring signal.

## Quick start

1. Build the hardware and set the boost module to 9V **before** it meets the modem: before you connect the modem, or
   for the circuit inside the modem, before you solder it in. See [Bring-up](docs/README.md#bring-up). The red LED
   lights when the charger powers the board.
2. Flash with [PlatformIO](https://platformio.org/), through the DevKit's COM port. The modem can stay plugged in:

   ```sh
   pio run -t upload
   pio device monitor
   ```

3. While the green LED is off, the setup network is open. Join the **SaturnBridge-Setup** Wi-Fi network, with the
   password shown in the monitor, and enter your own network's name and password (2.4 GHz only). The green LED lights
   once the bridge is on your Wi-Fi. Later, the same page is at the bridge's own address on your network, behind
   the same password, or your own login set in `data/config.json`. More in [Wi-Fi setup](docs/README.md#wi-fi-setup).
4. Plug the Saturn into the modem's RJ11 jack and dial. The yellow LED lights when the modem answers:

| Dial | What happens |
|------|--------------|
| Any normal number, e.g. `5551234` | Internet, for the web browser |
| `0` or `00` | Game: wait for a direct call |
| `#0XX#` | Game: wait for a player on game `XX`, listed on the match server |
| `#NXX#` (N = 1–9) | Game: find a waiting player on game `XX` |
| `#a*b*c*d#` | Game: call the player at IP address a.b.c.d |

XBAND numbers are not supported. Direct calls need port forwarding on the waiting player's side:
see [Dialing from the Saturn](docs/README.md#dialing-from-the-saturn).

## Troubleshooting

Watch `pio device monitor`, or the bridge's web page (status and the recent log), while you test: each step is
logged.

| Symptom | Check |
|---------|-------|
| Red LED off | The charger must be on the USB-A power input. The COM port alone runs the DevKit but not the modem |
| Log stays at `Waiting for USB modem` | The modem's 5V and the D+/D- wires on GPIO19/20 |
| Green LED never lights | Only 2.4 GHz networks work. Hold BOOT for 3 s to reopen the setup page |
| Saturn gets no dial tone after `Dial tone on` | The line pins should read 3–9V: check the 9V setting and the cut trace |
| `No opponent`, `STUN failed` or `Match server ... failed` | Port forwarding or a strict NAT: see [Dialing from the Saturn](docs/README.md#dialing-from-the-saturn) |
| `Brownout detector was triggered` | Use a stronger charger or a larger C1 |

## Development

| Path | Contents |
|------|----------|
| `main/main.c` | Modem, Wi-Fi, setup page, PPP and game tunnel |
| `main/netlink.c` | Parsing and packet format, with no ESP-IDF dependency |
| `test/test_netlink.c` | Test for `netlink.c`, runs on a PC |
| `tools/netlink_zone_test.py` | Test lobby pages and IRC chat server, to find how the games' NetLink Zone lobby connected (with `dns_override`) |
| `data/config.example.json` | Copy to `data/config.json` (ignored by git) for optional Wi-Fi settings and network name, then `pio run -t uploadfs` |

Run the test:

```sh
cc -I main main/netlink.c test/test_netlink.c -o /tmp/t && /tmp/t
```

The firmware also builds with plain ESP-IDF: `idf.py set-target esp32s3 build`.

## Credits

- [DreamPi](https://github.com/Kazade/dreampi): modem command sequence and timings
- [eaudunord/Netlink](https://github.com/eaudunord/Netlink): NetLink Revival protocol and match server
- [SEGA SATURN Modem PART 1](https://willll.github.io/ssmodem_part1): line voltage circuit and modem change

## License

[MIT](LICENSE)
