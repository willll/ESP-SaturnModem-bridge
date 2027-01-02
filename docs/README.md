# Saturn modem bridge: build

Everything except the modem goes on one perfboard and runs from one 5V USB charger: the ESP32-S3, a USB-A socket for
the RD02-D400 modem, and the line voltage inducer from
[SEGA SATURN Modem PART 1](https://willll.github.io/ssmodem_part1). The modem keeps its case and gets one small
change: a cut trace and a 2-wire lead out to the board. Its own RJ11 jack is the only one, and the Saturn plugs
into it with a phone cord.

What is inside the Saturn's own modem: [US NetLink](modem-us.md), [Japanese modem](modem-japan.md).

## Schematic

![Schematic](schematic.svg)

## Perfboard layout

![Perfboard layout, top view](layout.svg)

A suggested placement on an 88 × 48 mm perfboard, seen from the top, with wires coloured by net. All wiring runs on
the underside, including under the socketed DevKit. The DevKit's USB ports sit over the left edge, J1 over the
bottom edge with J3 to its right, and J2 near the right edge.

A built bridge, with the inducer inside the modem (see [that alternative](#alternative-inducer-inside-the-modem-case),
so no U3, R1, C2 or J2 here): the DevKit (an ESP32-S3-N16R8) in its sockets, J1 and J3 on USB-A breakouts, D2-D4
below them, and C1, D1 and the LED resistors. On this board the D3 and D4 colours are the other way round from the BOM:
yellow is D3 (Wi-Fi) and green is D4 (call).

| Assembled | Without the DevKit | Underside |
|:-:|:-:|:-:|
| ![The bridge board with the DevKit plugged in](photo-assembled.jpg) | ![The bridge board without the DevKit: USB-A breakouts, LEDs, C1, resistors and D1](photo-top.jpg) | ![The wiring on the underside of the bridge board](photo-bottom.jpg) |

Bridge board connections (wire from this list; the diagrams illustrate it):

| Net | Connects |
|-----|----------|
| +5V | J3 pin 1 (VBUS), D1 anode, J1 pin 1 (VBUS), C1 +, U3 IN+, R2 end 1 |
| U1 5V | D1 cathode (the end with the band), U1 5V |
| GND | J3 pin 4, U1 GND, J1 pin 4, C1 −, U3 IN-, U3 OUT-, R1 end 1, D2/D3/D4 cathodes |
| D- | U1 GPIO19, J1 pin 2 |
| D+ | U1 GPIO20, J1 pin 3 |
| +9V | U3 OUT+, C2 +, J2 pin 2 |
| INJ | R1 end 2, C2 −, J2 pin 1 |
| GPIO14 | U1 GPIO14, R3 end 1 |
| GPIO13 | U1 GPIO13, R4 end 1 |
| D2 anode | R2 end 2, D2 anode |
| D3 anode | R3 end 2, D3 anode |
| D4 anode | R4 end 2, D4 anode |

J3 pins 2 and 3 stay unconnected.

These boost modules connect OUT- to IN- internally, so R1 goes to OUT- and needs no separate ground wire.

## Modem change

From the article's photos ("Trace to Cut" and "Power Line Injector Entry Points"):
1. Open the case: two screws by the USB cable, then a spudger.
2. Find the RJ11 jack's six pads. Pin 1 and pin 6 are marked on the silkscreen. Pins 3 and 4, in the middle, are
   the phone line.
3. Cut the short trace that runs from **pin 3** toward the surge protector **RV802**, between the jack and C828.
   Check with a multimeter that the cut has no continuity.
4. Solder a 2-wire lead across the cut:
   - one wire to the jack side: pin 3's pad
   - one wire to the board side: RV802's terminal that the cut trace ran to
   Either way round works.
5. Before closing up, check that the jack-side wire has continuity with the phone cord's line wire, and that it no
   longer connects to RV802.
6. Coat the exposed copper with acrylic or silicone. Route the lead out next to the USB cable, and fit a 2-pin JST
   plug for J2.

How it works:
- **Power:** the charger on J3 powers everything: the modem and U3 directly, and the DevKit through D1. The DevKit's COM
  port is only for upload and console. With a PC on COM, D1 keeps the PC's 5V off the +5V rail, so the PC never powers
  the modem.
- **USB:** J1 puts the modem on the ESP32-S3's native USB pins (GPIO19 = D-, GPIO20 = D+). The firmware runs
  that port as a USB host. VBUS comes straight from the 5V rail, so no OTG pad or adapter is needed.
- **Line voltage:** U3 raises 5V to 9V. Through J2 and the lead, that voltage sits in series with line pin 3,
  between the RJ11 jack and the modem circuit. R1 limits the line current, and C2 lets the audio pass around U3.
  Line current only flows while both the Saturn and the modem are off-hook.
- **C1** absorbs the surge when the line goes off-hook, so the ESP32 doesn't brown out.
- **LEDs:** D2 (red) is on while the charger powers J3. D3 (green) is on while the bridge is connected to your
  Wi-Fi, and off while the setup network is open. D4 (yellow) is on while a call is up, from the moment the modem
  answers the Saturn until it hangs up.

Pin notes:
- On an ESP32-S3-DevKitC-1 layout, GPIO19 and GPIO20 are at the USB end of one header, and 5V and GND are at the
  same end of the other header, next to GPIO14 and GPIO13. Clones vary, so go by the silkscreen.
- **LED legs:** the long leg (anode) goes to the resistor, and the short leg on the flat side (cathode) to GND.
- Leave the DevKit's own native USB-C port empty. It shares GPIO19/20 with J1.
- Some clones have an `IN-OUT` solder pad next to the 5V pin. Leave it open: here the 5V pin is an input, and bridging
  the pad can bypass the board's own protection between that pin and the PC.

## Upload and console

Keep the charger on J3 and the modem in J1, and plug a PC into the DevKit's **COM** port. `pio run -t upload` and
`pio device monitor` both work there, and the modem never has to be unplugged. The native USB port can't do this job:
the modem uses its pins.

Before `upload` and `uploadfs`, `tools/flash_prep.py` asks the running bridge to put the modem to rest and wait in
the chip's flashing mode. A reset in the middle of the dial tone otherwise leaves the modem refusing USB data
until it is power-cycled. If the bridge doesn't answer, for example on older firmware, the upload goes on
anyway: power-cycle the modem afterwards. Restart buttons and the BOOT button put the modem to rest too; only a
crash or a power dip still can't.

- Espressif lists the 5V pin and the USB ports as alternative supplies, not to be used together. D1 stops the PC from
  feeding the rail, but only a diode on the DevKit itself fully stops J3 from feeding a PC whose USB port is off or low.
  **Check your board once:** with the charger on J3 and no PC on COM, put a 1 kΩ resistor between VBUS and GND of the COM
  port (a USB-C breakout helps) and measure across it. Below 0.5V is fine. Without the resistor, harmless diode leakage
  can read as a few volts. If it reads more, unplug J3 whenever a PC is on COM.
- With only COM plugged in, the DevKit runs but the modem has no power, and the log stays at `Waiting for USB modem`.

## Alternative: inducer inside the modem case

![Alternative schematic with the inducer inside the modem](schematic-embedded.svg)

Same circuit, but U3, R1 and C2 go inside the modem's case, as in
[the article](https://willll.github.io/ssmodem_part1). The modem then connects with its USB plug only, with no lead and
no J2, and it also works on a DreamPi.

- **Set U3 to 9V first:** power its input from 5V and measure the output before you solder it to the modem.
- **Size:** use a module as small as the article's (CKCS BS01, set with solder pads instead of a trimmer). Try the
  closed case with U3 and C2 in place before you solder.
- **Line:** do steps 1 to 5 of [Modem change](#modem-change), but keep the two wires inside. Solder one to U3 OUT+ and
  C2 +, and the other to the R1 / C2 − joint, either way round. R1's other end goes to U3 OUT-.
- **Power:** solder U3 IN+ and IN- to the 5V and GND pads of the modem's USB cable, on the underside of its PCB (the
  article's "USB Power" photo). Find the pads with a multimeter, from the plug's pin 1 (5V) and pin 4 (GND).
- **Insulation:** put heat shrink on the legs of R1 and C2, coat or wrap U3, and fix it to the case lid, so that it
  can't touch the modem's PCB.
- **Perfboard:** the main layout without U3, R1, C2 and J2, on about 70 × 48 mm:

  ![Perfboard layout with the inducer inside the modem, top view](layout-embedded.svg)

- **BOM:** drop J2. The other parts stay the same, and the perfboard can be about 7×5 cm.
- **Bring-up:** before you plug the modem in, check that its plug has no short between pins 1 and 4. Then follow
  [Bring-up](#bring-up), skipping the U3 and J2 parts.

## Alternative: bare modem PCB on the perfboard

![Alternative layout with the bare modem PCB](layout-bare.svg)

Same circuit as the schematic, J3 and D1 included, without the modem case, J1 or J2. It makes one board on about
90 × 72 mm, with the modem's RJ11 jack over the right edge.

- **Mounting:** the modem PCB has parts on both sides and no mounting holes. Fix it on insulating double-sided foam
  tape (2–3 mm) or nylon standoffs glued to the board, with the jack overhanging the edge so the phone cord fits.
- **USB:** desolder the modem's USB cable and run four short wires from its pads: red to the +5V rail (not the
  DevKit's 5V pin), white to GPIO19 (D-), green to GPIO20 (D+), black to GND. Note which pad each colour sat on before
  you desolder, and check with a multimeter. The pad order in the drawing is a placeholder. Twist D+ and D- and keep
  them under 10 cm.
- **Line:** make the same cut as in [Modem change](#modem-change). Wire the RV802 side to U3 OUT+ and the pin 3 side to the
  R1 / C2 − joint, or the other way round.
- **C1** sits next to the modem's 5V and GND pads.
- Connections are the ones in the table above, with "J1 pin n" read as the modem's USB pad and "J2 pin n" read as
  the cut-trace wire.
- In the BOM, drop J1 and J2 and use a perfboard of about 10×8 cm.
- **Bring-up:** set U3 to 9V before you solder the cut-trace wires and the modem's 5V wire, then follow
  the bring-up steps below from step 3.

## BOM

| Ref | Qty | Part | Notes |
|-----|-----|------|-------|
| U1 | 1 | ESP32-S3-DevKitC-1 N16R8 (or clone) | Any S3 board with native USB on GPIO19/20 |
| U2 | 1 | Dell/Lenovo RD02-D400 USB modem | Conexant CX93010, enumerates as USB CDC-ACM |
| U3 | 1 | DC-DC step-up module, 6 W, 2.5–5V in, adjustable out | Set to 9V |
| J1 | 1 | USB-A female socket, through-hole (or a USB-A breakout board) | The modem plugs straight in |
| J3 | 1 | USB-A connector for the 5V input | See [Power input](#power-input) |
| J2 | 1 | 2-pin JST connector pair (board header and cable plug) | For the lead from the modem |
| R1 | 1 | 330–380 Ω resistor, 1% | Line current limit |
| D1 | 1 | 1N5817 Schottky diode (1N5819 also works) | Band toward U1's 5V pin. A plain 1N4007 drops too much voltage |
| C1 | 1 | 1000 µF 10V (or higher) electrolytic | 5V bulk capacitor, mounted near J1 |
| C2 | 1 | 0.47 µF 50V electrolytic | Mind its polarity |
| D2 | 1 | 3 mm LED, red | Power |
| D3 | 1 | 3 mm LED, green | Wi-Fi connected |
| D4 | 1 | 3 mm LED, yellow | Call up |
| R2 | 1 | 1 kΩ resistor | For D2, from 5V |
| R3, R4 | 2 | 330 Ω resistor | For D3 and D4, from the 3.3V GPIOs |
| — | 2 | 1×22 female pin header | Socket for U1, so the DevKit stays removable |
| — | 1 | Perfboard, about 9×5 cm | |
| — | 1 | RJ11–RJ11 phone cord | Modem to Saturn |
| — | 1 | 5V 2A charger with a USB-A output | Feeds J3. Total draw is about 650 mA peak |
| — | — | Hookup wire, thin 2-wire lead, solder, acrylic or silicone coating | Twist the D+/D- wires together and keep them under 10 cm |

Example: the main parts for the build with the
[inducer inside the modem](#alternative-inducer-inside-the-modem-case), so U3, R1 and C2 are already in U2's case and
there is no J2. Not shown: the LEDs (D2-D4), the female headers, the phone cord, the charger and the wire.

![Parts laid out and labelled: J1 and J3 USB-A breakouts, C1, U2 with the inducer inside, R2, R3 and R4, D1, perfboard and ESP32-S3 with its pin headers](photo-parts.jpg)

### Power input

J3 only uses VBUS (pin 1) and GND (pin 4). Either kind of USB-A connector works:
- **Plug on a short lead (better):** it goes straight into the charger.
- **Socket:** it needs a USB-A to USB-A cable. Label it `5V IN`, since it looks just like J1. A USB-C charger with a
  C-to-A cable won't power it. Never use that cable between J1 and anything, or between J3 and a PC.

Check the polarity with a multimeter before you connect the rest of the board. There is no reverse protection.

## Bring-up

Do each step before the next.

1. **Before you plug anything into J2 or J1:** power the board with the charger on J3. Measure U3's OUT+ to OUT- and
   turn the trimmer until it reads 9V. These modules ship set to anything. D2 should light. Then check that J1's VBUS
   to GND reads 4.75–5.25V, U1's 5V pin 4.3V or more, and U1's 3V3 pin about 3.3V.
2. **Modem:** plug the modem into J1 and its lead into J2.
3. **Flash and run:** plug a PC into COM as well (see [Upload and console](#upload-and-console)), flash with
   `pio run -t upload`, then open `pio device monitor`. Set up Wi-Fi (see [Wi-Fi setup](#wi-fi-setup)) with the
   setup password from the log. D3 lights once the bridge joins your Wi-Fi, and the log should then show the modem
   connecting. Plug the Saturn into the modem's RJ11
   jack.
4. **Line voltage:** when the log says `Dial tone on`, the Saturn's line pins should read 3–9V. D4 lights once the
   modem answers a call.
5. If the log shows `Brownout detector was triggered`, use a stronger charger or a larger C1.

**Never connect the modified modem to a real phone line.** The line is tied to the board's ground, and a real line
carries 48V plus a 90V ring signal.

## Wi-Fi setup

- **Setup page:** with no Wi-Fi saved, or when the saved network can't be reached within 60 s of boot, the bridge
  opens a Wi-Fi network called **SaturnBridge-Setup**. Join it from a phone or PC, with the password below, and the
  setup page opens by itself, like a hotel Wi-Fi sign-in page. If it doesn't, open **http://192.168.4.1**. Enter
  your network name and password, and press **Save and restart**.
  - **Setup password:** each board makes its own on first use. `pio device monitor` shows it each time the setup
    network opens. Write it on the board, so you don't need a PC next time. It only changes if you erase the flash.
  - Only 2.4 GHz networks work.
  - Phones may warn that the setup network has no internet; stay connected anyway, or the phone may switch away.
  - The setup network closes as soon as the bridge connects to your Wi-Fi. It retries the saved network every 30 s,
    which can briefly drop your phone.
- **From your home network:** once the bridge is on your Wi-Fi, the same page is at its own address, such as
  **http://192.168.1.16** (the log shows it as `Settings page:`; your router's device list shows it too). The
  browser asks for a login: `web_user` and `web_password` from `data/config.json`. Left empty, any user name works
  and the password is the setup password. The login is sent unencrypted, so only use this page on a network you
  trust.
- **What the page shows,** in four tabs (Call, Bridge, Log, Wi-Fi): status (phone line, last number dialed, modem, Wi-Fi signal and the last connection
  failure, IP address, memory, why the board last restarted, firmware build), the last 4 KB of the log with a
  download link and a **Clear log** button, and a restart button. Status and log refresh every 2 s. The setup network's page shows the same,
  which helps when the bridge can't join your Wi-Fi.
- **Calls on the page:** the call in progress or the last one: internet or game, how long, the modem's `CONNECT`
  line, bytes from and to the Saturn, the Saturn's IP (internet calls, always 192.168.167.2) or the opponent's
  address (game calls). **Hang up** ends the call. **Record a call** keeps the bytes of the call in progress, or
  else the next one, up to 64 KB; **Download recording** gives a `.pcap` file for Wireshark. Internet calls open as
  PPP, with LCP, IPCP and the Saturn's web traffic decoded. Game calls hold the raw modem bytes: the first byte of
  each packet is 0 from the Saturn, 1 to it.
- **Changing networks later:** while the bridge is running, hold the DevKit's **BOOT** button for 3 seconds, then let
  go. It restarts with the setup page open. Any call in progress is cut. If nothing is saved within 10 minutes, it
  restarts with the old settings.
- **From a PC instead:** copy `data/config.example.json` to `data/config.json`, fill it in and run
  `pio run -t uploadfs`. This overwrites whatever the setup page saved.
- **Name on your network:** `hostname` in `data/config.json` (optional, 1–32 letters, digits or `-`) is the name
  the bridge gives your router, shown in its list of devices. Without it, the bridge shows up as `espressif`. The
  setup page keeps it when you change networks.
- **IP address:** automatic (DHCP) by default. For a fixed one, choose **Manual** under **IP address** on the Wi-Fi tab,
  which starts from the current settings, or fill in `ip_address`, `netmask`, `gateway` and `dns_server` in
  `data/config.json`. Pick an address outside your router's DHCP range: the bridge doesn't check whether another
  device uses it. If the bridge can't be reached afterwards, hold **BOOT** for 3 seconds and change it on the setup
  page. Joining a different Wi-Fi network from the setup page goes back to DHCP.
- **IPv4 only:** the Saturn, the games' packet format and the match server have no IPv6, so the bridge needs an IPv4
  address. A network that offers both works.
- **DNS override:** `dns_override` in `data/config.json` (optional) sends names the Saturn looks up to addresses
  you choose, during internet calls only: `"dns_override": ["www.sega.com=192.168.1.50"]`, one `"name=address"` per
  entry, up to 8. Use it to point a game's old server at a new one, such as the NetLink lobby pages that
  games like Daytona USA CCE NetLink Edition load from `www.sega.com`
  ([netlink-zone](https://github.com/willll/netlink-zone) is such a server). With it set, the bridge is the Saturn's
  DNS server: it answers those names itself, asks your router for the others, and logs each name the Saturn
  looks up. The Bridge tab shows the setting. The setup page keeps it when you change networks.

  An entry can also redirect URLs: `"http://www.sega.com/netlink/=http://192.168.1.50:8080/zone/"`. The bridge
  then answers that host itself and replies to the Saturn's request with an HTTP redirect to the new URL, plus
  the rest of the path: `/netlink/lobby/daytona/index.html` goes to `http://192.168.1.50:8080/zone/lobby/daytona/index.html`.
  End the first URL with `/` to move a folder; without one, `http://host` moves the whole site. The first
  matching entry wins. Other paths on that host get "not found". Only `http://`, since the Saturn has no HTTPS,
  and a name entry for the same host takes precedence over its URL entries.
- **NetLink Zone:** the Bridge tab's **NetLink Zone server** field (optional), or
  `"netlink_zone": "http://192.168.1.50:8080"` in `data/config.json`, names a
  [netlink-zone](https://github.com/willll/netlink-zone) server. The bridge then sends `www.sega.com` there
  itself (unless a `dns_override` entry already names that host), so the games' lobby pages need no other
  setting, and asks it about every number the Saturn dials: see [NetLink Zone games](#dialing-from-the-saturn).
  Enter an IP address or a URL, with the port if it isn't 80 (`192.168.1.50:8080`), and press **Save and
  restart**, which cuts any call in progress. Leave it blank for no zone. Only `http://`, not `https://`.

## Dialing from the Saturn

| Dial | What happens |
|------|--------------|
| A game ID from NetLink Zone, with `netlink_zone` set | NetLink game, relayed by the zone (see below) |
| Any normal number, e.g. `5551234` | Internet via PPP (NetLink browser). Use any username and password |
| `0` or `00` | NetLink game: wait for a direct call, or for a NetLink Zone game (see below) |
| `#0XX#` | NetLink game: wait for a direct call, and register on the match server for game `XX` |
| `#NXX#` (N = 1–9) | NetLink game: ask the match server for a player waiting on game `XX` |
| `000XX`, with `netlink_zone` set | NetLink game `XX`, from a disc patched to take any player name. The zone finds the opponent; the bridge then sends `RING` to one player and `DIAL` to the other, which makes that one the caller |
| `#a*b*c*d#` or `#aaabbbcccddd#` | NetLink game: call the opponent at IP address a.b.c.d |
| `*70` | Ignored (call-waiting prefix). The dial tone keeps going for the real number |
| Other `#…#` numbers (XBAND) | Not supported, not answered |

With `netlink_zone` set, `#0XX#` and `#NXX#` go to the zone, which joins the two players, and never to the public match
server. If the zone doesn't answer, the call isn't answered either.

NetLink games use the NetLink Revival protocol, so the opponent can be another one of these bridges or a
DreamPi.
- **Direct calls:** the waiting player's router must forward **TCP 65432** and **UDP 20001** to the ESP32's LAN IP.
  Give the ESP32 a fixed DHCP reservation so the forward keeps working. The caller dials the waiting player's
  public IP.
- **NetLink Zone games:** with `netlink_zone` set, every all-digit number the Saturn dials goes to the zone first. One
  player dials: **Dial** in the chat, or on the page of a game opened in the lobby, with any short number (type one
  digit but `0` the first time; the game remembers it). The other waits: in Daytona a real Saturn does so with
  **Wait, on a real Saturn** on the lobby page, whose game calls `0`. The bridge then keeps the Saturn on the line, up to
  10 minutes, and sends it `RING` and `CONNECT` when the opponent dials. Two real Saturns have raced this way.
  Each bridge sends the game to the zone, which passes the data between them: neither player needs a port forward, only
  the zone's server (UDP 20000). Any other number, or no answer from the zone within 3 s, goes on as the table says.
  The game data isn't encrypted: [the options, compared](encryption.md).
- **Zone lobby, for discs patched to take any player name (`000XX`):** the Call tab's **Lobby** link opens the zone's list
  of players, where you can pick your opponent. Set your name on the Bridge tab, or as `player` in `data/config.json`. The
  link holds a random key, new at each start, that stands for this bridge: don't share it. The bridge sends the name and
  the key to the zone with every number it asks the zone about.
- **Matchmaking:** uses NetLink Revival's server (saturn.dreampipe.net) and Google's STUN server to find each
  player's public address. Usually no port forwarding is needed, but it can fail behind strict (symmetric) NATs,
  such as some mobile or carrier-grade connections. Both players must dial the same game id `XX`.
