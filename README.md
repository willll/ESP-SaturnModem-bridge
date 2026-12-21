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
- A small 9V line voltage circuit on the same perfboard
- One 5V 2A USB charger, on its own USB-A power input
- Three status LEDs: power, Wi-Fi connected, and call up

The [build guide](docs/README.md) has the schematic, perfboard layout, modem change, BOM and bring-up steps.

> **Never connect the modified modem to a real phone line.** The line is tied to the board's ground, and a real line
> carries 48V plus a 90V ring signal.

## Quick start

1. Build the hardware and set the boost module to 9V **before** you connect the modem:
   see [Bring-up](docs/README.md#bring-up).
2. Flash with [PlatformIO](https://platformio.org/), through the DevKit's COM port. The modem can stay plugged in:

   ```sh
   pio run -t upload
   pio device monitor
   ```

3. Join the **SaturnBridge-Setup** Wi-Fi network, with the password shown in the monitor, and enter your own network's
   name and password (2.4 GHz only). More in [Wi-Fi setup](docs/README.md#wi-fi-setup).
4. Plug the Saturn into the modem's RJ11 jack and dial:

| Dial | What happens |
|------|--------------|
| Any normal number, e.g. `5551234` | Internet, for the web browser |
| `0` or `00` | Game: wait for a direct call |
| `#0XX#` | Game: wait for a player on game `XX`, listed on the match server |
| `#NXX#` (N = 1–9) | Game: find a waiting player on game `XX` |
| `#a*b*c*d#` | Game: call the player at IP address a.b.c.d |

XBAND numbers are not supported. Direct calls need port forwarding on the waiting player's side:
see [Dialing from the Saturn](docs/README.md#dialing-from-the-saturn).

## Development

| Path | Contents |
|------|----------|
| `main/main.c` | Modem, Wi-Fi, setup page, PPP and game tunnel |
| `main/netlink.c` | Parsing and packet format, with no ESP-IDF dependency |
| `test/test_netlink.c` | Test for `netlink.c`, runs on a PC |
| `data/config.example.json` | Copy to `data/config.json` (ignored by git) for optional Wi-Fi settings, then `pio run -t uploadfs` |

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
