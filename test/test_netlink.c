// Host test: cc -I main main/netlink.c test/test_netlink.c -o /tmp/t && /tmp/t
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "netlink.h"

static void ip_is(const char *num, int a, int b, int c, int d)
{
    struct dial x = dial_parse(num);
    assert(x.mode == DIAL_CALL && x.ip[0] == a && x.ip[1] == b && x.ip[2] == c && x.ip[3] == d);
}

static struct {
    uint8_t b[512];
    size_t n;
} sink;

static void sink_put(void *ctx, const void *data, size_t n)
{
    assert(ctx == &sink && sink.n + n <= sizeof(sink.b));
    memcpy(sink.b + sink.n, data, n);
    sink.n += n;
}

int main(void)
{
    assert(dial_parse("5551234").mode == DIAL_PPP);
    assert(dial_parse("0").mode == DIAL_WAIT);
    assert(dial_parse("00").mode == DIAL_WAIT);
    assert(dial_parse("#012#").mode == DIAL_WAIT);
    char z[32];
    assert(zone_number("0", z) && !strcmp(z, "0") && zone_number("7194", z) && !strcmp(z, "7194"));
    assert(zone_number("#081#", z) && !strcmp(z, "%23081%23") && zone_number("#181#", z) && !strcmp(z, "%23181%23"));
    assert(!zone_number("", z) && !zone_number("#192*168*1*20#", z) && !zone_number("#192168001020#", z));
    assert(!zone_number("*70", z) && !zone_number("#1*1#", z) && !zone_number("1234567890123456789012345678901234", z));
    assert(dial_parse("*70").mode == DIAL_IGNORE);
    ip_is("#192*168*1*20#", 192, 168, 1, 20);
    ip_is("#192168001020#", 192, 168, 1, 20);
    assert(dial_parse("#192*168*1*300#").mode == DIAL_UNSUPPORTED);
    assert(dial_parse("#1*2*3*4*1#").mode == DIAL_UNSUPPORTED);  // XBAND
    assert(dial_parse("#192168001300#").mode == DIAL_UNSUPPORTED);
    struct dial m = dial_parse("#123#");
    assert(m.mode == DIAL_MATCH && !strcmp(m.game, "23"));
    m = dial_parse("#012#");
    assert(m.mode == DIAL_WAIT && !strcmp(m.game, "12"));
    assert(dial_parse("0").game[0] == 0);
    assert(dial_parse("#").mode == DIAL_UNSUPPORTED);
    {
        struct dial rl = {.mode = DIAL_PPP};
        assert(relay_parse("relay 20000 0123456789abcdef", &rl) && rl.mode == DIAL_RELAY && rl.relay_port == 20000 &&
               !strcmp(rl.token, "0123456789abcdef"));
        rl.mode = DIAL_PPP;
        assert(!relay_parse("", &rl) && !relay_parse("relay 0 ab", &rl) && !relay_parse("relay 70000 ab", &rl));
        assert(!rl.ring && relay_parse("relay 20000 0123456789abcdef ring", &rl) && rl.ring);
        assert(!strcmp(rl.token, "0123456789abcdef") && !relay_parse("relay 20000 ab ringx", &rl));
        rl = dial_parse("5551234");
        assert(!relay_parse("relay 20000 ab cd", &rl) && !relay_parse("relay 20000 AB\"", &rl) && rl.mode == DIAL_PPP);
        assert(!relay_parse("relay 20000 0123456789abcdef0123456789abcdef0", &rl));  // token too long
        char host[16];
        assert(url_host("http://192.168.1.50:8080", host, sizeof(host)) && !strcmp(host, "192.168.1.50"));
        assert(url_host("http://zone.example/x", host, sizeof(host)) && !strcmp(host, "zone.example"));
        assert(!url_host("https://a", host, sizeof(host)) && !url_host("http://:80", host, sizeof(host)));
        assert(!url_host("http://a-very-long-host-name.example", host, sizeof(host)));
        char z[40];
        assert(zone_url_parse("192.168.1.50", z, sizeof(z)) && !strcmp(z, "http://192.168.1.50"));
        assert(zone_url_parse("HTTP://zone.example:8080/", z, sizeof(z)) && !strcmp(z, "http://zone.example:8080"));
        assert(zone_url_parse("zone.example/a/b", z, sizeof(z)) && !strcmp(z, "http://zone.example/a/b"));
        assert(zone_url_parse("", z, sizeof(z)) && !z[0]);
        const char *bad[] = {"https://a", "http://", "/", ":80", "a:", "a:0", "a:65536", "a:80x", "a b", "a/\r\nX: y",
                             "a/\"", "a/?q", "u@a", "a-host-name-too-long-for-the-buffer.example"};
        for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) assert(!zone_url_parse(bad[i], z, sizeof(z)));
        assert(zone_url_parse("a2345678901234567890123456789012", z, sizeof(z)) && strlen(z) == 39);  // just fits
        assert(!zone_url_parse("a23456789012345678901234567890123", z, sizeof(z)));
    }

    struct nl_tx t = {0};
    uint8_t pkt[1024], out[1024], big[NL_PAYLOAD];
    long next = 0;
    size_t n = nl_pack(&t, (const uint8_t *)"AB", 2, pkt);
    assert(n == 14 && !memcmp(pkt, "AB<dataSplit>0", 14));
    assert(nl_unpack(pkt, n, &next, out) == 2 && !memcmp(out, "AB", 2) && next == 1);
    assert(nl_unpack(pkt, n, &next, out) == 0);  // duplicate send is dropped

    // Packets 1 and 2 lost: packet 3 carries them, replayed in order.
    nl_pack(&t, (const uint8_t *)"C", 1, pkt);
    nl_pack(&t, (const uint8_t *)"D", 1, pkt);
    n = nl_pack(&t, (const uint8_t *)"E", 1, pkt);
    assert(nl_unpack(pkt, n, &next, out) == 3 && !memcmp(out, "CDE", 3) && next == 4);

    // More than 4 packets lost: the missed chunks are gone, so skip to the newest.
    for (int i = 0; i < 7; i++) n = nl_pack(&t, (const uint8_t *)"FGHIJKL" + i, 1, pkt);
    assert(nl_unpack(pkt, n, &next, out) == 1 && out[0] == 'L' && next == 11);

    // A forged packet far ahead doesn't silence the real opponent, whose repeats are still dropped.
    next = 1000;
    assert(nl_unpack((const uint8_t *)"X<dataSplit>999999999", 21, &next, out) == 1);
    assert(nl_unpack((const uint8_t *)"Y<dataSplit>1000", 16, &next, out) == 1 && out[0] == 'Y' && next == 1001);
    assert(nl_unpack((const uint8_t *)"Y<dataSplit>1000", 16, &next, out) == 0);
    assert(nl_unpack((const uint8_t *)"X<dataSplit>9999999999", 22, &next, out) == 0 && next == 1001);  // overlong number

    // History is capped at 5 and a full packet fits netlink.py's 1024-byte receive.
    memset(big, 'x', sizeof(big));
    for (int i = 0; i < 10; i++) n = nl_pack(&t, big, sizeof(big), pkt);
    assert(t.count == 5 && n <= 1024);
    // STUN: XOR-MAPPED-ADDRESS 203.0.113.5:54321
    uint8_t txid[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}, ip[4];
    uint16_t port;
    uint8_t resp[32] = {0x01, 0x01, 0x00, 0x0c, 0x21, 0x12, 0xA4, 0x42};
    memcpy(resp + 8, txid, 12);
    uint8_t attr[12] = {0x00, 0x20, 0x00, 0x08, 0x00, 0x01, (54321 ^ 0x2112) >> 8, (54321 ^ 0x2112) & 0xff,
                        203 ^ 0x21, 0 ^ 0x12, 113 ^ 0xA4, 5 ^ 0x42};
    memcpy(resp + 20, attr, 12);
    assert(stun_parse(resp, 32, txid, ip, &port) && ip[0] == 203 && ip[1] == 0 && ip[2] == 113 && ip[3] == 5 && port == 54321);
    resp[9] ^= 1;  // someone else's transaction
    assert(!stun_parse(resp, 32, txid, ip, &port));
    assert(!stun_parse(resp, 10, txid, ip, &port));

    // Match server replies (port as string or number)
    assert(match_parse("{\"status\":\"matched\",\"opponent ip_address\":[\"203000113005\",\"54321\"]}", ip, &port) &&
           ip[0] == 203 && ip[3] == 5 && port == 54321);
    assert(match_parse("{\"status\": \"found opponent\", \"opponent ip_address\": [\"010000000001\", 20001]}", ip, &port) &&
           ip[0] == 10 && ip[3] == 1 && port == 20001);
    assert(!match_parse("{\"status\":\"waiting\"}", ip, &port));
    assert(!match_parse("{\"status\":\"matched\",\"opponent ip_address\":[\"999000000001\",\"1\"]}", ip, &port));
    assert(!match_parse("{\"status\":\"matched\",\"opponent ip_address\":[\"203000113005\",\"70000\"]}", ip, &port));
    assert(!match_parse("garbage", ip, &port));

    // config.json
    char v[65];
    const char *cfg = "{\n  \"wifi_ssid\": \"wifi_password\",\n  \"wifi_password\": \"p\\\"a\\\\ss\"\n}";
    assert(json_get(cfg, "wifi_ssid", v, sizeof(v)) && !strcmp(v, "wifi_password"));
    assert(json_get(cfg, "wifi_password", v, sizeof(v)) && !strcmp(v, "p\"a\\ss"));  // key, not the value above
    assert(json_get("{\"wifi_password\": \"\"}", "wifi_password", v, sizeof(v)) && v[0] == 0);  // open network
    assert(!json_get("{\"wifi_ssid\": \"123456\"}", "wifi_ssid", v, 4));  // too long
    assert(!json_get("{}", "wifi_ssid", v, sizeof(v)));
    assert(!json_get("", "wifi_ssid", v, sizeof(v)));

    // Saved settings read back unchanged
    const char *saved[][2] = {{"My \"Net\"", "a\"b\\"}, {"caf\xc3\xa9", ""}, {"wifi_password", "\",\"x\":\"12"}};
    for (int i = 0; i < 3; i++) {
        char json[512] = "";
        FILE *f = tmpfile();
        assert(f);
        fputs("{\n", f);
        json_put(f, "wifi_ssid", saved[i][0], ",");
        json_put(f, "wifi_password", saved[i][1], "");
        fputs("}\n", f);
        rewind(f);
        json[fread(json, 1, sizeof(json) - 1, f)] = 0;
        fclose(f);
        assert(json_get(json, "wifi_ssid", v, sizeof(v)) && !strcmp(v, saved[i][0]));
        assert(json_get(json, "wifi_password", v, sizeof(v)) && !strcmp(v, saved[i][1]));
    }

    // Hang-up message, also when split over two reads
    size_t nc = no_carrier(0, (const uint8_t *)"data\r\nNNO CAR", 13);
    assert(nc == 6);
    nc = no_carrier(nc, (const uint8_t *)"RIER\r\n", 6);
    assert(nc == strlen(NO_CARRIER) && no_carrier(nc, (const uint8_t *)"x", 1) == nc);
    assert(no_carrier(0, (const uint8_t *)"NO CARGO", 8) < strlen(NO_CARRIER));

    // The opponent's "+++" after a pause never reaches the modem whole, in one packet or several
    unsigned esc = 0;
    uint8_t e[16];
#define ATA(s) ata_seen(&am, (const uint8_t *)s, strlen(s))
    size_t am = 0;
    assert(!ATA("at\rat") && !ATA("a") && ATA("\r") && ATA(""));
    am = 0;
    assert(!ATA("aatata") && ATA("\rx"));
#define ESC(paused, s) (memcpy(e, s, strlen(s)), escape_filter(&esc, paused, e, strlen(s)))
    assert(ESC(true, "+++") == 2 && ESC(false, "+") == 0 && ESC(false, "++") == 0);
    assert(ESC(false, "x") == 1 && ESC(true, "+") == 1 && ESC(false, "+") == 1 && ESC(false, "+") == 0);
    assert(ESC(false, "x") == 1 && ESC(true, "+") == 1 && ESC(true, "+") == 1 && ESC(true, "+") == 0);  // spaced out
    assert(ESC(false, "ATH0") == 4 && !memcmp(e, "ATH0", 4) && ESC(false, "+++") == 3);  // no pause: just data
    assert(ESC(true, "++++x+++") == 6 && !memcmp(e, "++x+++", 6));
    assert(ESC(true, "a+++") == 4 && ESC(true, "++") == 2 && ESC(true, "") == 0 && ESC(false, "++") == 0);

    // Setup page form values
    char f1[] = "My+Net%21%22%5c", f2[] = "%zz", f3[] = "ab%4", f4[] = "%00";
    assert(url_decode(f1) && !strcmp(f1, "My Net!\"\\"));
    assert(!url_decode(f2) && !url_decode(f3) && !url_decode(f4));

    // Captive portal DNS
    static const uint8_t portal_ip[4] = {192, 168, 4, 1};
    uint8_t q[64] = {0x12, 0x34, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0}, r[128];
    size_t qn = 12;
    const char *labels[] = {"connectivitycheck", "gstatic", "com"};
    for (int i = 0; i < 3; i++) {
        q[qn++] = strlen(labels[i]);
        memcpy(q + qn, labels[i], strlen(labels[i]));
        qn += strlen(labels[i]);
    }
    q[qn++] = 0;
    q[qn++] = 0, q[qn++] = 1, q[qn++] = 0, q[qn++] = 1;  // A, IN
    size_t rn = dns_answer(q, qn, portal_ip, r, sizeof(r));
    assert(rn == qn + 16 && r[0] == 0x12 && r[1] == 0x34 && (r[2] & 0x80) && r[7] == 1);
    assert(!memcmp(r + 12, q + 12, qn - 12) && !memcmp(r + rn - 4, portal_ip, 4));
    q[qn - 3] = 28;  // AAAA: no answer, so the phone falls back to IPv4
    rn = dns_answer(q, qn, portal_ip, r, sizeof(r));
    assert(rn == qn && r[7] == 0);
    assert(!dns_answer(q, qn - 1, portal_ip, r, sizeof(r)));  // truncated
    assert(!dns_answer(q, qn, portal_ip, r, qn - 1));         // reply would not fit
    q[2] |= 0x80;
    assert(!dns_answer(q, qn, portal_ip, r, sizeof(r)));      // a response, not a query
    q[2] &= ~0x80;
    char host[64];
    assert(dns_query_name(q, qn, host, sizeof(host)) && !strcmp(host, "connectivitycheck.gstatic.com"));
    assert(!dns_query_name(q, 20, host, sizeof(host)));        // truncated
    assert(!dns_query_name(q, qn, host, 29));                  // name longer than the buffer
    assert(dns_query_name(q, qn, host, 30));                   // exactly fits

    struct dns_override ov;
    assert(dns_override_parse("www.sega.com=192.168.1.50", &ov) && !strcmp(ov.name, "www.sega.com") && ov.ip[0] == 192 &&
           ov.ip[3] == 50);
    assert(!dns_override_parse("", &ov) && !dns_override_parse("a.com", &ov) && !dns_override_parse("=1.2.3.4", &ov));
    assert(!dns_override_parse("a.com=1.2.3", &ov) && !dns_override_parse("a.com=1.2.3.256", &ov));
    assert(!dns_override_parse("a.com=1.2.3.4x", &ov) && !dns_override_parse("a b=1.2.3.4", &ov));
    assert(!dns_override_parse("a=1.2.3.4 b=5.6.7.8", &ov) && !dns_override_parse("a= 1.2.3.4", &ov));

    // URL redirects
    struct url_redirect rd[3];
    char loc[64];
    assert(url_redirect_parse("http://www.sega.com/netlink/lobby/daytona/index.html=http://10.0.0.5/zone/daytona.html", &rd[0]) &&
           !strcmp(rd[0].host, "www.sega.com") && !strcmp(rd[0].path, "/netlink/lobby/daytona/index.html") &&
           !strcmp(rd[0].to, "http://10.0.0.5/zone/daytona.html"));
    assert(url_redirect_parse("http://WWW.Sega.com/netlink/=http://z.org:8080/n/", &rd[1]) && !strcmp(rd[1].path, "/netlink/"));
    assert(url_redirect_parse("http://a.b=http://c.d/?x=1", &rd[2]) && !strcmp(rd[2].host, "a.b") && !strcmp(rd[2].path, "/") &&
           !strcmp(rd[2].to, "http://c.d/?x=1"));
    assert(url_redirect_parse("http://h/a=b=http://x", &rd[2]) && !strcmp(rd[2].path, "/a=b") && !strcmp(rd[2].to, "http://x"));
    assert(!url_redirect_parse("https://a.b/=http://c.d/", &rd[2]) && !url_redirect_parse("http://a.b/=https://c.d/", &rd[2]));
    assert(!url_redirect_parse("http://a.b:8080/=http://c.d/", &rd[2]) && !url_redirect_parse("http://=http://c.d/", &rd[2]));
    assert(!url_redirect_parse("http://a.b/x y=http://c.d/", &rd[2]) && !url_redirect_parse("http://a.b/=http://c.d/\r\nX: 1", &rd[2]));
    assert(!url_redirect_parse("http://a.b/=http://", &rd[2]) && !url_redirect_parse("a.b=1.2.3.4", &rd[2]));
    assert(!url_redirect_parse("http://a=b/=http://c.d/", &rd[2]));
    strcpy(rd[2].host, "x.y"), strcpy(rd[2].path, "/"), strcpy(rd[2].to, "http://q/");
    assert(!strcmp(url_redirect_find(rd, 3, "www.sega.com", "/netlink/lobby/daytona/index.html", loc, sizeof(loc)),
                   "http://10.0.0.5/zone/daytona.html"));  // first match wins
    assert(!strcmp(url_redirect_find(rd, 3, "www.sega.com:80", "/netlink/x?a=1", loc, sizeof(loc)), "http://z.org:8080/n/x?a=1"));
    assert(!url_redirect_find(rd, 3, "www.sega.com:8080", "/netlink/x", loc, sizeof(loc)));
    assert(!url_redirect_find(rd, 3, "www.sega.com", "/other", loc, sizeof(loc)) && !url_redirect_find(rd, 3, "sega.com", "/netlink/", loc, sizeof(loc)));
    assert(!url_redirect_find(rd, 1, "www.sega.com", "/netlink/", loc, sizeof(loc)));
    assert(!strcmp(url_redirect_find(rd, 3, "X.Y", "/", loc, sizeof(loc)), "http://q/"));
    assert(!url_redirect_find(rd, 3, "x.y", "/0123456789012345678901234567890123456789012345678901234567890", loc, sizeof(loc)));  // too long
    assert(!url_redirect_find(rd, 3, "x.y", "/a\r\nSet-Cookie: x", loc, sizeof(loc)));  // never into the header
    assert(url_redirect_parse("http://www.sega.com=http://10.0.0.5:8080", &rd[0]));  // whole site to a bare host
    assert(!strcmp(url_redirect_find(rd, 1, "www.sega.com", "/netlink/x.html", loc, sizeof(loc)), "http://10.0.0.5:8080/netlink/x.html"));
    assert(!strcmp(url_redirect_find(rd, 1, "www.sega.com", "/", loc, sizeof(loc)), "http://10.0.0.5:8080/"));
    assert(url_redirect_parse("http://www.sega.com/netlink/=http://z/zone", &rd[0]));
    assert(!strcmp(url_redirect_find(rd, 1, "www.sega.com", "/netlink/a", loc, sizeof(loc)), "http://z/zone/a"));

    // config.json arrays of strings
    char items[3][16];
    const char *arr = "{\"hostname\": \"x\", \"dns_override\": [ \"a=1.2.3.4\" ,\"b\\\"c\"],\n \"web_user\": \"\"}";
    assert(json_get_strings(arr, "dns_override", items[0], sizeof(items[0]), 3) == 2 && !strcmp(items[0], "a=1.2.3.4") &&
           !strcmp(items[1], "b\"c"));
    assert(json_get_strings(arr, "missing", items[0], sizeof(items[0]), 3) == 0);
    assert(json_get_strings("{\"k\": []}", "k", items[0], sizeof(items[0]), 3) == 0);
    assert(json_get_strings("{\"k\": [\"\"]}", "k", items[0], sizeof(items[0]), 3) == 1 && !items[0][0]);
    assert(json_get_strings("{\"k\": \"a=1.2.3.4\"}", "k", items[0], sizeof(items[0]), 3) == -1);  // not an array
    assert(json_get_strings("{\"k\": [\"a\", \"b\"]}", "k", items[0], sizeof(items[0]), 1) == -1);   // more than max
    assert(json_get_strings("{\"k\": [\"0123456789abcdef\"]}", "k", items[0], sizeof(items[0]), 3) == -1);  // too long
    assert(json_get_strings("{\"k\": [\"a\" \"b\"]}", "k", items[0], sizeof(items[0]), 3) == -1);   // no comma
    assert(json_get_strings("{\"k\": [1]}", "k", items[0], sizeof(items[0]), 3) == -1);             // not strings
    assert(json_get_strings("{\"k\": [\"a\",]}", "k", items[0], sizeof(items[0]), 3) == -1);        // trailing comma
    assert(json_get_strings("{\"k\": [\"a\"", "k", items[0], sizeof(items[0]), 3) == -1);           // cut short
    {
        char json[256] = "", back[3][16];
        strcpy(items[0], "x=1.2.3.4"), strcpy(items[1], "q\"\\"), strcpy(items[2], "");
        FILE *f = tmpfile();
        assert(f);
        fputs("{\n", f);
        json_put_strings(f, "dns_override", items[0], sizeof(items[0]), 3, ",");
        json_put(f, "web_user", "u", "");
        fputs("}\n", f);
        rewind(f);
        json[fread(json, 1, sizeof(json) - 1, f)] = 0;
        fclose(f);
        assert(json_get_strings(json, "dns_override", back[0], sizeof(back[0]), 3) == 3);
        for (int i = 0; i < 3; i++) assert(!strcmp(back[i], items[i]));
        assert(json_get(json, "web_user", v, sizeof(v)) && !strcmp(v, "u"));
    }
    assert(hostname_ok("saturn-bridge") && hostname_ok("a") && hostname_ok("A1234567890123456789012345678901"));
    assert(!hostname_ok("") && !hostname_ok("-a") && !hostname_ok("a-") && !hostname_ok("my bridge") &&
           !hostname_ok("bridge.local") && !hostname_ok("A12345678901234567890123456789012"));

    char name[17];
    login_name("rob", 3, name), assert(!strcmp(name, "rob"));
    login_name("robXX", 3, name), assert(!strcmp(name, "rob"));  // not ended by a 0
    login_name("j. doe&x=1@sega.net", 19, name), assert(!strcmp(name, "jdoex1"));
    login_name("abcdefghijklmnopqrst", 20, name), assert(!strcmp(name, "abcdefghijklmnop"));
    login_name("\xe9 @x", 4, name), assert(!name[0]);
    login_name("", 0, name), assert(!name[0]);
    assert(player_ok("Anna") && player_ok("a-b_4") && player_ok("A234567890123456"));
    assert(!player_ok("") && !player_ok("my name") && !player_ok("a&key=1") && !player_ok("A2345678901234567"));

    // Manual IP settings: address, netmask, gateway, DNS server
    static const struct { char s[4][16]; bool ok; } ips[] = {
        {{"192.168.1.50", "255.255.255.0", "192.168.1.1", "8.8.8.8"}, true},
        {{"10.1.2.3", "255.0.0.0", "10.200.0.1", "10.200.0.1"}, true},
        {{"192.168.1.2", "255.255.255.252", "192.168.1.1", "1.1.1.1"}, true},
        {{"", "", "", ""}, false},
        {{"192.168.1.50", "255.255.255.0", "192.168.1.1", ""}, false},
        {{"192.168.1", "255.255.255.0", "192.168.1.1", "8.8.8.8"}, false},
        {{"192.168.1.256", "255.255.255.0", "192.168.1.1", "8.8.8.8"}, false},
        {{"192.168.1.50 ", "255.255.255.0", "192.168.1.1", "8.8.8.8"}, false},
        {{"fe80::1", "255.255.255.0", "192.168.1.1", "8.8.8.8"}, false},
        {{"192.168.1.50", "255.0.255.0", "192.168.1.1", "8.8.8.8"}, false},      // holes in the netmask
        {{"192.168.1.50", "0.0.0.0", "192.168.1.1", "8.8.8.8"}, false},
        {{"192.168.1.50", "255.255.255.255", "192.168.1.1", "8.8.8.8"}, false},
        {{"192.168.1.50", "255.255.255.0", "192.168.2.1", "8.8.8.8"}, false},    // gateway on another network
        {{"192.168.1.1", "255.255.255.0", "192.168.1.1", "8.8.8.8"}, false},     // the gateway's own address
        {{"192.168.1.0", "255.255.255.0", "192.168.1.1", "8.8.8.8"}, false},     // network address
        {{"192.168.1.255", "255.255.255.0", "192.168.1.1", "8.8.8.8"}, false},   // broadcast address
        {{"192.168.1.50", "255.255.255.0", "192.168.1.255", "8.8.8.8"}, false},
        {{"224.0.0.5", "255.255.255.0", "224.0.0.1", "8.8.8.8"}, false},         // multicast
        {{"192.168.1.50", "255.255.255.0", "192.168.1.1", "0.0.0.0"}, false},
    };
    for (size_t i = 0; i < sizeof(ips) / sizeof(ips[0]); i++) {
        uint8_t o[4][4];
        assert(static_ip_parse(ips[i].s, o) == ips[i].ok);
        if (!i) assert(!memcmp(o, "\xc0\xa8\x01\x32\xff\xff\xff\x00\xc0\xa8\x01\x01\x08\x08\x08\x08", 16));
    }

    const char *pw = "abcde23456";
    assert(basic_auth_ok("Basic YWRtaW46YWJjZGUyMzQ1Ng==", "", pw));   // admin:abcde23456
    assert(basic_auth_ok("Basic OmFiY2RlMjM0NTY=", "", pw));           // empty user name
    assert(!basic_auth_ok("Basic YWRtaW46YWJjZGUyMzQ1", "", pw));      // password one short
    assert(!basic_auth_ok("Basic YWRtaW46YWJjZGUyMzQ1Njc=", "", pw));  // one too long
    assert(!basic_auth_ok("Basic YWJjZGUyMzQ1Ng==", "", pw));          // no colon
    assert(!basic_auth_ok("Basic YTpiOmFiY2RlMjM0NTY=", "", pw));      // a:b:abcde23456 is user a, password b:...
    assert(!basic_auth_ok("Basic dTphYmNkZTIzNDU2AHg=", "", pw));      // NUL then extra bytes
    assert(!basic_auth_ok("Bearer YWRtaW46YWJjZGUyMzQ1Ng==", "", pw) && !basic_auth_ok("", "", pw));
    assert(!basic_auth_ok("Basic YWRtaW46YWJj*GUyMzQ1Ng==", "", pw));  // not base64
    assert(basic_auth_ok("Basic YWRtaW46YWJjZGUyMzQ1Ng==", "admin", pw));   // user must match when set
    assert(!basic_auth_ok("Basic OmFiY2RlMjM0NTY=", "admin", pw));          // empty user
    assert(!basic_auth_ok("Basic YWRtaW46YWJjZGUyMzQ1Ng==", "admi", pw));    // user one short
    assert(!basic_auth_ok("Basic YWRtaW46YWJjZGUyMzQ1Ng==", "adminx", pw));  // user one too long
    char hdr[400] = "Basic ";
    memset(hdr + 6, 'A', sizeof(hdr) - 7);
    assert(!basic_auth_ok(hdr, "", pw));                               // longer than the buffer

    // Call recording: a PPP frame split over two records, the other direction in between
    uint8_t rec[64];
    size_t used = cap_record(rec, sizeof(rec), 0, 1500000, 1, (const uint8_t *)"\x7e\xff\x7d\x23\xc0", 5);
    used = cap_record(rec, sizeof(rec), used, 1600000, 0, (const uint8_t *)"\x7e\x7e", 2);  // empty frames
    used = cap_record(rec, sizeof(rec), used, 2000001, 1, (const uint8_t *)"\x21\x01\x02\x00\x04\xab\xcd\x7e", 8);
    assert(used == 48 && cap_record(rec, sizeof(rec), used, 0, 0, big, sizeof(big)) == used);  // full
    uint32_t lt, h[4];
    sink.n = 0;
    assert(cap_pcap(rec, used, true, sink_put, &sink) && sink.n == 24 + 16 + 9);  // one 8-byte frame + direction
    memcpy(&lt, sink.b + 20, 4);
    memcpy(h, sink.b + 24, 16);
    assert(lt == 204 && h[0] == 2 && h[1] == 1 && h[2] == 9);
    assert(!memcmp(sink.b + 40, "\x01\xff\x03\xc0\x21\x01\x02\x00\x04", 9));  // to the Saturn, FCS gone
    sink.n = 0;
    assert(cap_pcap(rec, used, false, sink_put, &sink) && sink.n == 24 + 3 * 16 + 6 + 3 + 9);  // game: raw
    memcpy(&lt, sink.b + 20, 4);
    assert(lt == 147 && sink.b[40] == 1 && !memcmp(sink.b + 41, "\x7e\xff", 2));
    sink.n = 0;
    assert(cap_pcap(NULL, 0, true, sink_put, &sink) && sink.n == 24);  // nothing recorded yet

    // Web page units
    char u[24];
    assert(!strcmp(fmt_size(u, sizeof(u), 0), "0 B") && !strcmp(fmt_size(u, sizeof(u), 1023), "1023 B"));
    assert(!strcmp(fmt_size(u, sizeof(u), 1024), "1.00 KB") && !strcmp(fmt_size(u, sizeof(u), 12345), "12.1 KB"));
    assert(!strcmp(fmt_size(u, sizeof(u), 10234), "9.99 KB"));
    assert(!strcmp(fmt_size(u, sizeof(u), 10235), "10.0 KB"));  // 9.9951 KB rounds up: not "10.00 KB"
    assert(!strcmp(fmt_size(u, sizeof(u), 150000), "146 KB") && !strcmp(fmt_size(u, sizeof(u), 65536), "64.0 KB"));
    assert(!strcmp(fmt_size(u, sizeof(u), 1048575), "1.00 MB"));  // not "1024 KB"
    assert(!strcmp(fmt_size(u, sizeof(u), 5ull << 30), "5.00 GB") && !strcmp(fmt_size(u, sizeof(u), 5ull << 40), "5120 GB"));
    assert(!strcmp(fmt_duration(u, sizeof(u), -1), "0s") && !strcmp(fmt_duration(u, sizeof(u), 59), "59s"));
    assert(!strcmp(fmt_duration(u, sizeof(u), 60), "1m 00s") && !strcmp(fmt_duration(u, sizeof(u), 3599), "59m 59s"));
    assert(!strcmp(fmt_duration(u, sizeof(u), 3600), "1h 00m") && !strcmp(fmt_duration(u, sizeof(u), 86399), "23h 59m"));
    assert(!strcmp(fmt_duration(u, sizeof(u), 2 * 86400 + 4 * 3600 + 59), "2d 04h"));

    puts("ok");
    return 0;
}
