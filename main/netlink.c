#ifndef _GNU_SOURCE
#define _GNU_SOURCE  // memmem
#endif
#include "netlink.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DATA_SPLIT "<dataSplit>"
#define PACKET_SPLIT "<packetSplit>"

// "192168001020" -> 192.168.1.20, the format the match server uses.
static bool ip12_parse(const char *s, uint8_t ip[4])
{
    unsigned o[4];
    if (strlen(s) != 12 || strspn(s, "0123456789") != 12 || sscanf(s, "%3u%3u%3u%3u", &o[0], &o[1], &o[2], &o[3]) != 4 ||
        (o[0] | o[1] | o[2] | o[3]) > 255)
        return false;
    for (int i = 0; i < 4; i++) ip[i] = o[i];
    return true;
}

struct dial dial_parse(const char *s)
{
    struct dial d = {.mode = DIAL_UNSUPPORTED};
    size_t n = strlen(s);
    unsigned o[4];
    if (!strcmp(s, "0") || !strcmp(s, "00")) d.mode = DIAL_WAIT;
    else if (!strcmp(s, "*70")) d.mode = DIAL_IGNORE;  // "disable call waiting", the real number follows
    else if (!n || s[0] != '#' || s[n - 1] != '#') d.mode = DIAL_PPP;
    else {
        char b[32];
        size_t m = 0, digits = 0;
        for (; *s; s++)
            if (*s != '#' && m < sizeof(b) - 1) b[m++] = *s;
        b[m] = 0;
        for (size_t i = 0; i < m; i++) digits += isdigit((unsigned char)b[i]) != 0;
        if (m == 3 && digits == 3) {  // #0XX#: wait (and register for a match), #NXX#: ask for a match
            d.mode = b[0] == '0' ? DIAL_WAIT : DIAL_MATCH;
            memcpy(d.game, b + 1, 3);
        } else if (m == 12 && digits == 12) {
            if (ip12_parse(b, d.ip)) d.mode = DIAL_CALL;
        } else if (digits == m - 3 && sscanf(b, "%u*%u*%u*%u", &o[0], &o[1], &o[2], &o[3]) == 4) {
            d.mode = (o[0] | o[1] | o[2] | o[3]) <= 255 ? DIAL_CALL : DIAL_UNSUPPORTED;
            for (int i = 0; i < 4; i++) d.ip[i] = o[i];
        }
        // Anything else (XBAND...) is not supported.
    }
    return d;
}

size_t nl_pack(struct nl_tx *t, const uint8_t *data, size_t n, uint8_t *out)
{
    memmove(t->msg[1], t->msg[0], 4 * sizeof(t->msg[0]));
    memmove(&t->len[1], &t->len[0], 4 * sizeof(t->len[0]));
    memcpy(t->msg[0], data, n);
    t->len[0] = n + sprintf((char *)t->msg[0] + n, DATA_SPLIT "%u", t->seq++);
    if (t->count < 5) t->count++;
    size_t o = 0;
    for (unsigned i = 0; i < t->count; i++) {  // newest first, like netlink.py
        if (i) {
            memcpy(out + o, PACKET_SPLIT, strlen(PACKET_SPLIT));
            o += strlen(PACKET_SPLIT);
        }
        memcpy(out + o, t->msg[i], t->len[i]);
        o += t->len[i];
    }
    return o;
}

size_t nl_unpack(const uint8_t *pkt, size_t len, long *next_seq, uint8_t *out)
{
    const uint8_t *p[8], *end = pkt + len;
    size_t pl[8], o = 0;
    long seq[8];
    int count = 0;
    for (const uint8_t *s = pkt; s < end && count < 8;) {
        const uint8_t *e = memmem(s, end - s, PACKET_SPLIT, strlen(PACKET_SPLIT));
        if (!e) e = end;
        const uint8_t *d = memmem(s, e - s, DATA_SPLIT, strlen(DATA_SPLIT));
        if (d && d + strlen(DATA_SPLIT) < e) {
            long v = 0;
            const uint8_t *q = d + strlen(DATA_SPLIT);
            for (; q < e && isdigit(*q); q++) v = v * 10 + (*q - '0');
            if (q == e) {
                p[count] = s;
                pl[count] = d - s;
                seq[count++] = v;
            }
        }
        s = e + strlen(PACKET_SPLIT);
    }
    // Same recovery as netlink.py: replay missed chunks oldest first, else jump to the newest.
    while (count) {
        int i = 0;
        while (i < count && seq[i] != *next_seq) i++;
        if (i == count) i = 0;
        if (seq[i] < *next_seq) break;
        *next_seq = seq[i] + 1;
        memcpy(out + o, p[i], pl[i]);
        o += pl[i];
        if (i == 0) break;
    }
    return o;
}

size_t no_carrier(size_t matched, const uint8_t *data, size_t n)
{
    for (size_t i = 0; i < n && matched < strlen(NO_CARRIER); i++)
        matched = data[i] == NO_CARRIER[matched] ? matched + 1 : data[i] == 'N';
    return matched;
}

bool stun_parse(const uint8_t *b, size_t n, const uint8_t txid[12], uint8_t ip[4], uint16_t *port)
{
    static const uint8_t cookie[4] = {0x21, 0x12, 0xA4, 0x42};
    if (n < 20 || b[0] != 0x01 || b[1] != 0x01 || memcmp(b + 8, txid, 12)) return false;  // Binding success
    size_t end = 20 + (b[2] << 8 | b[3]);
    if (end > n) return false;
    for (size_t i = 20; i + 4 <= end;) {
        unsigned type = b[i] << 8 | b[i + 1], len = b[i + 2] << 8 | b[i + 3];
        const uint8_t *v = b + i + 4;
        if (i + 4 + len > end) break;
        bool x = type == 0x0020 || type == 0x8020;  // XOR-MAPPED-ADDRESS (0x8020: old draft, as pystun accepts)
        if ((x || type == 0x0001) && len >= 8 && v[1] == 0x01) {  // IPv4
            *port = (v[2] << 8 | v[3]) ^ (x ? 0x2112 : 0);
            for (int k = 0; k < 4; k++) ip[k] = v[4 + k] ^ (x ? cookie[k] : 0);
            return true;
        }
        i += 4 + ((len + 3) & ~3u);
    }
    return false;
}

// shortcut: flat JSON only, no \u escapes; enough for config.json and the match server's replies.
static const char *json_scalar(const char *j, const char *key, char *out, size_t size)
{
    const char *p = j;
    if (key) {
        char k[40];
        snprintf(k, sizeof(k), "\"%s\"", key);
        for (p = strstr(j, k); p; p = strstr(p + 1, k)) {  // must be followed by ':', not a string value
            const char *q = p + strlen(k);
            while (isspace((unsigned char)*q)) q++;
            if (*q == ':') {
                p = q + 1;
                break;
            }
        }
        if (!p) return NULL;
    }
    while (isspace((unsigned char)*p) || *p == '[' || *p == ',') p++;
    bool quoted = *p == '"';
    p += quoted;
    size_t n = 0;
    while (*p && (quoted ? *p != '"' : isdigit((unsigned char)*p))) {
        if (quoted && *p == '\\' && p[1]) p++;  // \" \\ \/
        if (n == size - 1) return NULL;          // too long
        out[n++] = *p++;
    }
    out[n] = 0;
    if (quoted && *p++ != '"') return NULL;
    return quoted || n ? p : NULL;
}

bool json_get(const char *json, const char *key, char *out, size_t size)
{
    return json_scalar(json, key, out, size) != NULL;
}

void json_put(FILE *f, const char *key, const char *value, const char *end)
{
    fprintf(f, "  \"%s\": \"", key);
    for (; *value; value++) {
        if (*value == '"' || *value == '\\') fputc('\\', f);
        fputc(*value, f);
    }
    fprintf(f, "\"%s\n", end);
}

bool match_parse(const char *j, uint8_t ip[4], uint16_t *port)
{
    char status[32], addr[16], prt[8];
    const char *p;
    if (!json_scalar(j, "status", status, sizeof(status)) || (strcmp(status, "matched") && strcmp(status, "found opponent")) ||
        !(p = json_scalar(j, "opponent ip_address", addr, sizeof(addr))) || !json_scalar(p, NULL, prt, sizeof(prt)) ||
        !ip12_parse(addr, ip))
        return false;
    long v = atol(prt);
    *port = v;
    return v > 0 && v <= 65535;
}

bool hostname_ok(const char *s)
{
    size_t n = strlen(s);
    if (n < 1 || n > 32 || s[0] == '-' || s[n - 1] == '-') return false;
    for (; *s; s++)
        if (!isalnum((unsigned char)*s) && *s != '-') return false;
    return true;
}

bool basic_auth_ok(const char *header, const char *user, const char *pass)
{
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char out[128];
    size_t n = 0;
    unsigned acc = 0, bits = 0;
    if (strncmp(header, "Basic ", 6)) return false;
    for (const char *p = header + 6; *p && *p != '='; p++) {
        const char *c = strchr(b64, *p);
        if (!c || n == sizeof(out)) return false;
        acc = (acc << 6 | (unsigned)(c - b64)) & 0xffff;
        if ((bits += 6) >= 8) out[n++] = acc >> (bits -= 8);
    }
    const char *colon = memchr(out, ':', n);  // the user name can't hold a colon, the password can
    size_t len = strlen(pass), ulen = strlen(user);
    return colon && (!ulen || ((size_t)(colon - out) == ulen && !memcmp(out, user, ulen))) &&
           (size_t)(out + n - colon - 1) == len && !memcmp(colon + 1, pass, len);
}

bool url_decode(char *s)
{
    char *o = s;
    for (; *s; s++) {
        unsigned v;
        if (*s == '+') {
            *o++ = ' ';
        } else if (*s == '%') {
            if (!isxdigit((unsigned char)s[1]) || !isxdigit((unsigned char)s[2]) || sscanf(s + 1, "%2x", &v) != 1 || !v)
                return false;
            *o++ = v;
            s += 2;
        } else {
            *o++ = *s;
        }
    }
    *o = 0;
    return true;
}

size_t dns_answer(const uint8_t *q, size_t n, const uint8_t ip[4], uint8_t *out, size_t cap)
{
    if (n < 12 || (q[2] & 0x80) || q[4] || q[5] != 1) return 0;  // must be a query with one question
    size_t i = 12;
    while (i < n && q[i]) {
        if (q[i] & 0xC0) return 0;  // no compression in questions
        i += q[i] + 1;
    }
    if (i + 5 > n) return 0;
    i += 5;  // root label, QTYPE, QCLASS
    bool a = q[i - 4] == 0 && q[i - 3] == 1;
    size_t len = i + (a ? 16 : 0);
    if (len > cap) return 0;
    memcpy(out, q, i);
    out[2] = 0x81;  // response, recursion desired
    out[3] = 0x80;  // recursion available, no error
    memset(out + 6, 0, 6);
    if (a) {
        static const uint8_t rr[12] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4};  // name ptr, A, IN, TTL 60, len 4
        out[7] = 1;
        memcpy(out + i, rr, sizeof(rr));
        memcpy(out + i + 12, ip, 4);
    }
    return len;
}
