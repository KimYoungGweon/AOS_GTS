/*
 * dev_id.c — 장치 ID NVS 저장 + UART0 시리얼 콘솔 (규격은 dev_id.h)
 */
#include "dev_id.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_wifi.h"
#include "esp_netif.h"

static const char *TAG = "DEV_ID";

#define NVS_NS          "devid"
#define NVS_KEY         "did"
#define NVS_SSID        "ssid"
#define NVS_PASS        "pass"
#define SCAN_MAX        20
#define CON_UART        UART_NUM_0
#define CON_BUF         256

static dev_id_cfg_t s_cfg;
static uint8_t      s_did;

/* ── NVS ─────────────────────────────────────────────────────────── */

static bool nvs_load(uint8_t *did)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    uint8_t v = 0;
    esp_err_t e = nvs_get_u8(h, NVS_KEY, &v);
    nvs_close(h);
    if (e != ESP_OK) return false;
    *did = v;
    return true;
}

bool dev_id_set(uint8_t did)
{
    if (did < DEV_ID_MIN || did > DEV_ID_MAX) return false;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t e = nvs_set_u8(h, NVS_KEY, did);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    if (e != ESP_OK) return false;
    s_did = did;
    ESP_LOGI(TAG, "DID saved = %u", did);
    return true;
}

uint8_t dev_id_get(void) { return s_did; }

bool dev_id_is_set(void) { return s_did >= DEV_ID_MIN && s_did <= DEV_ID_MAX; }

void dev_id_hostname(char *out, int len, const char *prefix)
{
    snprintf(out, (size_t)len, "%s-%02u", prefix, s_did);
}

/* ── Wi-Fi 접속 정보 (NVS) ───────────────────────────────────────── */

static bool s_wifi_from_nvs;

bool dev_id_wifi_get(char *ssid, int ssid_len, char *pass, int pass_len)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    char s[33] = {0}, p[65] = {0};
    size_t sl = sizeof(s), pl = sizeof(p);
    esp_err_t e1 = nvs_get_str(h, NVS_SSID, s, &sl);
    esp_err_t e2 = nvs_get_str(h, NVS_PASS, p, &pl);
    nvs_close(h);
    if (e1 != ESP_OK || !s[0]) return false;
    if (e2 != ESP_OK) p[0] = 0;             /* 개방 AP */
    snprintf(ssid, (size_t)ssid_len, "%s", s);
    snprintf(pass, (size_t)pass_len, "%s", p);
    s_wifi_from_nvs = true;
    return true;
}

bool dev_id_wifi_set(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0] || strlen(ssid) > 32) return false;
    if (pass && strlen(pass) > 64) return false;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t e = nvs_set_str(h, NVS_SSID, ssid);
    if (e == ESP_OK) e = nvs_set_str(h, NVS_PASS, pass ? pass : "");
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    if (e == ESP_OK) ESP_LOGI(TAG, "WiFi saved SSID=%s", ssid);
    return e == ESP_OK;
}

bool dev_id_wifi_clear(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    nvs_erase_key(h, NVS_SSID);
    nvs_erase_key(h, NVS_PASS);
    esp_err_t e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK;
}

/* ── 콘솔 ────────────────────────────────────────────────────────── */

static void con_reply(const char *s)
{
    uart_write_bytes(CON_UART, "#ID ", 4);
    uart_write_bytes(CON_UART, s, strlen(s));
    uart_write_bytes(CON_UART, "\r\n", 2);
}

static void con_reboot(uint32_t delay_ms)
{
    uart_wait_tx_done(CON_UART, pdMS_TO_TICKS(200));
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
    esp_restart();
}

/* WIFI? — 현재 접속 상태 */
static void con_wifi_status(void)
{
    char buf[200];
    wifi_ap_record_t ap;
    wifi_config_t    wc;
    const char *state = "DISCONNECTED";
    char ssid[33] = "";
    int  rssi = 0;
    char ip[16] = "0.0.0.0";

    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        state = "CONNECTED";
        snprintf(ssid, sizeof(ssid), "%s", (const char *)ap.ssid);
        rssi = ap.rssi;
        esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        esp_netif_ip_info_t ipi;
        if (nif && esp_netif_get_ip_info(nif, &ipi) == ESP_OK)
            snprintf(ip, sizeof(ip), IPSTR, IP2STR(&ipi.ip));
    } else if (esp_wifi_get_config(WIFI_IF_STA, &wc) == ESP_OK) {
        snprintf(ssid, sizeof(ssid), "%s", (const char *)wc.sta.ssid);
        state = ssid[0] ? "CONNECTING" : "NO_CONFIG";
    }
    snprintf(buf, sizeof(buf), "WIFI STATE=%s IP=%s RSSI=%d SRC=%s SSID=%s",
             state, ip, rssi, s_wifi_from_nvs ? "NVS" : "DEFAULT", ssid);
    con_reply(buf);
}

/* WSCAN — 주변 AP 목록 (RSSI 순) */
static void con_wifi_scan(void)
{
    char buf[120];
    esp_err_t e = ESP_FAIL;
    for (int i = 0; i < 3 && e != ESP_OK; i++) {
        e = esp_wifi_scan_start(NULL, true);        /* 블로킹, 보통 1~3초 */
        if (e != ESP_OK) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    if (e != ESP_OK) {
        snprintf(buf, sizeof(buf), "ERR scan 0x%x (%s)", e, esp_err_to_name(e));
        con_reply(buf);
        return;
    }
    uint16_t n = SCAN_MAX;
    static wifi_ap_record_t recs[SCAN_MAX];
    if (esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) {
        con_reply("ERR scan records");
        return;
    }
    con_reply("SCAN BEGIN");
    int shown = 0;
    for (int i = 0; i < n; i++) {
        if (!recs[i].ssid[0]) continue;             /* 숨김 SSID 는 뺀다 */
        snprintf(buf, sizeof(buf), "AP %d RSSI=%d AUTH=%d SSID=%s",
                 ++shown, recs[i].rssi, (int)recs[i].authmode, (const char *)recs[i].ssid);
        con_reply(buf);
    }
    snprintf(buf, sizeof(buf), "SCAN END %d", shown);
    con_reply(buf);
}

static void con_handle(char *line)
{
    /* 앞뒤 공백 제거 */
    while (*line && isspace((unsigned char)*line)) line++;
    char *end = line + strlen(line);
    while (end > line && isspace((unsigned char)end[-1])) *--end = 0;
    if (!*line) return;

    /* 명령 토큰('=' 앞까지)만 대문자화 — 인자(SSID/비번)는 그대로 둔다 */
    char *arg = strchr(line, '=');
    char *tokend = arg ? arg : end;
    for (char *p = line; p < tokend; p++) *p = (char)toupper((unsigned char)*p);
    if (arg) *arg++ = 0;        /* '=' 를 NUL 로 바꿔 토큰과 인자를 분리 (2026-10-17 버그 수정:
                                   안 끊으면 "ID=1" 이 "ID" 와 strcmp 불일치 → ERR unknown) */

    char buf[160];

    if (strcmp(line, "ID?") == 0) {
        uint8_t mac[6] = {0};
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        snprintf(buf, sizeof(buf),
                 "DTYPE=%u DID=%u MAC=%02X:%02X:%02X:%02X:%02X:%02X MODEL=%s FW=%s",
                 s_cfg.dtype, s_did,
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                 s_cfg.model ? s_cfg.model : "?", s_cfg.fw ? s_cfg.fw : "?");
        con_reply(buf);
        return;
    }

    if (strcmp(line, "ID") == 0 && arg) {               /* ID=n */
        char *ep;
        long v = strtol(arg, &ep, 10);
        if (ep == arg || *ep || v < DEV_ID_MIN || v > DEV_ID_MAX) {
            snprintf(buf, sizeof(buf), "ERR range %d..%d", DEV_ID_MIN, DEV_ID_MAX);
            con_reply(buf);
            return;
        }
        if (!dev_id_set((uint8_t)v)) { con_reply("ERR nvs"); return; }
        snprintf(buf, sizeof(buf), "OK DID=%ld", v);
        con_reply(buf);
        con_reboot(1000);                               /* hostname 반영 */
        return;
    }

    if (strcmp(line, "REBOOT") == 0) {
        con_reply("OK REBOOT");
        con_reboot(300);
        return;
    }

    if (strcmp(line, "WIFI?") == 0) { con_wifi_status(); return; }
    if (strcmp(line, "WSCAN") == 0) { con_wifi_scan();   return; }

    if (strcmp(line, "WSET") == 0 && arg) {             /* WSET=ssid|pass */
        char *sep = strchr(arg, '|');
        const char *pass = "";
        if (sep) { *sep = 0; pass = sep + 1; }
        if (!*arg || strlen(arg) > 32)  { con_reply("ERR ssid 1..32");  return; }
        if (strlen(pass) > 64)          { con_reply("ERR pass max 64"); return; }
        if (*pass && strlen(pass) < 8)  { con_reply("ERR pass min 8 (or empty for open AP)"); return; }
        if (!dev_id_wifi_set(arg, pass)) { con_reply("ERR nvs"); return; }
        snprintf(buf, sizeof(buf), "OK WIFI SSID=%s", arg);
        con_reply(buf);
        con_reboot(1000);
        return;
    }

    if (strcmp(line, "WCLR") == 0) {
        if (!dev_id_wifi_clear()) { con_reply("ERR nvs"); return; }
        con_reply("OK WCLR");
        con_reboot(1000);
        return;
    }

    con_reply("ERR unknown (ID? | ID=n | REBOOT | WIFI? | WSCAN | WSET=ssid|pass | WCLR)");
}

static void con_task(void *arg)
{
    (void)arg;
    char    line[CON_BUF];
    int     n = 0;
    uint8_t ch;

    while (1) {
        int r = uart_read_bytes(CON_UART, &ch, 1, pdMS_TO_TICKS(100));
        if (r <= 0) continue;
        if (ch == '\n' || ch == '\r') {
            if (n) { line[n] = 0; con_handle(line); n = 0; }
        } else if (n < CON_BUF - 1) {
            line[n++] = (char)ch;
        } else {
            n = 0;                              /* 너무 길면 버린다 */
        }
    }
}

/* ── 초기화 ──────────────────────────────────────────────────────── */

void dev_id_init(const dev_id_cfg_t *cfg)
{
    if (cfg) s_cfg = *cfg;

    uint8_t v;
    if (nvs_load(&v) && v >= DEV_ID_MIN && v <= DEV_ID_MAX) {
        s_did = v;
        ESP_LOGI(TAG, "DID from NVS = %u", s_did);
    } else {
        s_did = s_cfg.default_did;
        ESP_LOGW(TAG, "DID not in NVS -> default %u", s_did);
    }
    if (!dev_id_is_set()) {
        ESP_LOGW(TAG, "*** DID NOT SET (0) — UDP disabled. Set with ID_Set_Util: id_util.py set N ***");
    }

    /* UART0 는 부트로더/로그가 이미 115200 으로 쓰고 있다. 드라이버만 얹어
     * 수신 큐를 만든다. 로그 출력(ets_printf)은 영향받지 않는다.           */
    if (!uart_is_driver_installed(CON_UART)) {
        uart_driver_install(CON_UART, 512, 0, 0, NULL, 0);
    }
    xTaskCreate(con_task, "dev_id_con", 3072, NULL, 3, NULL);
    ESP_LOGI(TAG, "console ready: ID? ID=n REBOOT WIFI? WSCAN WSET=ssid|pass WCLR");
}
