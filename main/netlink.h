// NetLink Revival compatible peer-to-peer: dial strings and UDP packet format of
// github.com/eaudunord/Netlink tunnel/netlink.py, so an ESP bridge can play a DreamPi.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum dial_mode { DIAL_PPP, DIAL_IGNORE, DIAL_WAIT, DIAL_CALL, DIAL_MATCH, DIAL_UNSUPPORTED };
struct dial {
    enum dial_mode mode;
    uint8_t ip[4];  // DIAL_CALL only
    char game[3];   // matchmaking game id: DIAL_MATCH, and DIAL_WAIT from #0XX# (empty for 0 / 00)
};
struct dial dial_parse(const char *number);

// Public address from a STUN Binding response to our request with transaction id txid.
bool stun_parse(const uint8_t *b, size_t n, const uint8_t txid[12], uint8_t ip[4], uint16_t *port);
// Opponent from a match_service.php reply with status "matched" / "found opponent".
bool match_parse(const char *json, uint8_t ip[4], uint16_t *port);
// String (or number) value of a top-level key of a flat JSON object; false if missing or longer than size - 1.
bool json_get(const char *json, const char *key, char *out, size_t size);
// Writes one `"key": "value"` line that json_get reads back; end is "," or "" for the last one.
void json_put(FILE *f, const char *key, const char *value, const char *end);
// True for a DHCP hostname the router accepts: 1-32 letters, digits or '-', not starting or ending with '-'.
bool hostname_ok(const char *s);
// True if an HTTP Authorization header is "Basic <base64 of user:password>" with this user and password; an empty
// user accepts any user name.
bool basic_auth_ok(const char *header, const char *user, const char *pass);
// Decodes an HTML form value in place ("+" and %XX); false on a malformed escape.
bool url_decode(char *s);
// Captive portal DNS: reply to query q that sends every A lookup to ip (other types get no answer).
// Returns the reply length in out, 0 if q is not a single-question query.
size_t dns_answer(const uint8_t *q, size_t n, const uint8_t ip[4], uint8_t *out, size_t cap);

#define NO_CARRIER "NO CARRIER"
// Finds the modem's hang-up message in a byte stream: returns how many of its characters match so far, to pass in
// with the next bytes. Stays at strlen(NO_CARRIER) once found.
size_t no_carrier(size_t matched, const uint8_t *data, size_t n);

#define NL_PAYLOAD 128  // keeps a 5-chunk packet under netlink.py's 1024-byte recvfrom
struct nl_tx {
    uint8_t msg[5][NL_PAYLOAD + 24];
    size_t len[5];
    unsigned count, seq;
};
// Builds the UDP packet for a new chunk (n <= NL_PAYLOAD) into out (>= 1024 bytes).
size_t nl_pack(struct nl_tx *t, const uint8_t *data, size_t n, uint8_t *out);
// Writes the chunks of a received packet not seen yet, in order, to out (>= len bytes).
size_t nl_unpack(const uint8_t *pkt, size_t len, long *next_seq, uint8_t *out);
