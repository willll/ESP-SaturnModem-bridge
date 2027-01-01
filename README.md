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

### 1. Build the hardware

Follow the [build guide](docs/README.md), and set the boost module to 9V **before** it meets the modem: before you
connect the modem, or for the circuit inside the modem, before you solder it in. Then do the checks in
[Bring-up](docs/README.md#bring-up). The red LED lights when the charger powers the board.

### 2. Get the tools and the source

Install [PlatformIO Core](https://platformio.org/install/cli) and git, then:

```sh
git clone https://github.com/willll/ESP-SaturnModem-bridge.git
cd ESP-SaturnModem-bridge
```

If the shell can't find `pio`, add `~/.platformio/penv/bin` to your `PATH`.

### 3. Build the firmware

```sh
pio run
```

After an update that changes `sdkconfig.defaults`, delete `sdkconfig.esp32s3` first: it holds the old options.

The first build downloads the ESP32-S3 toolchain and ESP-IDF, so it needs an Internet connection and takes longer.

### 4. Flash the board

Keep the charger connected, and plug the PC into the DevKit's **COM** port, not its native USB port. The modem can
stay plugged in. Before the first time, do the one-time board check in
[Upload and console](docs/README.md#upload-and-console).

```sh
tools/flash.sh -t monitor
```

This builds if needed, flashes, then opens the console (Ctrl+C closes it). Add `--upload-port <port>` if it picks the
wrong port. On Windows, run `pio run -t upload -t monitor` instead. On Linux, "permission denied" on the port usually
means your user must join the `dialout` group, then log in again.

To update later, `git pull`, delete `sdkconfig.esp32s3` (PlatformIO's copy of the build settings, which would hide
changed ones), run `pio run -t clean` (or an old bootloader may be reused) and run the same command. Your settings
stay on the board.

### 5. Configure

**Wi-Fi, from a phone or PC.** While the green LED is off, the setup network is open:

1. Join the **SaturnBridge-Setup** Wi-Fi network, with the password shown in the console.
2. The setup page opens by itself. If not, go to `http://192.168.4.1`.
3. Enter your network's name and password (2.4 GHz only) and press **Save and restart**. The green LED lights once
   the bridge is on your Wi-Fi.

Later, the same page is at the bridge's own address on your network (`Settings page:` in the console). To change
networks, hold the DevKit's BOOT button for 3 s. More in [Wi-Fi setup](docs/README.md#wi-fi-setup).

**Everything else, from a file (optional).** Copy the example, fill it in and upload it:

```sh
cp -n data/config.example.json data/config.json
pio run -t uploadfs
```

This **replaces all the settings on the board**, Wi-Fi included, so fill in the Wi-Fi fields too. Leave the others as
they are if you don't need them:

| Setting | Purpose |
|---------|---------|
| `wifi_ssid`, `wifi_password` | Your 2.4 GHz network |
| `ip_address`, `netmask`, `gateway`, `dns_server` | A fixed IPv4 address: fill in all four. Leave `ip_address` empty for DHCP. Also on the Wi-Fi tab of the bridge's page |
| `hostname` | The bridge's name in your router's device list |
| `web_user`, `web_password` | Login for the bridge's page on your network. Empty: any user name, with the setup password |
| `player` | Your name in the zone's lobby: 1-16 letters, digits, `-` or `_`. Also on the Bridge tab. Empty: in the US discs' lobby, the login the Saturn dials in with (any login is accepted, and the password is not looked at) |
| `netlink_zone` | Address of a [netlink-zone](https://github.com/willll/netlink-zone) server, for its game lobby. Also on the Bridge tab of the bridge's page |
| `dns_override` | Sends names or URLs the Saturn looks up somewhere else |

`data/config.json` holds your passwords in plain text; git ignores it.

### 6. Dial

Plug the Saturn into the modem's RJ11 jack and dial. The yellow LED lights when the modem answers:

| Dial | What happens |
|------|--------------|
| Any normal number, e.g. `5551234` | Internet, for the web browser |
| `0` or `00` | Game: wait for a direct call, or for a NetLink Zone game |
| `#0XX#` | Game: wait for a player on game `XX`, listed on the match server |
| `#NXX#` (N = 1–9) | Game: find a waiting player on game `XX` |
| `000XX` | Game `XX` on NetLink Zone, from a disc patched to take any player name: the zone finds the opponent |
| `#a*b*c*d#` | Game: call the player at IP address a.b.c.d |

With a NetLink Zone server set, `#0XX#` and `#NXX#` go to the zone, and never to the match server.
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
| Restarts forever after `XMC flash startup fail` | An XMC XM25QH128A flash chip (ID `20 7018`), which ESP-IDF 6.1.1 refuses. The project's bootloader accepts it: run `pio run -t clean`, then flash again. The message still shows at each start, harmless if startup continues |

## Development

| Path | Contents |
|------|----------|
| `main/main.c` | Modem, Wi-Fi, setup page, PPP and game tunnel |
| `main/netlink.c` | Parsing and packet format, with no ESP-IDF dependency |
| `bootloader_components/` | Lets the bootloader accept the XM25QH128A flash chip |
| `test/test_netlink.c` | Test for `netlink.c`, runs on a PC |
| `tools/flash.sh` | Builds and flashes the firmware |
| `data/config.example.json` | Template for `data/config.json`: see [Configure](#5-configure) |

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
