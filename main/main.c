// Sega Saturn NetLink <-> USB modem (Conexant, e.g. Dell RD02-D400) <-> Wi-Fi bridge.
// Plays a dial tone, waits for the Saturn to dial, answers with ATA, then either runs a PPP server NATed
// to Wi-Fi (web browser) or tunnels a peer-to-peer NetLink game to another bridge or DreamPi over UDP.
// Modem command sequence and timings follow DreamPi (github.com/Kazade/dreampi).
#include <ctype.h>
#include <stdarg.h>
#include <fcntl.h>
#include <math.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_http_server.h"
#include "esp_spiffs.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "usb/cdc_acm_host.h"
#include "usb/usb_host.h"
#include "lwip/lwip_napt.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_random.h"
#include "lwip/tcpip.h"
#include "netif/ppp/pppos.h"
#include "netlink.h"

static const char *TAG = "bridge";
static cdc_acm_dev_hdl_t modem;
static StreamBufferHandle_t rx_buf;  // modem bytes while not in PPP mode
static SemaphoreHandle_t wifi_up, ppp_done;
static esp_netif_t *sta, *ap_netif;
static ppp_pcb *ppp;
static struct netif ppp_netif;
static volatile bool in_ppp, ppp_up;
static volatile size_t carrier_lost;  // no_carrier() progress since the last AT command
static bool configured;
static httpd_handle_t portal, home;
static char setup_pass[11];  // of the setup network, and the home network page
static esp_timer_handle_t retry_timer;
#define LED_WIFI GPIO_NUM_14  // on while connected to your Wi-Fi
#define LED_LINE GPIO_NUM_13  // on while a call is up
// What the web page shows. shortcut: read without a lock; a torn read garbles one refresh at worst.
static char line_state[64] = "starting", last_number[32];
static int64_t line_since;
static unsigned calls, wifi_drops;
static int wifi_reason;
// The last LOG_SIZE bytes of the log, for the web page.
#define LOG_SIZE 4096
static char log_ring[LOG_SIZE];
static size_t log_pos;  // bytes logged since boot
static portMUX_TYPE log_mux = portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t uart_vprintf;
#define SETUP_MAGIC 0x53455455
static RTC_NOINIT_ATTR uint32_t setup_flag;  // survives esp_restart(): SETUP_MAGIC = open the setup page

static void set_line(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line_state, sizeof(line_state), fmt, ap);
    va_end(ap);
    line_since = esp_timer_get_time();
}

// Own function, so its line buffer is off the stack again before the serial console prints.
static void __attribute__((noinline)) log_store(const char *fmt, va_list ap)
{
    char line[160];  // longer lines are cut short on the page only
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    if (n <= 0) return;
    if (n >= (int)sizeof(line)) {
        n = sizeof(line) - 1;
        line[n - 1] = '\n';
    }
    taskENTER_CRITICAL(&log_mux);
    for (int i = 0; i < n; i++) log_ring[log_pos++ % LOG_SIZE] = line[i];
    taskEXIT_CRITICAL(&log_mux);
}

static int log_vprintf(const char *fmt, va_list ap)
{
    va_list copy;
    va_copy(copy, ap);
    log_store(fmt, copy);
    va_end(copy);
    return uart_vprintf(fmt, ap);
}

static void tx(const void *data, size_t len)
{
    for (const uint8_t *p = data; len;) {
        size_t n = len < 512 ? len : 512;  // out_buffer_size
        cdc_acm_host_data_tx_blocking(modem, p, n, 1000);
        p += n;
        len -= n;
    }
}

static bool rx_cb(const uint8_t *data, size_t len, void *arg)
{
    if (in_ppp) pppos_input_tcpip(ppp, (u8_t *)data, len);
    else {
        xStreamBufferSend(rx_buf, data, len, 0);
        carrier_lost = no_carrier(carrier_lost, data, len);
    }
    return true;
}

// The modem reported the end of the call that the last ATA answered.
static bool hung_up(void)
{
    return carrier_lost == strlen(NO_CARRIER);
}

static void dev_event_cb(const cdc_acm_host_dev_event_data_t *event, void *arg)
{
    if (event->type == CDC_ACM_HOST_DEVICE_DISCONNECTED) {
        ESP_LOGE(TAG, "Modem unplugged, restarting");
        esp_restart();
    }
}

// Reads lines until a final result: true on OK/CONNECT/VCON, false on ERROR/NO CARRIER/timeout.
static bool wait_result(int ms, bool ignore_ok)
{
    char line[64], c;
    size_t n = 0;
    TickType_t end = xTaskGetTickCount() + pdMS_TO_TICKS(ms), left;
    while ((int32_t)(left = end - xTaskGetTickCount()) > 0 && xStreamBufferReceive(rx_buf, &c, 1, left)) {
        if (c != '\r' && c != '\n') {
            if (n < sizeof(line) - 1) line[n++] = c;
            continue;
        }
        line[n] = 0;
        n = 0;
        if (!line[0]) continue;
        ESP_LOGI(TAG, "< %s", line);
        if (strstr(line, "CONNECT") || strstr(line, "VCON") || (!ignore_ok && !strcmp(line, "OK"))) return true;
        if (strstr(line, "ERROR") || strstr(line, "NO CARRIER")) return false;
    }
    return false;
}

static void send_cmd(const char *cmd)
{
    ESP_LOGI(TAG, "> %s", cmd);
    xStreamBufferReset(rx_buf);
    carrier_lost = 0;
    tx(cmd, strlen(cmd));
    tx("\r", 1);
}

static bool at(const char *cmd, int ms)
{
    send_cmd(cmd);
    return wait_result(ms, false);
}

static void escape_and_hang_up(void)
{
    vTaskDelay(pdMS_TO_TICKS(1000));  // +++ needs a quiet second on both sides
    tx("+++", 3);
    vTaskDelay(pdMS_TO_TICKS(1000));
    at("ATH0", 3000);
    gpio_set_level(LED_LINE, 0);
}

static void modem_reset(void)
{
    for (;;) {
        if (at("ATZ0", 3000)) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            if (at("AT&F0", 1000) && at("ATE0W2", 1000)) return;
        }
        escape_and_hang_up();  // modem may be stuck in data mode
    }
}

// Plays a dial tone until the Saturn dials a number we handle. Returns when the last digit was heard.
static TickType_t wait_for_dial(struct dial *d)
{
    // US dial tone (350 + 440 Hz) repeats every 800 samples at 8 kHz. 8-bit unsigned PCM in 32..224,
    // so it never contains DLE (0x10) and needs no escaping.
    static uint8_t tone[800];
    for (int i = 0; i < 800; i++)
        tone[i] = 128 + (int)(48 * (sinf(2 * M_PI * 350 * i / 8000) + sinf(2 * M_PI * 440 * i / 8000)));

    for (;;) {
        modem_reset();
        if (at("AT+FCLASS=8", 1000) && at("AT+VLS=1", 1000) && at("AT+VSM=1,8000", 1000) && at("AT+VTX", 1000)) break;
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    ESP_LOGI(TAG, "Dial tone on, waiting for the Saturn to dial");
    set_line("dial tone, waiting for the Saturn to dial");

    char number[32];
    size_t n = 0;
    bool dle = false;
    TickType_t t = xTaskGetTickCount(), last_digit = 0;
    tx(tone, sizeof(tone));  // one period ahead so the modem never runs dry
    // DTMF digits arrive as <DLE><digit>; the number is complete after 1.5 s without a new digit.
    for (int i = 0;; i = (i + 160) % 800) {
        if (n == 0) tx(tone + i, 160);  // dial tone stops at the first digit, like a real line
        vTaskDelayUntil(&t, pdMS_TO_TICKS(20));
        uint8_t c;
        while (xStreamBufferReceive(rx_buf, &c, 1, 0)) {
            if (dle && (isdigit(c) || c == '*' || c == '#') && n < sizeof(number) - 1) {
                number[n++] = c;
                last_digit = xTaskGetTickCount();
            }
            dle = c == 0x10 && !dle;
        }
        if (n && xTaskGetTickCount() - last_digit >= pdMS_TO_TICKS(1500)) {
            number[n] = 0;
            *d = dial_parse(number);
            ESP_LOGI(TAG, "Saturn dialed %s (mode %d)", number, d->mode);
            strcpy(last_number, number);
            set_line("Saturn dialed %s", number);
            if (d->mode != DIAL_IGNORE) break;
            n = 0;  // e.g. *70: keep the dial tone for the real number
        }
    }

    tx("\x00\x10\x03\r\n", 5);  // DLE ETX ends voice transmit
    escape_and_hang_up();
    modem_reset();
    return last_digit;
}

static bool answer(void)
{
    send_cmd("ATA");
    if (wait_result(60000, true)) {  // some modems say OK before CONNECT
        gpio_set_level(LED_LINE, 1);
        calls++;
        set_line("call answered");
        return true;
    }
    ESP_LOGW(TAG, "No carrier");
    set_line("no carrier: the Saturn's modem didn't connect");
    escape_and_hang_up();
    return false;
}

static bool connect_timeout(int s, const struct sockaddr_in *a, int sec)
{
    int err = 0;
    socklen_t len = sizeof(err);
    fd_set w;
    FD_ZERO(&w);
    FD_SET(s, &w);
    struct timeval tv = {sec, 0};
    fcntl(s, F_SETFL, O_NONBLOCK);
    connect(s, (const struct sockaddr *)a, sizeof(*a));
    bool ok = select(s + 1, NULL, &w, NULL, &tv) == 1 && !getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len) && !err;
    fcntl(s, F_SETFL, 0);
    return ok;
}

// Public IP and port that local UDP `port` maps to, from Google's STUN server (netlink.py getWanIP).
static bool stun(int port, uint8_t ip[4], uint16_t *ext_port)
{
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM}, *ai;
    if (getaddrinfo("stun.l.google.com", "19302", &hints, &ai)) return false;
    uint8_t req[20] = {0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4, 0x42}, resp[256];
    esp_fill_random(req + 8, 12);
    struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(port)};
    struct timeval tv = {2, 0};
    int one = 1, n = -1, s = socket(AF_INET, SOCK_DGRAM, 0);
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    if (!bind(s, (struct sockaddr *)&me, sizeof(me)) && sendto(s, req, sizeof(req), 0, ai->ai_addr, ai->ai_addrlen) > 0)
        n = recv(s, resp, sizeof(resp), 0);
    close(s);
    freeaddrinfo(ai);
    bool ok = n > 0 && stun_parse(resp, n, req + 8, ip, ext_port);
    if (!ok) ESP_LOGW(TAG, "STUN failed");
    return ok;
}

// One match_service.php request. Returns -1 on failure, 1 if it names an opponent (written to peer), else 0.
static int match_service(const char *action, const char *game, const uint8_t ip[4], int port, struct sockaddr_in *peer)
{
    char url[200], body[512];
    int n = snprintf(url, sizeof(url),
                     "https://saturn.dreampipe.net/match_service.php?action=%s&gameID=%s&client_ip=%03u%03u%03u%03u"
                     "&key=mySuperSecretSaturnKey1234",  // netlink.py's public key
                     action, game, ip[0], ip[1], ip[2], ip[3]);
    if (port) snprintf(url + n, sizeof(url) - n, "&port=%d", port);
    esp_http_client_config_t cfg = {.url = url, .crt_bundle_attach = esp_crt_bundle_attach, .timeout_ms = 5000};
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    // Same User-Agent as netlink.py, in case the server filters on it.
    esp_http_client_set_header(c, "User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
                                                "(KHTML, like Gecko) Chrome/137.0.0.0 Safari/537.36");
    n = -1;
    if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
        esp_http_client_get_status_code(c) / 100 == 2)
        n = esp_http_client_read_response(c, body, sizeof(body) - 1);
    esp_http_client_cleanup(c);
    if (n < 0) {
        ESP_LOGW(TAG, "Match server '%s' failed", action);
        return -1;
    }
    body[n] = 0;
    uint8_t opp[4];
    uint16_t opp_port;
    if (!match_parse(body, opp, &opp_port)) return 0;
    *peer = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons(opp_port)};
    memcpy(&peer->sin_addr.s_addr, opp, 4);
    ESP_LOGI(TAG, "Matched with %s:%u", inet_ntoa(peer->sin_addr), opp_port);
    return 1;
}

// netlink.py initConnection: TCP 65432 "readyip"/"g2gip" handshake, or the match server. Fills the opponent's
// UDP address.
static bool nl_handshake(const struct dial *d, struct sockaddr_in *peer)
{
    char buf[16];
    bool ok = false;
    struct timeval tv = {1, 0};
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(65432)};
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (d->mode == DIAL_WAIT) {
        ESP_LOGI(TAG, "Waiting up to 2 min for an opponent on TCP 65432%s", d->game[0] ? " and the match server" : "");
        set_line("game call, waiting for an opponent");
        int one = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));  // accept() polls every second
        bind(s, (struct sockaddr *)&a, sizeof(a));
        listen(s, 1);
        bool registered = false, matched = false;
        uint8_t ip[4] = {0}, new_ip[4];
        uint16_t ext = 0, new_ext;
        TickType_t start = xTaskGetTickCount(), last_stun = start - pdMS_TO_TICKS(5000);
        while (!ok && !hung_up() && xTaskGetTickCount() - start < pdMS_TO_TICKS(120000)) {
            socklen_t len = sizeof(*peer);
            int c = accept(s, (struct sockaddr *)peer, &len);
            if (c >= 0) {  // direct call
                tv.tv_sec = 10;
                setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
                ok = recv(c, buf, sizeof(buf), 0) == 7 && !memcmp(buf, "readyip", 7) && send(c, "g2gip", 5, 0) == 5;
                peer->sin_port = htons(20002);
                close(c);
                continue;
            }
            if (!d->game[0]) continue;
            // Re-STUN every 5 s: keeps the NAT mapping alive and re-registers if it changed.
            if (xTaskGetTickCount() - last_stun >= pdMS_TO_TICKS(5000)) {
                last_stun = xTaskGetTickCount();
                if (stun(20001, new_ip, &new_ext) && (memcmp(new_ip, ip, 4) || new_ext != ext)) {
                    if (registered) match_service("timeout", d->game, ip, 0, peer);
                    memcpy(ip, new_ip, 4);
                    ext = new_ext;
                    registered = false;
                }
            }
            if (ext && !registered) registered = match_service("wait", d->game, ip, ext, peer) >= 0;
            if (registered) ok = matched = match_service("status", d->game, ip, 0, peer) == 1;
        }
        if (registered && !matched) match_service("timeout", d->game, ip, 0, &a);  // deregister
        if (ok) tx("RING\r\nCONNECT\r\n", 15);  // what netlink.py tells the waiting Saturn
    } else if (d->mode == DIAL_MATCH) {
        uint8_t ip[4];
        uint16_t ext;
        ESP_LOGI(TAG, "Asking the match server for a game %s opponent", d->game);
        set_line("game call, asking the match server");
        for (int tries = 0; !ok && !hung_up() && tries < 5; tries++) {  // netlink.py retries for 10 s
            if (tries) vTaskDelay(pdMS_TO_TICKS(1000));
            ok = stun(20002, ip, &ext) && match_service("match", d->game, ip, ext, peer) == 1;
        }
    } else {
        memcpy(&a.sin_addr.s_addr, d->ip, 4);
        ESP_LOGI(TAG, "Calling %s", inet_ntoa(a.sin_addr));
        set_line("game call, calling %s", inet_ntoa(a.sin_addr));
        for (int tries = 0; !ok && !hung_up() && tries < 5; tries++) {  // netlink.py retries for 10 s
            if (tries) {
                close(s);
                s = socket(AF_INET, SOCK_STREAM, 0);
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
            tv.tv_sec = 2;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            ok = connect_timeout(s, &a, 2) && send(s, "readyip", 7, 0) == 7 && recv(s, buf, sizeof(buf), 0) == 5 &&
                 !memcmp(buf, "g2gip", 5);
        }
        *peer = a;
        peer->sin_port = htons(20001);
    }
    close(s);
    ESP_LOGI(TAG, "%s", ok ? "Opponent found" : "No opponent");
    if (ok) set_line("game call with %s", inet_ntoa(peer->sin_addr));
    else set_line("game call, no opponent");
    return ok;
}

// netlink.py sender/listener: modem bytes <-> UDP until either side goes away.
static void nl_exchange(const struct dial *d, const struct sockaddr_in *peer)
{
    static struct nl_tx t;
    static uint8_t in[NL_PAYLOAD], pkt[1500], out[1500];
    const struct sockaddr *to = (const struct sockaddr *)peer;
    struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(d->mode == DIAL_WAIT ? 20001 : 20002)};
    int s = socket(AF_INET, SOCK_DGRAM, 0), tos = 184;  // DSCP EF, like netlink.py
    setsockopt(s, IPPROTO_IP, IP_TOS, &tos, sizeof(tos));
    bind(s, (struct sockaddr *)&me, sizeof(me));
    sendto(s, "OPEN_SHIRO", 10, 0, to, sizeof(*peer));  // opens our NAT towards the opponent

    memset(&t, 0, sizeof(t));
    long next_seq = 0;
    TickType_t last_ping = 0, last_heard = xTaskGetTickCount();
    while (!hung_up()) {
        size_t n = xStreamBufferReceive(rx_buf, in, sizeof(in), pdMS_TO_TICKS(10));  // one tick; less rounds to 0
        if (n) {
            size_t len = nl_pack(&t, in, n, pkt);
            sendto(s, pkt, len, 0, to, sizeof(*peer));
            sendto(s, pkt, len, 0, to, sizeof(*peer));  // sent twice, like netlink.py
        }
        int len;
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        while ((len = recvfrom(s, pkt, sizeof(pkt), MSG_DONTWAIT, (struct sockaddr *)&from, &from_len)) > 0) {
            if (from.sin_addr.s_addr != peer->sin_addr.s_addr) continue;  // not the port: a NAT may change it
            last_heard = xTaskGetTickCount();
            if (len == 10 && !memcmp(pkt, "PING_SHIRO", 10)) sendto(s, "PONG_SHIRO", 10, 0, to, sizeof(*peer));
            else if (len == 10 && (!memcmp(pkt, "PONG_SHIRO", 10) || !memcmp(pkt, "OPEN_SHIRO", 10))) continue;
            else if ((n = nl_unpack(pkt, len, &next_seq, out))) tx(out, n);
        }
        if (xTaskGetTickCount() - last_ping >= pdMS_TO_TICKS(1000)) {
            sendto(s, "PING_SHIRO", 10, 0, to, sizeof(*peer));
            last_ping = xTaskGetTickCount();
        }
        if (xTaskGetTickCount() - last_heard > pdMS_TO_TICKS(30000)) {
            ESP_LOGW(TAG, "Opponent silent for 30 s");
            break;
        }
    }
    close(s);
    ESP_LOGI(TAG, "NetLink call ended");
    set_line("game call ended");
}

static void serve_netlink(const struct dial *d)
{
    struct sockaddr_in peer;
    // netlink.py modem settings: no auto-retrain, no compression, error correction fallback, DCD/DTR
    if (at("AT%E0\\V1", 3000) && at("AT%C0\\N3", 3000) && at("AT&C1&D2", 3000) && answer()) {
        if (nl_handshake(d, &peer)) nl_exchange(d, &peer);
    }
    escape_and_hang_up();
}

static void serve_ppp(void)
{
    if (!answer()) return;
    set_line("internet call, starting PPP");
    in_ppp = true;
    esp_netif_dns_info_t dns;
    esp_netif_get_dns_info(sta, ESP_NETIF_DNS_MAIN, &dns);
    LOCK_TCPIP_CORE();
    ppp_set_ipcp_dnsaddr(ppp, 0, (const ip4_addr_t *)&dns.ip.u_addr.ip4);
    ppp_listen(ppp);
    UNLOCK_TCPIP_CORE();
    // Ends on LCP terminate, LCP echo timeout (Saturn gone), or if PPP never comes up.
    while (!xSemaphoreTake(ppp_done, pdMS_TO_TICKS(60000))) {
        if (!ppp_up) {
            LOCK_TCPIP_CORE();
            ppp_close(ppp, 1);
            UNLOCK_TCPIP_CORE();
        }
    }
    in_ppp = false;
    escape_and_hang_up();
}

// shortcut: blocks the lwIP thread while the modem drains, fine for one 28.8k client.
static u32_t ppp_output_cb(ppp_pcb *pcb, const void *data, u32_t len, void *ctx)
{
    tx(data, len);
    return len;
}

static void ppp_status_cb(ppp_pcb *pcb, int err, void *ctx)
{
    ppp_up = err == PPPERR_NONE;
    if (ppp_up) {
        ESP_LOGI(TAG, "PPP up");
        set_line("internet call, PPP up");
        ip_napt_enable_no(ppp_netif.num, 1);
    } else {
        ESP_LOGI(TAG, "PPP down (%d)", err);
        set_line("internet call ended");
        xSemaphoreGive(ppp_done);
    }
}

static void wifi_retry(void *arg)
{
    esp_wifi_connect();
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT) {
        ESP_LOGI(TAG, "Wi-Fi connected");
        gpio_set_level(LED_WIFI, 1);
        xSemaphoreGive(wifi_up);
        return;
    }
    if (id == WIFI_EVENT_STA_DISCONNECTED) {
        // 201 = network not found (wrong name, 5 GHz only, out of reach), 15 or 204 = wrong password
        wifi_reason = ((wifi_event_sta_disconnected_t *)data)->reason;
        wifi_drops++;
        ESP_LOGW(TAG, "Wi-Fi not connected, reason %d", wifi_reason);
        gpio_set_level(LED_WIFI, 0);
    }
    if (configured && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
        if (portal) esp_timer_start_once(retry_timer, 30 * 1000000);  // each try scans, which can drop the phone
        else esp_wifi_connect();
    }
}

// Hold BOOT for 3 s, then let go: restarts into the setup page. Waits for the release because BOOT held
// during a reset can select download mode.
static void button_task(void *arg)
{
    const gpio_config_t boot = {.pin_bit_mask = 1ULL << GPIO_NUM_0, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    ESP_ERROR_CHECK(gpio_config(&boot));
    for (int held = 0;; vTaskDelay(pdMS_TO_TICKS(100))) {
        if (!gpio_get_level(GPIO_NUM_0)) {
            if (++held == 30) ESP_LOGW(TAG, "Release BOOT to open the Wi-Fi setup page");
        } else if (held >= 30) {
            setup_flag = SETUP_MAGIC;
            esp_restart();
        } else {
            held = 0;
        }
    }
}

static void usb_lib_task(void *arg)
{
    for (uint32_t flags;;) usb_host_lib_handle_events(portMAX_DELAY, &flags);
}

#define CONFIG_FILE "/data/config.json"
#define CONFIG_TMP "/data/config.tmp"  // the setup page's new settings, until renamed to CONFIG_FILE

// Reads Wi-Fi settings from /data/config.json, written by the setup page or `pio run -t uploadfs`.
static char hostname[33];  // optional "hostname" in config.json; empty keeps ESP-IDF's default
// Optional login of the home network page; an empty password means the setup password, an empty user any user.
static char web_user[33], web_pass[65];

static bool load_config(wifi_config_t *w)
{
    esp_vfs_spiffs_conf_t fs = {.base_path = "/data", .max_files = 1, .format_if_mount_failed = true};
    char json[512] = "", ssid[33], pass[65];
    FILE *f = esp_vfs_spiffs_register(&fs) == ESP_OK ? fopen(CONFIG_FILE, "r") : NULL;
    if (!f) f = fopen(CONFIG_TMP, "r");  // power lost between page_save's remove and rename
    if (f) {
        json[fread(json, 1, sizeof(json) - 1, f)] = 0;
        fclose(f);
    }
    if (!json_get(json, "wifi_ssid", ssid, sizeof(ssid)) || !ssid[0] || !json_get(json, "wifi_password", pass, sizeof(pass)))
        return false;
    memcpy(w->sta.ssid, ssid, strlen(ssid));  // 32-char SSIDs and 64-char keys are not NUL-terminated
    memcpy(w->sta.password, pass, strlen(pass));
    if (json_get(json, "hostname", hostname, sizeof(hostname)) && hostname[0] && !hostname_ok(hostname)) {
        ESP_LOGW(TAG, "Ignoring hostname '%s': use 1-32 letters, digits or '-'", hostname);
        hostname[0] = 0;
    }
    json_get(json, "web_user", web_user, sizeof(web_user));
    json_get(json, "web_password", web_pass, sizeof(web_pass));
    if (strchr(web_user, ':')) {  // Basic auth can't carry it
        ESP_LOGW(TAG, "Ignoring web_user: it can't contain ':'");
        web_user[0] = 0;
    }
    ESP_LOGI(TAG, "Wi-Fi network: %s", ssid);
    return true;
}

// Status, recent log and Wi-Fi form; the script refreshes status and log every 2 s.
static esp_err_t page_get(httpd_req_t *req)
{
    return httpd_resp_sendstr(req,
        "<!DOCTYPE html><html lang=en><head><meta charset=utf-8>\n"
        "<meta name=viewport content='width=device-width,initial-scale=1'><title>Saturn modem bridge</title><style>\n"
        "body{font-family:sans-serif;max-width:52em;margin:1em auto;padding:0 1em}h2{margin:1.2em 0 .4em}\n"
        "table{border-collapse:collapse;width:100%}td{padding:.3em .5em;border-bottom:1px solid #ddd;vertical-align:top}\n"
        "td:first-child{color:#555;white-space:nowrap;width:1%}#up{color:#777;font-size:90%}td,pre{overflow-wrap:anywhere}\n"
        "input:not([type=checkbox]){width:100%;max-width:24em;padding:.4em;font-size:1em;box-sizing:border-box}\n"
        "pre{background:#111;color:#ddd;padding:.5em;height:24em;overflow:auto;font-size:12px;white-space:pre-wrap;margin:0 0 .5em}\n"
        "</style></head><body><h1>Saturn modem bridge</h1>\n"
        "<h2>Status</h2><table id=st></table><p id=up>Loading...</p>\n"
        "<h2>Log</h2><pre id=lg></pre><a href=/log download=saturn-bridge-log.txt>Download log</a> <button id=rs>Restart bridge</button>\n"
        "<h2>Wi-Fi settings</h2><p>2.4 GHz networks only.</p><form method=post action=/save>\n"
        "<p><label for=s>Network name</label><br><input id=s name=ssid maxlength=32 required autocomplete=off autocapitalize=none autocorrect=off spellcheck=false></p>\n"
        "<p><label for=p>Password (leave blank if the network has none)</label><br><input id=p name=password type=password minlength=8 maxlength=64 autocapitalize=none autocorrect=off spellcheck=false>\n"
        "<br><label><input type=checkbox onchange=\"p.type=checked?'text':'password'\"> Show password</label></p>\n"
        "<p><button>Save and restart</button></p></form>\n"
        "<script>\n"
        "async function poll(){try{\n"
        "let t=await(await fetch('/status',{cache:'no-store'})).text();st.textContent='';\n"
        "for(let l of t.split('\\n'))if(l){let i=l.indexOf('\\t'),r=st.insertRow();r.insertCell().textContent=l.slice(0,i);r.insertCell().textContent=l.slice(i+1)}\n"
        "let end=lg.scrollTop+lg.clientHeight>=lg.scrollHeight-8;lg.textContent=await(await fetch('/log',{cache:'no-store'})).text();if(end)lg.scrollTop=lg.scrollHeight;\n"
        "up.textContent='Updated '+new Date().toLocaleTimeString()+', every 2 s'}\n"
        "catch(e){up.textContent='The bridge is not answering ('+new Date().toLocaleTimeString()+')'}setTimeout(poll,2000)}\n"
        "rs.onclick=async()=>{if(!confirm('Restart the bridge? A call in progress is cut.'))return;up.textContent='Restarting...';await fetch('/restart',{method:'POST'}).catch(()=>{})};poll()\n"
        "</script></body></html>\n");
}

static const char *wifi_reason_text(int r)
{
    switch (r) {
    case 201: return "network not found: name, 2.4 GHz, hidden or out of reach";
    case 15: case 204: return "wrong password?";
    case 202: return "login refused";
    case 203: return "association failed";
    case 200: return "signal lost";
    case 8: return "left the network";
    default: return "see wifi_err_reason_t in ESP-IDF";
    }
}

static const char *reset_text(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_EXT: return "reset pin";
    case ESP_RST_SW: return "restarted by the firmware";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "watchdog: something hung";
    case ESP_RST_BROWNOUT: return "brownout: the 5V supply dipped";
    default: return "other";
    }
}

static void row(char *out, size_t cap, size_t *n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = *n < cap ? vsnprintf(out + *n, cap - *n, fmt, ap) : 0;
    va_end(ap);
    if (r > 0) *n = *n + r < cap ? *n + r : cap - 1;
}

// One "label<TAB>value" line per row, for the page's table.
static esp_err_t status_get(httpd_req_t *req)
{
    char out[1200];
    size_t n = 0;
    int64_t up = esp_timer_get_time() / 1000000, since = (esp_timer_get_time() - line_since) / 1000000;
    row(out, sizeof(out), &n, "Uptime\t%lldh %02lldm %02llds\n", up / 3600, up / 60 % 60, up % 60);
    row(out, sizeof(out), &n, "Phone line\t%s, for %llds\n", line_state, since);
    row(out, sizeof(out), &n, "Last number dialed\t%s\n", last_number[0] ? last_number : "none yet");
    row(out, sizeof(out), &n, "Calls answered\t%u\n", calls);
    row(out, sizeof(out), &n, "Modem\t%s\n", modem ? "connected" : "not found: plug it into J1");
    wifi_ap_record_t ap;
    esp_netif_ip_info_t ip;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK && esp_netif_get_ip_info(sta, &ip) == ESP_OK) {
        row(out, sizeof(out), &n, "Wi-Fi\t%s, channel %d, signal %d dBm\n", (char *)ap.ssid, ap.primary, ap.rssi);
        row(out, sizeof(out), &n, "IP address\t" IPSTR ", gateway " IPSTR "\n", IP2STR(&ip.ip), IP2STR(&ip.gw));
    } else {
        row(out, sizeof(out), &n, "Wi-Fi\tnot connected\n");
    }
    if (wifi_drops)
        row(out, sizeof(out), &n, "Wi-Fi failures\t%u, last: reason %d, %s\n", wifi_drops, wifi_reason,
            wifi_reason_text(wifi_reason));
    row(out, sizeof(out), &n, "Name on network\t%s\n", hostname[0] ? hostname : CONFIG_LWIP_LOCAL_HOSTNAME);
    row(out, sizeof(out), &n, "Setup network\t%s\n", portal ? "open: SaturnBridge-Setup" : "closed");
    row(out, sizeof(out), &n, "Free memory\t%u KB, lowest %u KB\n", (unsigned)esp_get_free_heap_size() / 1024,
        (unsigned)esp_get_minimum_free_heap_size() / 1024);
    row(out, sizeof(out), &n, "Last restart\t%s\n", reset_text(esp_reset_reason()));
    const esp_app_desc_t *app = esp_app_get_description();
    row(out, sizeof(out), &n, "Firmware\tbuilt %s %s, ESP-IDF %s\n", app->date, app->time, app->idf_ver);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, out, n);
}

// The last LOG_SIZE bytes of the log, from the first whole line.
static esp_err_t log_get(httpd_req_t *req)
{
    char *copy = malloc(LOG_SIZE);
    if (!copy) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    taskENTER_CRITICAL(&log_mux);
    size_t pos = log_pos, start = pos % LOG_SIZE, n = pos < LOG_SIZE ? pos : LOG_SIZE;
    if (pos < LOG_SIZE) {
        memcpy(copy, log_ring, n);
    } else {
        memcpy(copy, log_ring + start, LOG_SIZE - start);
        memcpy(copy + LOG_SIZE - start, log_ring, start);
    }
    taskEXIT_CRITICAL(&log_mux);
    char *p = copy;
    if (pos > LOG_SIZE) {  // the oldest line lost its start
        char *nl = memchr(copy, '\n', n);
        if (nl) p = nl + 1;
    }
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, p, copy + n - p);
    free(copy);
    return err;
}

static esp_err_t restart_post(httpd_req_t *req)
{
    ESP_LOGW(TAG, "Restart requested from the web page");
    httpd_resp_sendstr(req, "Restarting");
    vTaskDelay(pdMS_TO_TICKS(500));  // let the response reach the browser
    esp_restart();
    return ESP_OK;
}

static esp_err_t page_save(httpd_req_t *req)
{
    // Encoded form: up to 3 bytes per character for a 32-char name and 64-char password, plus keys.
    char body[512], ssid[3 * 32 + 1], pass[3 * 64 + 1];
    int n = 0, r;
    if (req->content_len >= sizeof(body)) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Form too large");
    while (n < req->content_len && (r = httpd_req_recv(req, body + n, req->content_len - n)) > 0) n += r;
    if (n < req->content_len) return httpd_resp_send_err(req, HTTPD_408_REQ_TIMEOUT, "Form incomplete, nothing saved. Try again.");
    body[n] = 0;
    esp_err_t pass_err = httpd_query_key_value(body, "password", pass, sizeof(pass));  // truncated = too long
    if (pass_err == ESP_ERR_NOT_FOUND) pass[0] = 0;
    bool valid = httpd_query_key_value(body, "ssid", ssid, sizeof(ssid)) == ESP_OK && url_decode(ssid) && ssid[0] &&
                 strlen(ssid) <= 32 && (pass_err == ESP_OK || pass_err == ESP_ERR_NOT_FOUND) && url_decode(pass) &&
                 strlen(pass) <= 64 && (!pass[0] || strlen(pass) >= 8);
    if (!valid)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                   "Network name must be 1-32 characters, password empty or 8-64 characters");
    // SPIFFS can't rename over a file: write a copy, then swap, so a failed write keeps the old settings.
    FILE *f = fopen(CONFIG_TMP, "w");
    if (!f) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save");
    fputs("{\n", f);
    json_put(f, "wifi_ssid", ssid, ",");
    json_put(f, "wifi_password", pass, ",");
    json_put(f, "hostname", hostname, ",");  // keep what was set from a PC
    json_put(f, "web_user", web_user, ",");
    json_put(f, "web_password", web_pass, "");
    fputs("}\n", f);
    bool ok = fclose(f) == 0;
    if (ok) {
        remove(CONFIG_FILE);  // may not exist yet
        ok = rename(CONFIG_TMP, CONFIG_FILE) == 0;
    }
    if (!ok) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save");
    ESP_LOGI(TAG, "Setup page saved Wi-Fi network %s, restarting", ssid);
    httpd_resp_sendstr(req, "<!DOCTYPE html><html lang=en><meta charset=utf-8><title>Saved</title>"
                            "<meta name=viewport content='width=device-width,initial-scale=1'>"
                            "<p>Saved. The bridge restarts and joins your network.</p><p>If the SaturnBridge-Setup network "
                            "comes back after about a minute, the name or password was wrong, or the network is out of "
                            "reach. Join it and try again.</p></html>");
    vTaskDelay(pdMS_TO_TICKS(1000));  // let the response reach the browser
    esp_restart();
    return ESP_OK;
}

#define PORTAL_URL "http://192.168.4.1/"

// shortcut: Basic auth over plain HTTP, so anyone sniffing your Wi-Fi can read the password; fine at home.
static bool allowed(httpd_req_t *req)
{
    char auth[160] = "", origin[80] = "", host[64] = "http://";
    httpd_req_get_hdr_value_str(req, "Authorization", auth, sizeof(auth));
    if (!basic_auth_ok(auth, web_user, web_pass[0] ? web_pass : setup_pass)) {
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"Saturn bridge\"");
        httpd_resp_sendstr(req, "Login required: web_user and web_password from config.json, or else the setup "
                                "password shown in the serial log");
        return false;
    }
    // Another site's form must not ride on the password the browser remembers.
    if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_ERR_NOT_FOUND &&
        (httpd_req_get_hdr_value_str(req, "Host", host + 7, sizeof(host) - 7) != ESP_OK || strcmp(origin, host))) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Open the page from the bridge itself");
        return false;
    }
    return true;
}

static esp_err_t home_get(httpd_req_t *req) { return allowed(req) ? page_get(req) : ESP_OK; }
static esp_err_t home_save(httpd_req_t *req) { return allowed(req) ? page_save(req) : ESP_OK; }
static esp_err_t home_status(httpd_req_t *req) { return allowed(req) ? status_get(req) : ESP_OK; }
static esp_err_t home_log(httpd_req_t *req) { return allowed(req) ? log_get(req) : ESP_OK; }
static esp_err_t home_restart(httpd_req_t *req) { return allowed(req) ? restart_post(req) : ESP_OK; }

// The Wi-Fi form on your home network too, at the bridge's own address, behind the setup password.
static void start_home_page(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_open_sockets = 2;  // 4 sockets in all, leaving room for a game call
    cfg.lru_purge_enable = true;
    cfg.stack_size = 6144;  // status_get's buffer
    if (httpd_start(&home, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "Settings page failed to start");
        return;
    }
    httpd_register_uri_handler(home, &(httpd_uri_t){.uri = "/", .method = HTTP_GET, .handler = home_get});
    httpd_register_uri_handler(home, &(httpd_uri_t){.uri = "/save", .method = HTTP_POST, .handler = home_save});
    httpd_register_uri_handler(home, &(httpd_uri_t){.uri = "/status", .method = HTTP_GET, .handler = home_status});
    httpd_register_uri_handler(home, &(httpd_uri_t){.uri = "/log", .method = HTTP_GET, .handler = home_log});
    httpd_register_uri_handler(home, &(httpd_uri_t){.uri = "/restart", .method = HTTP_POST, .handler = home_restart});
    esp_netif_ip_info_t ip;
    esp_netif_get_ip_info(sta, &ip);
    if (web_pass[0])  // a password you chose may be reused elsewhere: keep it out of the log
        ESP_LOGI(TAG, "Settings page: http://" IPSTR "/, login from config.json", IP2STR(&ip.ip));
    else
        ESP_LOGI(TAG, "Settings page: http://" IPSTR "/, %s%spassword %s", IP2STR(&ip.ip), web_user[0] ? "user " : "",
                 web_user[0] ? web_user : "", setup_pass);
}

// Captive portal: phones check a known URL to detect sign-in pages; any unknown URL lands on the form.
static esp_err_t page_redirect(httpd_req_t *req, httpd_err_code_t err)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", PORTAL_URL);
    return httpd_resp_sendstr(req, "Wi-Fi setup");  // iOS ignores a redirect with an empty body
}

// Answers every DNS lookup with 192.168.4.1 while the setup page is up.
static void dns_task(void *arg)
{
    static const uint8_t ip[4] = {192, 168, 4, 1};
    uint8_t q[512], r[528];
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(53)}, from;
    struct timeval tv = {1, 0};  // wake up to notice the portal closing
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    bind(s, (struct sockaddr *)&a, sizeof(a));
    while (portal) {
        socklen_t from_len = sizeof(from);
        int n = recvfrom(s, q, sizeof(q), 0, (struct sockaddr *)&from, &from_len);
        size_t len = n > 0 ? dns_answer(q, n, ip, r, sizeof(r)) : 0;
        if (len) sendto(s, r, len, 0, (struct sockaddr *)&from, from_len);
    }
    close(s);
    vTaskDelete(NULL);
}

// Random per-board password of the setup network, created on first use. Call with Wi-Fi started: the random
// generator needs the radio.
static void setup_password(char pass[11])
{
    static const char chars[] = "abcdefghjkmnpqrstuvwxyz23456789";  // no i, l, o, 0, 1
    nvs_handle_t nvs;
    size_t size = 11;
    ESP_ERROR_CHECK(nvs_open("bridge", NVS_READWRITE, &nvs));
    if (nvs_get_str(nvs, "setup_pass", pass, &size) != ESP_OK) {
        for (int i = 0; i < 10; i++) pass[i] = chars[esp_random() % strlen(chars)];
        pass[10] = 0;
        ESP_ERROR_CHECK(nvs_set_str(nvs, "setup_pass", pass));
        ESP_ERROR_CHECK(nvs_commit(nvs));
    }
    nvs_close(nvs);
}

// "SaturnBridge-Setup" network with the Wi-Fi form at http://192.168.4.1, as a captive portal.
static void start_setup_portal(void)
{
    wifi_config_t ap = {.ap = {.ssid = "SaturnBridge-Setup", .ssid_len = strlen("SaturnBridge-Setup"), .channel = 1,
                               .max_connection = 2, .authmode = WIFI_AUTH_WPA2_PSK}};
    strcpy((char *)ap.ap.password, setup_pass);
    // shortcut: AP+STA retries your router every 30 s; a scan can briefly drop the setup page, retry if so.
    ESP_ERROR_CHECK(esp_wifi_set_mode(configured ? WIFI_MODE_APSTA : WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    // DHCP option 114 (RFC 8910): newer phones open the portal URL straight away. ESP-IDF keeps the pointer.
    static char portal_url[] = PORTAL_URL;
    esp_netif_dhcps_stop(ap_netif);
    esp_netif_dhcps_option(ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI, portal_url, strlen(portal_url));
    esp_netif_dhcps_start(ap_netif);
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_open_sockets = CONFIG_LWIP_MAX_SOCKETS - 4;  // the server itself uses 3, dns_task 1
    cfg.lru_purge_enable = true;  // phones leave idle connections open
    cfg.stack_size = 6144;  // status_get's buffer
    ESP_ERROR_CHECK(httpd_start(&portal, &cfg));
    httpd_register_uri_handler(portal, &(httpd_uri_t){.uri = "/", .method = HTTP_GET, .handler = page_get});
    httpd_register_uri_handler(portal, &(httpd_uri_t){.uri = "/save", .method = HTTP_POST, .handler = page_save});
    httpd_register_uri_handler(portal, &(httpd_uri_t){.uri = "/status", .method = HTTP_GET, .handler = status_get});
    httpd_register_uri_handler(portal, &(httpd_uri_t){.uri = "/log", .method = HTTP_GET, .handler = log_get});
    httpd_register_uri_handler(portal, &(httpd_uri_t){.uri = "/restart", .method = HTTP_POST, .handler = restart_post});
    httpd_register_err_handler(portal, HTTPD_404_NOT_FOUND, page_redirect);
    xTaskCreate(dns_task, "dns", 4096, NULL, 5, NULL);
    ESP_LOGW(TAG, "Wi-Fi setup: join the 'SaturnBridge-Setup' network, password %s, and open http://192.168.4.1", setup_pass);
}

void app_main(void)
{
    uart_vprintf = esp_log_set_vprintf(log_vprintf);  // keep a copy of the log for the web page
    wifi_config_t wifi_cfg = {0};
    bool setup_requested = setup_flag == SETUP_MAGIC;
    setup_flag = 0;
    // On request, stay off the saved network, or connecting to it would close the setup page.
    configured = load_config(&wifi_cfg) && !setup_requested;
    xTaskCreate(button_task, "button", 3072, NULL, 1, NULL);
    const gpio_config_t leds = {.pin_bit_mask = 1ULL << LED_WIFI | 1ULL << LED_LINE, .mode = GPIO_MODE_OUTPUT};
    ESP_ERROR_CHECK(gpio_config(&leds));  // both start off
    ESP_ERROR_CHECK(esp_timer_create(&(esp_timer_create_args_t){.callback = wifi_retry, .name = "wifi_retry"}, &retry_timer));

    rx_buf = xStreamBufferCreate(4096, 1);
    wifi_up = xSemaphoreCreateBinary();
    ppp_done = xSemaphoreCreateBinary();

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {  // left by other firmware
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    sta = esp_netif_create_default_wifi_sta();
    ap_netif = esp_netif_create_default_wifi_ap();
    if (hostname[0]) ESP_ERROR_CHECK(esp_netif_set_hostname(sta, hostname));  // before DHCP starts
    wifi_init_config_t wifi_init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));  // power save can hold back game packets for 100 ms or more
    setup_password(setup_pass);
    if (!configured || !xSemaphoreTake(wifi_up, pdMS_TO_TICKS(60000))) {
        start_setup_portal();
        // The setup page restarts the board once saved. Opened by the button, it gives up after 10 minutes.
        if (!xSemaphoreTake(wifi_up, setup_requested ? pdMS_TO_TICKS(600000) : portMAX_DELAY)) esp_restart();
        httpd_stop(portal);  // the router came back: close the setup network
        portal = NULL;
        esp_wifi_set_mode(WIFI_MODE_STA);
    }
    start_home_page();

    // PPP server: ESP is 192.168.167.1, Saturn gets 192.168.167.2. No PAP/CHAP required.
    ip4_addr_t addr;
    LOCK_TCPIP_CORE();
    ppp = pppos_create(&ppp_netif, ppp_output_cb, ppp_status_cb, NULL);
    IP4_ADDR(&addr, 192, 168, 167, 1);
    ppp_set_ipcp_ouraddr(ppp, &addr);
    IP4_ADDR(&addr, 192, 168, 167, 2);
    ppp_set_ipcp_hisaddr(ppp, &addr);
    UNLOCK_TCPIP_CORE();

    const usb_host_config_t host_cfg = {.intr_flags = ESP_INTR_FLAG_LEVEL1};
    ESP_ERROR_CHECK(usb_host_install(&host_cfg));
    xTaskCreate(usb_lib_task, "usb_lib", 4096, NULL, 10, NULL);
    ESP_ERROR_CHECK(cdc_acm_host_install(NULL));
    const cdc_acm_host_device_config_t dev_cfg = {
        .connection_timeout_ms = 1000,
        .out_buffer_size = 512,
        .in_buffer_size = 512,
        .event_cb = dev_event_cb,
        .data_cb = rx_cb,
    };
    ESP_LOGI(TAG, "Waiting for USB modem");
    set_line("waiting for the modem");
    while (cdc_acm_host_open(CDC_HOST_ANY_VID, CDC_HOST_ANY_PID, 0, &dev_cfg, &modem) != ESP_OK) {}
    cdc_acm_host_set_control_line_state(modem, true, true);  // DTR on, or the modem hangs up / ignores us

    for (;;) {
        struct dial d;
        TickType_t last_digit = wait_for_dial(&d);
        if (d.mode == DIAL_PPP) {
            vTaskDelayUntil(&last_digit, pdMS_TO_TICKS(10000));  // DreamPi answers ~10 s after dialing ends
            serve_ppp();
        } else if (d.mode == DIAL_UNSUPPORTED) {
            ESP_LOGW(TAG, "Number not supported (XBAND?), not answering");
            set_line("number not supported, not answered");
        } else {
            serve_netlink(&d);
        }
    }
}
