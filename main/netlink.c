#ifndef _GNU_SOURCE
#define _GNU_SOURCE  // memmem
#endif
#include "netlink.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define DATA_SPLIT "<dataSplit>"
#define PACKET_SPLIT "<packetSplit>"
#define NL_LATE 256  // chunks: a packet this far behind isn't a repeat, each chunk is resent in the next 4 packets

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

bool zone_number(const char *s, char out[32])
{
    size_t n = strlen(s), digits = strspn(s, "0123456789");
    if (n && digits == n && n < 32) strcpy(out, s);
    else if (n == 5 && s[0] == '#' && strspn(s + 1, "0123456789") == 3 && s[4] == '#') sprintf(out, "%%23%.3s%%23", s + 1);
    else return false;
    return true;
}

bool relay_parse(const char *body, struct dial *d)
{
    unsigned port;
    char token[sizeof(d->token)];
    int end = 0;
    if (sscanf(body, "relay %u %32[0-9a-f]%n", &port, token, &end) != 2 || !port || port > 65535) return false;
    bool ring = !strcmp(body + end, " ring");
    if (body[end] && !ring) return false;
    d->mode = DIAL_RELAY;
    d->relay_port = port;
    strcpy(d->token, token);
    d->ring = ring;
    return true;
}

bool url_host(const char *url, char *out, size_t size)
{
    if (strncmp(url, "http://", 7)) return false;
    size_t n = strcspn(url + 7, ":/");
    if (!n || n >= size) return false;
    memcpy(out, url + 7, n);
    out[n] = 0;
    return true;
}

bool zone_url_parse(const char *s, char *out, size_t size)
{
    static const char host_chars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_";
    if (!strncasecmp(s, "http://", 7)) s += 7;
    else if (!*s) return size && !(*out = 0);
    size_t n = strlen(s), host = strspn(s, host_chars);
    if (n && s[n - 1] == '/') n--;
    if (!host || host >= 64 || n + 8 > size) return false;  // 64: the relay's host buffer
    const char *p = s + host;
    if (*p == ':') {
        size_t digits = strspn(++p, "0123456789");
        long port = digits && digits <= 5 ? atol(p) : 0;
        if (port < 1 || port > 65535) return false;
        p += digits;
    }
    if (*p && *p != '/') return false;
    for (; *p; p++)
        if (*p <= ' ' || *p > '~' || strchr("\"<>\\?#", *p)) return false;  // it goes in URLs and a redirect
    snprintf(out, size, "http://%.*s", (int)n, s);
    return true;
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
            const uint8_t *q = d + strlen(DATA_SPLIT), *max = q + 9;  // 9 digits always fit a long; more is refused
            for (; q < e && q < max && isdigit(*q); q++) v = v * 10 + (*q - '0');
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
        // Just behind: a repeat. Far behind: a forged packet made us jump ahead, so follow the real ones again.
        if (seq[i] < *next_seq && *next_seq - seq[i] <= NL_LATE) break;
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

bool ata_seen(size_t *matched, const uint8_t *data, size_t n)
{
    static const char ata[] = "ata\r";
    for (size_t i = 0; i < n && *matched < 4; i++) {
        if (data[i] == ata[*matched]) ++*matched;
        else *matched = data[i] == 'a' ? 1 : *matched == 3 && data[i] == 't' ? 2 : 0;  // "atata": the end may start it
    }
    return *matched == 4;
}

size_t escape_filter(unsigned *state, bool paused, uint8_t *data, size_t n)
{
    size_t out = 0;
    // How many "+" came since a pause; 3: other data came too, so it's no escape until the next pause. The count
    // survives a pause: the modem also takes "+" one by one, up to 1 s apart.
    if (paused && *state == 3) *state = 0;
    for (size_t i = 0; i < n; i++) {
        if (*state < 3) {
            if (data[i] != '+') *state = 3;
            else if (*state == 2) continue;
            else ++*state;
        }
        data[out++] = data[i];
    }
    return out;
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

// shortcut: flat JSON only (arrays of strings at most), no \u escapes; enough for config.json and the match
// server's replies.
// Where the value of a top-level key starts, after its ':'; NULL if the key is missing.
static const char *json_value(const char *j, const char *key)
{
    char k[40];
    snprintf(k, sizeof(k), "\"%s\"", key);
    for (const char *p = strstr(j, k); p; p = strstr(p + 1, k)) {  // must be followed by ':', not a string value
        const char *q = p + strlen(k);
        while (isspace((unsigned char)*q)) q++;
        if (*q == ':') return q + 1;
    }
    return NULL;
}

static const char *json_scalar(const char *j, const char *key, char *out, size_t size)
{
    const char *p = key ? json_value(j, key) : j;
    if (!p) return NULL;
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

int json_get_strings(const char *json, const char *key, char *out, size_t size, int max)
{
    const char *p = json_value(json, key);
    if (!p) return 0;
    while (isspace((unsigned char)*p)) p++;
    if (*p++ != '[') return -1;
    for (int n = 0;; n++) {
        while (isspace((unsigned char)*p)) p++;
        if (*p == ']' && !n) return 0;
        if (n == max || *p != '"' || !(p = json_scalar(p, NULL, out + n * size, size))) return -1;
        while (isspace((unsigned char)*p)) p++;
        if (*p == ']') return n + 1;
        if (*p++ != ',') return -1;
    }
}

static void json_string(FILE *f, const char *value)
{
    fputc('"', f);
    for (; *value; value++) {
        if (*value == '"' || *value == '\\') fputc('\\', f);
        fputc(*value, f);
    }
    fputc('"', f);
}

void json_put(FILE *f, const char *key, const char *value, const char *end)
{
    fprintf(f, "  \"%s\": ", key);
    json_string(f, value);
    fprintf(f, "%s\n", end);
}

void json_put_strings(FILE *f, const char *key, const char *items, size_t size, int n, const char *end)
{
    fprintf(f, "  \"%s\": [", key);
    for (int i = 0; i < n; i++) {
        if (i) fputs(", ", f);
        json_string(f, items + i * size);
    }
    fprintf(f, "]%s\n", end);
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

bool player_ok(const char *s)
{
    size_t n = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_");
    return n >= 1 && n <= 16 && !s[n];
}

void login_name(const char *login, size_t len, char name[17])
{
    size_t n = 0;
    for (size_t i = 0; i < len && login[i] != '@' && n < 16; i++) {
        char c[2] = {login[i]};
        if (player_ok(c)) name[n++] = login[i];
    }
    name[n] = 0;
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

size_t cap_record(uint8_t *buf, size_t cap, size_t used, int64_t t, int dir, const uint8_t *data, size_t n)
{
    if (n > 0xffff || used + 11 + n > cap) return used;
    memcpy(buf + used, &t, 8);
    buf[used + 8] = dir;
    buf[used + 9] = n >> 8;
    buf[used + 10] = n;
    memcpy(buf + used + 11, data, n);
    return used + 11 + n;
}

struct hdlc {
    uint8_t buf[1600];  // MRU 1500 plus headers
    size_t n;
    bool esc;
};

// PPP in HDLC-like framing (RFC 1662): returns a frame's length without its FCS when a flag ends it, else 0.
static size_t hdlc_feed(struct hdlc *h, uint8_t c)
{
    if (c == 0x7e) {
        size_t n = h->n >= 4 && h->n <= sizeof(h->buf) ? h->n - 2 : 0;  // too long: dropped
        h->n = 0;
        h->esc = false;
        return n;
    }
    if (c == 0x7d) {
        h->esc = true;
        return 0;
    }
    if (h->n < sizeof(h->buf)) h->buf[h->n] = c ^ (h->esc ? 0x20 : 0);
    h->n++;
    h->esc = false;
    return 0;
}

static void pcap_packet(cap_put *put, void *ctx, int64_t t, uint8_t dir, const uint8_t *data, size_t n)
{
    uint32_t h[4] = {t / 1000000, t % 1000000, n + 1, n + 1};
    put(ctx, h, sizeof(h));
    put(ctx, &dir, 1);
    put(ctx, data, n);
}

bool cap_pcap(const uint8_t *rec, size_t used, bool ppp, cap_put *put, void *ctx)
{
    struct hdlc *h = calloc(2, sizeof(*h));  // one per direction
    if (!h) return false;
    struct {
        uint32_t magic;
        uint16_t major, minor;
        int32_t zone;
        uint32_t sigfigs, snaplen, linktype;
    } file = {0xa1b2c3d4, 2, 4, 0, 0, 65535, ppp ? 204 : 147};
    put(ctx, &file, sizeof(file));
    for (size_t i = 0; i + 11 <= used;) {
        int64_t t;
        memcpy(&t, rec + i, 8);
        uint8_t dir = rec[i + 8] != 0;
        size_t n = rec[i + 9] << 8 | rec[i + 10];
        const uint8_t *d = rec + i + 11;
        if (i + 11 + n > used) break;
        i += 11 + n;
        if (!ppp) pcap_packet(put, ctx, t, dir, d, n);
        else
            for (size_t k = 0; k < n; k++) {
                size_t len = hdlc_feed(&h[dir], d[k]);
                if (len) pcap_packet(put, ctx, t, dir, h[dir].buf, len);
            }
    }
    free(h);
    return true;
}

const char *fmt_size(char *out, size_t size, uint64_t bytes)
{
    static const char *const unit[] = {"B", "KB", "MB", "GB"};
    double v = bytes;
    int u = 0;
    while (u < 3 && v >= 1023.5) v /= 1024, u++;  // 1023.5 KB would print as "1024 KB"
    if (!u) snprintf(out, size, "%u B", (unsigned)bytes);
    else snprintf(out, size, v < 9.995 ? "%.2f %s" : v < 99.95 ? "%.1f %s" : "%.0f %s", v, unit[u]);
    return out;
}

const char *fmt_duration(char *out, size_t size, int64_t seconds)
{
    long long s = seconds < 0 ? 0 : seconds;
    if (s < 60) snprintf(out, size, "%llds", s);
    else if (s < 3600) snprintf(out, size, "%lldm %02llds", s / 60, s % 60);
    else if (s < 86400) snprintf(out, size, "%lldh %02lldm", s / 3600, s / 60 % 60);
    else snprintf(out, size, "%lldd %02lldh", s / 86400, s / 3600 % 24);
    return out;
}

bool dns_query_name(const uint8_t *q, size_t n, char *out, size_t size)
{
    if (n < 12 || (q[2] & 0x80) || q[4] || q[5] != 1) return false;  // a query with one question
    size_t i = 12, o = 0;
    while (i < n && q[i]) {
        size_t len = q[i];
        if ((len & 0xC0) || i + 1 + len > n || o + 1 + len >= size) return false;
        if (o) out[o++] = '.';
        memcpy(out + o, q + i + 1, len);
        o += len;
        i += 1 + len;
    }
    out[o] = 0;
    return i < n && o;
}

static bool ip4_parse(const char *s, uint8_t ip[4])
{
    unsigned a[4];
    int used = 0;
    if (strspn(s, "0123456789.") != strlen(s) ||
        sscanf(s, "%3u.%3u.%3u.%3u%n", &a[0], &a[1], &a[2], &a[3], &used) != 4 || s[used] ||
        (a[0] | a[1] | a[2] | a[3]) > 255)
        return false;
    for (int i = 0; i < 4; i++) ip[i] = a[i];
    return true;
}

bool static_ip_parse(const char s[4][16], uint8_t out[4][4])
{
    uint32_t v[4];
    for (int i = 0; i < 4; i++) {
        if (!ip4_parse(s[i], out[i])) return false;
        v[i] = (uint32_t)out[i][0] << 24 | out[i][1] << 16 | out[i][2] << 8 | out[i][3];
        if (i != 1 && (!out[i][0] || out[i][0] == 127 || out[i][0] > 223)) return false;  // not a host's address
    }
    uint32_t mask = v[1], hosts = ~mask;
    if (!mask || (hosts & (hosts + 1)) || (v[0] ^ v[2]) & mask || v[0] == v[2]) return false;
    return (v[0] & hosts) && (v[0] & hosts) != hosts && (v[2] & hosts) && (v[2] & hosts) != hosts;
}

bool dns_override_parse(const char *s, struct dns_override *o)
{
    const char *eq = strchr(s, '=');
    size_t len = eq ? (size_t)(eq - s) : 0;
    if (!len || len >= sizeof(o->name) || strcspn(s, " ,") < len || !ip4_parse(eq + 1, o->ip)) return false;
    memcpy(o->name, s, len);
    o->name[len] = 0;
    return true;
}

// Printable ASCII, no space: safe in a Location header and a request line.
static bool url_chars(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (s[i] <= ' ' || s[i] > '~') return false;
    return true;
}

bool url_redirect_parse(const char *s, struct url_redirect *r)
{
    const char *sep = strncmp(s, "http://", 7) ? NULL : strstr(s + 7, "=http://");
    if (!sep || !url_chars(s, strlen(s))) return false;
    const char *host = s + 7, *path = host + strcspn(host, "/");
    if (path > sep) path = sep;
    size_t hn = path - host, pn = sep - path, tn = strlen(sep + 1);
    if (!hn || hn >= sizeof(r->host) || strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") < hn ||
        pn >= sizeof(r->path) || tn >= sizeof(r->to) || tn == 7)
        return false;
    memcpy(r->host, host, hn);
    r->host[hn] = 0;
    if (pn) memcpy(r->path, path, pn);
    else r->path[0] = '/', pn = 1;  // "http://host" is the whole site
    r->path[pn] = 0;
    memcpy(r->to, sep + 1, tn + 1);
    return true;
}

const char *url_redirect_find(const struct url_redirect *r, int n, const char *host, const char *uri, char *out,
                              size_t size)
{
    size_t hn = strcspn(host, ":");
    if (host[hn] && strcmp(host + hn, ":80")) return NULL;
    for (int i = 0; i < n; i++) {
        size_t pn = strlen(r[i].path);
        if (strlen(r[i].host) != hn || strncasecmp(r[i].host, host, hn) || strncmp(r[i].path, uri, pn)) continue;
        size_t tn = strlen(r[i].to);  // a matched "/" goes back between the new URL and the rest of the path
        const char *slash = r[i].path[pn - 1] == '/' && r[i].to[tn - 1] != '/' ? "/" : "";
        int len = snprintf(out, size, "%s%s%s", r[i].to, slash, uri + pn);
        return len >= 0 && (size_t)len < size && url_chars(out, len) ? out : NULL;
    }
    return NULL;
}
