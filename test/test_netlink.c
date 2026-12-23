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

int main(void)
{
    assert(dial_parse("5551234").mode == DIAL_PPP);
    assert(dial_parse("0").mode == DIAL_WAIT);
    assert(dial_parse("00").mode == DIAL_WAIT);
    assert(dial_parse("#012#").mode == DIAL_WAIT);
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
    assert(hostname_ok("saturn-bridge") && hostname_ok("a") && hostname_ok("A1234567890123456789012345678901"));
    assert(!hostname_ok("") && !hostname_ok("-a") && !hostname_ok("a-") && !hostname_ok("my bridge") &&
           !hostname_ok("bridge.local") && !hostname_ok("A12345678901234567890123456789012"));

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

    puts("ok");
    return 0;
}
