# Encrypting NetLink Zone games: options compared

Design notes from December 2026. **Nothing here is built yet:** game data between the bridges and the
[netlink-zone](https://github.com/willll/netlink-zone) server is not encrypted.

## Today

```
Saturn ──phone cord── bridge ──UDP── zone ──UDP── bridge ──phone cord── Saturn
```

- The bridge asks the zone what a call is over plain HTTP, and gets a random token for the game.
- The zone pairs the two calls and forwards their UDP packets. Players never see each other's IP address.
- Someone on the path can read or change the game, and see the token. Someone who can fake the right address can
  inject data. The data is only game moves, so tampering matters more than secrecy.

## Comparison

| Option | Lag | Hides players' IPs | Extra server | Main drawback |
|---|---|---|---|---|
| **HTTPS + AES-GCM over UDP** | Same as today | Yes | None | The packet format is ours to design carefully |
| DTLS (TLS for UDP) | About the same | Yes | None | Python has no built-in support: the zone needs a library |
| WebSocket over HTTPS | Stalls when a packet is lost (TCP) | Yes | None | Bad for games; needs a WebSocket library on both sides |
| WireGuard (VPN) | About the same | Yes, if the server keeps players apart | None | Third-party library on the bridge, keys to set up for every player |
| WebRTC data channels | Can be lower, when direct | Only through a relay | TURN | Heavy: ICE, DTLS and SCTP for about 3 KB/s |

None of these stops a hostile opponent, who is a legitimate end of the call.

## Preferred: HTTPS + AES-GCM over UDP

1. The bridge asks `/netlink/dial` over HTTPS. The certificate proves it is talking to the real zone.
2. The zone answers with the token, as now, plus a random key for that game.
3. Each bridge encrypts its packets, with a counter and a 16-byte tag: about 24 bytes more per packet. The other
   bridge drops anything altered, faked or repeated.
4. The zone forwards the packets without decrypting them.

Why: no added lag, a small change on both sides, AES hardware in the ESP32-S3, and firmware that already makes HTTPS
calls (to the match server).

Rules for building it:

- **Never reuse a key and counter:** it breaks AES-GCM. Each call and each direction needs its own key, also after a
  redial of the same game.
- **Never fall back to unencrypted** once the zone's address is `https://`.
- **Serve HTTPS from the zone itself** (Python's `ssl`), not from a proxy on the same machine. The zone trusts requests
  from its own machine to name their player (`?ip=`), so through a proxy anyone could pose as someone else.

What it needs: a domain name and certificate (or, on a home network, a bridge told to trust the zone's own
certificate), and the `cryptography` library for the emulator's modem.

What it doesn't cover:

- The zone hands out the keys, so whoever runs it could read games.
- The lobby pages and chat stay unencrypted, with the stored password the Saturn's browser sends: the Saturn has no
  HTTPS. Of these options, only WireGuard would cover them, between the bridge and the server.
- Direct and match server calls stay as they are, to work with DreamPi.

## WebRTC

For:

- Always encrypted, with no packet format to design.
- Can run without waiting for lost packets, unlike a WebSocket.
- Players connect directly when both routers allow it, and the zone then never carries the game.

Against:

- The bridges must first exchange connection details and certificate fingerprints through the zone. That still needs
  HTTPS, or someone on the path could swap them.
- Some routers block direct connections, so it needs a TURN server too, such as coturn.
- Players see each other's IP address, unless everything goes through TURN.
- More code and memory on the bridge, and a large library (such as `aiortc`) for the emulator's modem. Not checked: the
  size of a WebRTC library on the ESP32-S3, and how it runs next to the modem code.

It becomes the better choice if real games lag because the zone is far from both players, or to support an emulator in
a web browser.

## Before choosing

Play a few real games through the zone unencrypted first. They show whether lag is a problem, and keep encryption bugs
apart from modem ones.
