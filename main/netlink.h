// NetLink Revival compatible peer-to-peer: dial strings and UDP packet format of
// github.com/eaudunord/Netlink tunnel/netlink.py, so an ESP bridge can play a DreamPi.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum dial_mode { DIAL_PPP, DIAL_IGNORE, DIAL_WAIT, DIAL_CALL, DIAL_MATCH, DIAL_UNSUPPORTED, DIAL_RELAY };
struct dial {
    enum dial_mode mode;
    uint8_t ip[4];  // DIAL_CALL only
    char game[3];   // matchmaking game id: DIAL_MATCH, and DIAL_WAIT from #0XX# (empty for 0 / 00)
    uint16_t relay_port;  // DIAL_RELAY: NetLink Zone's game relay (UDP, on the zone's host) and our call's token
    char token[33];
    bool ring;  // DIAL_RELAY: the Saturn called to wait, and must hear RING once the opponent is there
};
struct dial dial_parse(const char *number);
// The number as the NetLink Zone is asked for it (URL form): plain digits, or a patched disc's #0XX# or #NXX#. Else false.
bool zone_number(const char *s, char out[32]);
// NetLink Zone's answer for a game call, "relay <port> <token>[ ring]": makes d a DIAL_RELAY; false if it isn't one.
bool relay_parse(const char *body, struct dial *d);
// The host of "http://host[:port][/...]" into out; false if it doesn't fit or there is none.
bool url_host(const char *url, char *out, size_t size);
// The netlink_zone setting, "host[:port][/path]" with or without "http://" in front, as "http://..." without a "/"
// at the end into out. Empty stays empty: no zone. False if malformed or longer than size - 1.
bool zone_url_parse(const char *s, char *out, size_t size);

// Public address from a STUN Binding response to our request with transaction id txid.
bool stun_parse(const uint8_t *b, size_t n, const uint8_t txid[12], uint8_t ip[4], uint16_t *port);
// Opponent from a match_service.php reply with status "matched" / "found opponent".
bool match_parse(const char *json, uint8_t ip[4], uint16_t *port);
// String (or number) value of a top-level key of a flat JSON object; false if missing or longer than size - 1.
bool json_get(const char *json, const char *key, char *out, size_t size);
// Writes one `"key": "value"` line that json_get reads back; end is "," or "" for the last one.
void json_put(FILE *f, const char *key, const char *value, const char *end);
// The strings of a top-level array, `"key": ["a", "b"]`, into out[0], out[size], ... Returns how many: 0 if the
// key is missing, -1 if its value isn't an array of strings, an item is longer than size - 1 or there are more
// than max.
int json_get_strings(const char *json, const char *key, char *out, size_t size, int max);
// Writes n such strings as one `"key": ["a", "b"]` line that json_get_strings reads back.
void json_put_strings(FILE *f, const char *key, const char *items, size_t size, int n, const char *end);
// True for a DHCP hostname the router accepts: 1-32 letters, digits or '-', not starting or ending with '-'.
bool hostname_ok(const char *s);
// True for a player name NetLink Zone's lobby takes: 1-16 letters, digits, '-' or '_'.
bool player_ok(const char *s);

// Makes such a name out of the login a Saturn dials in with: up to the '@', without what a name can't have. "" if nothing is left.
void login_name(const char *login, size_t len, char name[17]);
// Manual IP settings as text, a.b.c.d each: address, netmask, gateway, DNS server. Into out; false if one is malformed
// or the bridge couldn't be reached with them (bad netmask, gateway outside the network, network or broadcast address).
bool static_ip_parse(const char s[4][16], uint8_t out[4][4]);
// True if an HTTP Authorization header is "Basic <base64 of user:password>" with this user and password; an empty
// user accepts any user name.
bool basic_auth_ok(const char *header, const char *user, const char *pass);
// Decodes an HTML form value in place ("+" and %XX); false on a malformed escape.
bool url_decode(char *s);
// Captive portal DNS: reply to query q that sends every A lookup to ip (other types get no answer).
// Returns the reply length in out, 0 if q is not a single-question query.
size_t dns_answer(const uint8_t *q, size_t n, const uint8_t ip[4], uint8_t *out, size_t cap);

// Name asked by a single-question DNS query, as "www.sega.com"; false if malformed or longer than size - 1.
bool dns_query_name(const uint8_t *q, size_t n, char *out, size_t size);
struct dns_override {
    char name[64];
    uint8_t ip[4];
};
// Parses one entry of config.json's dns_override array, "name=a.b.c.d"; false if malformed.
bool dns_override_parse(const char *s, struct dns_override *o);
// A dns_override entry "http://host/path=http://elsewhere/page": the bridge answers the Saturn's request for
// any URL starting with http://host/path with a redirect to the new URL plus the rest of the path.
struct url_redirect {
    char host[64];
    char path[128];
    char to[160];
};
// Parses one such entry; false if malformed (not http://, a port, spaces or control characters, too long).
bool url_redirect_parse(const char *s, struct url_redirect *r);
// The Location for a request (Host header, with or without ":80", and URI) from the first matching redirect;
// NULL if none matches or out is too small.
const char *url_redirect_find(const struct url_redirect *r, int n, const char *host, const char *uri, char *out,
                              size_t size);

#define NO_CARRIER "NO CARRIER"
// Finds the modem's hang-up message in a byte stream: returns how many of its characters match so far, to pass in
// with the next bytes. Stays at strlen(NO_CARRIER) once found.
size_t no_carrier(size_t matched, const uint8_t *data, size_t n);
// The same for the "ata\r" with which the Saturn's game answers a RING: true once it came whole.
bool ata_seen(size_t *matched, const uint8_t *data, size_t n);
// Keeps an opponent from sending our modem its escape, "+++" alone after a pause, and then commands: drops the third
// "+" of a burst that holds nothing else. paused: this data comes after a pause. state: 0 at first, kept between calls.
// Works in place and returns the new length.
size_t escape_filter(unsigned *state, bool paused, uint8_t *data, size_t n);

// Recording of a call: records of time (us), direction (0 from the Saturn, 1 to it), length and bytes.
// Appends one to buf and returns the new length, or used unchanged if it doesn't fit in cap.
size_t cap_record(uint8_t *buf, size_t cap, size_t used, int64_t t, int dir, const uint8_t *data, size_t n);
typedef void cap_put(void *ctx, const void *data, size_t n);
// Writes a recording as a pcap file through put: an internet call as PPP frames with their direction
// (LINKTYPE_PPP_WITH_DIR, decoded by Wireshark), a game call as the raw bytes after a direction byte
// (LINKTYPE_USER0). False if out of memory.
bool cap_pcap(const uint8_t *rec, size_t used, bool ppp, cap_put *put, void *ctx);

// For the web page: a byte count in the largest unit it fills, with 3 digits ("512 B", "1.23 KB", "146 KB",
// "1.00 MB"), and seconds in the two largest units ("42s", "5m 12s", "3h 05m", "2d 04h"). Return out.
const char *fmt_size(char *out, size_t size, uint64_t bytes);
const char *fmt_duration(char *out, size_t size, int64_t seconds);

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
