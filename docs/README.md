# Saturn modem bridge: build

Everything except the modem goes on one perfboard and runs from one 5V USB charger: the ESP32-S3, a USB-A socket for
the RD02-D400 modem, and the line voltage inducer from
[SEGA SATURN Modem PART 1](https://willll.github.io/ssmodem_part1). The modem keeps its case and gets one small
change: a cut trace and a 2-wire lead out to the board. Its own RJ11 jack is the only one, and the Saturn plugs
into it with a phone cord.

## Schematic

![Schematic](schematic.svg)

## Perfboard layout

![Perfboard layout, top view](layout.svg)

A suggested placement on an 88 × 48 mm perfboard, seen from the top, with wires coloured by net. All wiring runs on
the underside, including under the socketed DevKit. The DevKit's USB ports sit over the left edge, J1 over the
bottom edge, and J2 near the right edge.

Bridge board connections (wire from this list; the diagrams illustrate it):

| Net | Connects |
|-----|----------|
| +5V | U1 5V, J1 pin 1 (VBUS), C1 +, U3 IN+ |
| GND | U1 GND, J1 pin 4, C1 −, U3 IN-, U3 OUT-, R1 end 1 |
| D- | U1 GPIO19, J1 pin 2 |
| D+ | U1 GPIO20, J1 pin 3 |
| +9V | U3 OUT+, C2 +, J2 pin 2 |
| INJ | R1 end 2, C2 −, J2 pin 1 |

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
- **USB:** J1 puts the modem on the ESP32-S3's native USB pins (GPIO19 = D-, GPIO20 = D+). The firmware runs
  that port as a USB host. VBUS comes straight from the 5V rail, so no OTG pad or adapter is needed.
- **Line voltage:** U3 raises 5V to 9V. Through J2 and the lead, that voltage sits in series with line pin 3,
  between the RJ11 jack and the modem circuit. R1 limits the line current, and C2 lets the audio pass around U3.
  Line current only flows while both the Saturn and the modem are off-hook.
- **C1** absorbs the surge when the line goes off-hook, so the ESP32 doesn't brown out.

Pin notes:
- On an ESP32-S3-DevKitC-1 layout, GPIO19 and GPIO20 are at the USB end of one header, and 5V and GND are at the
  same end of the other header. Clones vary, so go by the silkscreen.
- Leave the DevKit's own native USB-C port empty. It shares GPIO19/20 with J1.

## Alternative: bare modem PCB on the perfboard

![Alternative layout with the bare modem PCB](layout-bare.svg)

Same circuit as the schematic, without the modem case, J1 or J2. It makes one board on about 90 × 72 mm, with the
modem's RJ11 jack over the right edge.

- **Mounting:** the modem PCB has parts on both sides and no mounting holes. Fix it on insulating double-sided foam
  tape (2–3 mm) or nylon standoffs glued to the board, with the jack overhanging the edge so the phone cord fits.
- **USB:** desolder the modem's USB cable and run four short wires from its pads to the DevKit: red to 5V,
  white to GPIO19 (D-), green to GPIO20 (D+), black to GND. Note which pad each colour sat on before you
  desolder, and check with a multimeter. The pad order in the drawing is a placeholder. Twist D+ and D- and keep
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
| J2 | 1 | 2-pin JST connector pair (board header and cable plug) | For the lead from the modem |
| R1 | 1 | 330–380 Ω resistor, 1% | Line current limit |
| C1 | 1 | 1000 µF 10V (or higher) electrolytic | 5V bulk capacitor, mounted near J1 |
| C2 | 1 | 0.47 µF 50V electrolytic | Mind its polarity |
| — | 2 | 1×22 female pin header | Socket for U1, so the DevKit stays removable |
| — | 1 | Perfboard, about 9×5 cm | |
| — | 1 | RJ11–RJ11 phone cord | Modem to Saturn |
| — | 1 | 5V 2A USB-C charger | Feeds the DevKit's COM port. Total draw is about 650 mA peak |
| — | — | Hookup wire, thin 2-wire lead, solder, acrylic or silicone coating | Twist the D+/D- wires together and keep them under 10 cm |

## Bring-up

Do each step before the next.

1. **Before you plug anything into J2 or J1:** power the board with the charger on COM. Measure U3's OUT+ to OUT- and
   turn the trimmer until it reads 9V. These modules ship set to anything. Then check that J1's VBUS to GND reads
   4.5–5V.
2. **Modem:** plug the modem into J1 and its lead into J2.
3. **Flash and run:** flash with `pio run -t upload`, set up Wi-Fi (see below), then watch `pio device monitor`. The
   log should show the modem connecting. Then plug the Saturn into the modem's RJ11 jack.
4. **Line voltage:** when the log says `Dial tone on`, the Saturn's line pins should read 3–9V.
5. If the log shows `Brownout detector was triggered`, use a stronger charger or a larger C1.

**Never connect the modified modem to a real phone line.** The line is tied to the board's ground, and a real line
carries 48V plus a 90V ring signal.

## Wi-Fi setup

- **Setup page:** with no Wi-Fi saved, or when the saved network can't be reached within 60 s of boot, the bridge
  opens an open Wi-Fi network called **SaturnBridge-Setup**. Join it from a phone or PC and the setup page opens by
  itself, like a hotel Wi-Fi sign-in page. If it doesn't, open **http://192.168.4.1**. Enter your network name and
  password, and press **Save and restart**.
  - Only 2.4 GHz networks work.
  - Phones may warn that the setup network has no internet; stay connected anyway, or the phone may switch away.
  - The setup network closes as soon as the bridge connects to your Wi-Fi.
- **From a PC instead:** fill in `data/config.json` and run `pio run -t uploadfs`. This overwrites whatever the
  setup page saved.

## Dialing from the Saturn

| Dial | What happens |
|------|--------------|
| Any normal number, e.g. `5551234` | Internet via PPP (NetLink browser). Use any username and password |
| `0` or `00` | NetLink game: wait for a direct call |
| `#0XX#` | NetLink game: wait for a direct call, and register on the match server for game `XX` |
| `#NXX#` (N = 1–9) | NetLink game: ask the match server for a player waiting on game `XX` |
| `#a*b*c*d#` or `#aaabbbcccddd#` | NetLink game: call the opponent at IP address a.b.c.d |
| `*70` | Ignored (call-waiting prefix). The dial tone keeps going for the real number |
| Other `#…#` numbers (XBAND) | Not supported, not answered |

NetLink games use the NetLink Revival protocol, so the opponent can be another one of these bridges or a
DreamPi.
- **Direct calls:** the waiting player's router must forward **TCP 65432** and **UDP 20001** to the ESP32's LAN IP.
  Give the ESP32 a fixed DHCP reservation so the forward keeps working. The caller dials the waiting player's
  public IP.
- **Matchmaking:** uses NetLink Revival's server (saturn.dreampipe.net) and Google's STUN server to find each
  player's public address. Usually no port forwarding is needed, but it can fail behind strict (symmetric) NATs,
  such as some mobile or carrier-grade connections. Both players must dial the same game id `XX`.
