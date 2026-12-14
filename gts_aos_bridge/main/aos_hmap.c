/*
 * aos_hmap.c — heatmap 측정 중계  (2026-09-27, aos_hmap.h 참고)
 */
#include <string.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "aos_config.h"
#include "aos_hmap.h"
#include "aos_uart.h"

static const char *TAG = "AOS-HMAP";

#define Q_N          AOS_HMAP_QUEUE_N           /* 재전송 큐 칸 수 */
#define Q_DATA_MAX   (AOS_UART_DATA_MAX + 4)    /* u16 hseq, u16 rsv + payload */

typedef struct {
    bool     used;
    uint8_t  cmd;              /* AOS_CMD_HMAP_DATA / _DONE */
    uint16_t hseq;
    uint16_t len;
    int64_t  t_sent;           /* 0 = 아직 안 보냄 */
    uint16_t tries;
    uint8_t  data[Q_DATA_MAX];
} q_item_t;

static SemaphoreHandle_t s_lock;
static q_item_t *s_q;          /* 힙 (Q_N × ~1 KB) */
static uint16_t  s_hseq;
static uint32_t  s_dropped;

static aos_hmap_send_fn s_send;
static aos_hmap_ack_fn  s_ack;

/* STM32 → 서버로 그대로 올릴 응답 (0x88 설정, 0x8E 상태) — 최신 것만 */
static uint8_t  s_cfg[256];
static uint16_t s_cfg_len;
static bool     s_cfg_new;
static uint8_t  s_st[20];
static bool     s_st_new;
static uint8_t  s_state;       /* 0 idle 1 running 2 paused 3 done 4 aborted */
static int64_t  s_last_data_ms;
static bool     s_need_uack;   /* 0x86 을 받았다 → STM32 에 0x8D 로 수신 확인 */

static inline int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

/* ── UART 수신 훅 (수신 태스크 문맥) ───────────────────────────────── */

static void enqueue(uint8_t cmd, const uint8_t *d, uint16_t n)
{
    if (n + 4 > Q_DATA_MAX) { ESP_LOGE(TAG, "0x%02X %u byte — 너무 큼", cmd, n); return; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    q_item_t *it = NULL;
    for (int i = 0; i < Q_N; i++) if (!s_q[i].used) { it = &s_q[i]; break; }
    if (!it) {
        /* 가득 참 — 가장 오래된 heatmap 을 버린다 (서버 run 은 받은 데까지 유효) */
        int old = 0;
        for (int i = 1; i < Q_N; i++) if ((uint16_t)(s_q[i].hseq - s_q[old].hseq) > 0x8000) old = i;
        it = &s_q[old];
        s_dropped++;
        ESP_LOGE(TAG, "큐 가득 참 — hseq %u 버림 (누적 %lu)", it->hseq, (unsigned long)s_dropped);
    }
    it->used   = true;
    it->cmd    = cmd;
    it->hseq   = ++s_hseq ? s_hseq : ++s_hseq;       /* 0 은 쓰지 않는다 */
    it->len    = (uint16_t)(n + 4);
    it->t_sent = 0;
    it->tries  = 0;
    it->data[0] = (uint8_t)(it->hseq & 0xFF);
    it->data[1] = (uint8_t)(it->hseq >> 8);
    it->data[2] = it->data[3] = 0;
    memcpy(&it->data[4], d, n);
    xSemaphoreGive(s_lock);
}

static void uart_hook(uint8_t cmd, const uint8_t *d, uint16_t n)
{
    switch (cmd) {
    case AOS_UART_HMAP_DATA:
        if (n < 8) break;
        ESP_LOGI(TAG, "0x86 S[%u,%u] H[%u,%u] %u×%u (%u byte)", d[0], d[1], d[6], d[7],
                 d[2] | (d[3] << 8), d[4] | (d[5] << 8), n);
        enqueue(AOS_CMD_HMAP_DATA, d, n);
        s_last_data_ms = now_ms();
        s_state = 1;
        s_need_uack = true;
        break;
    case AOS_UART_HMAP_DONE:
        if (n < 8) break;
        ESP_LOGW(TAG, "0x85 완료 status=%u", d[0]);
        enqueue(AOS_CMD_HMAP_DONE, d, 8);
        s_state = d[0] ? 4 : 3;
        s_need_uack = true;        /* F/W 2026-09-27 부터 0x85 도 수신 확인을 기다린다 (최대 3회) */
        break;
    case AOS_UART_HMAP_RUN_STATUS:
        if (n < 20) break;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        memcpy(s_st, d, 20); s_st_new = true;
        xSemaphoreGive(s_lock);
        s_state = d[0];
        break;
    case AOS_UART_HMAP_CFG:
        if (n > sizeof(s_cfg)) break;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        memcpy(s_cfg, d, n); s_cfg_len = n; s_cfg_new = true;
        xSemaphoreGive(s_lock);
        break;
    default:
        break;
    }
}

void aos_hmap_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_q = calloc(Q_N, sizeof(q_item_t));
    if (!s_q) ESP_LOGE(TAG, "큐 할당 실패");
    aos_uart_set_hook(uart_hook);
}

void aos_hmap_bind(aos_hmap_send_fn send, aos_hmap_ack_fn ack)
{
    s_send = send;
    s_ack  = ack;
}

bool aos_hmap_active(void)
{
    if (s_state == 1 || s_state == 2) return true;
    return s_last_data_ms && now_ms() - s_last_data_ms < AOS_HMAP_ACTIVE_HOLD_MS;
}

/* ── 서버 명령 ─────────────────────────────────────────────────────── */

static void relay(const aos_frame_t *f, uint8_t ucmd, const uint8_t *d, uint16_t n)
{
    bool ok = aos_uart_send(ucmd, d, n);
    if (s_ack) s_ack(f->cmd, ok ? AOS_RES_OK : AOS_RES_UART_FAIL, f->seq);
}

bool aos_hmap_handle(const aos_frame_t *f)
{
    const uint8_t *p = f->payload;
    uint16_t n = f->payload_len;

    switch (f->cmd) {
    case AOS_CMD_HMAP_CFG_Q:    relay(f, AOS_UART_HMAP_CFG_QUERY, NULL, 0); return true;
    case AOS_CMD_HMAP_CFG_SAVE: relay(f, AOS_UART_HMAP_CFG_SAVE, NULL, 0);  return true;
    case AOS_CMD_HMAP_QUERY:    relay(f, AOS_UART_HMAP_RUN_QUERY, NULL, 0); return true;

    case AOS_CMD_HMAP_CFG_SET:
        if (n < 240) { if (s_ack) s_ack(f->cmd, AOS_RES_BAD_SIZE, f->seq); return true; }
        relay(f, AOS_UART_HMAP_CFG_SET, p, n);
        return true;

    case AOS_CMD_HMAP_SAMPLE:
        if (n < 2 || p[0] == 0 || n < 2u + 16u * p[0]) {
            if (s_ack) s_ack(f->cmd, AOS_RES_BAD_SIZE, f->seq);
            return true;
        }
        ESP_LOGI(TAG, "샘플 세트 %u 개", p[0]);
        relay(f, AOS_UART_HMAP_SAMPLE_SET, p, (uint16_t)(2 + 16 * p[0]));
        return true;

    case AOS_CMD_HMAP_START:
        if (n < 1 || p[0] > 2) { if (s_ack) s_ack(f->cmd, AOS_RES_RANGE, f->seq); return true; }
        ESP_LOGW(TAG, "측정 시작 mode=%u", p[0]);
        relay(f, AOS_UART_HMAP_RUN_START, p, 1);
        return true;

    case AOS_CMD_HMAP_CTRL:
        if (n < 1 || p[0] > 2) { if (s_ack) s_ack(f->cmd, AOS_RES_RANGE, f->seq); return true; }
        ESP_LOGW(TAG, "측정 제어 action=%u", p[0]);
        relay(f, AOS_UART_HMAP_RUN_CTRL, p, 1);
        return true;

    case AOS_CMD_HMAP_ACK:
        if (n >= 2) {
            uint16_t h = (uint16_t)(p[0] | (p[1] << 8));
            xSemaphoreTake(s_lock, portMAX_DELAY);
            for (int i = 0; i < Q_N; i++)
                if (s_q[i].used && s_q[i].hseq == h) { s_q[i].used = false; break; }
            xSemaphoreGive(s_lock);
        }
        return true;

    case AOS_CMD_HMAP_CFG: case AOS_CMD_HMAP_STATUS: case AOS_CMD_HMAP_DATA: case AOS_CMD_HMAP_DONE:
        return true;            /* A→S 전용 */
    default:
        return false;
    }
}

/* ── 주기 처리 ─────────────────────────────────────────────────────── */

void aos_hmap_tick(void)
{
    if (!s_q) return;
    int64_t t = now_ms();

    if (s_need_uack) {                 /* STM32 에 수신 확인 + 진행 상태 요청 */
        s_need_uack = false;
        aos_uart_send(AOS_UART_HMAP_RUN_QUERY, NULL, 0);
    }

    static uint8_t buf[Q_DATA_MAX];
    uint8_t  cmd = 0;
    uint16_t len = 0;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_st_new)  { s_st_new = false;  memcpy(buf, s_st, 20); cmd = AOS_CMD_HMAP_STATUS; len = 20; }
    xSemaphoreGive(s_lock);
    if (cmd && s_send) s_send(cmd, 0, buf, len);

    cmd = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_cfg_new) { s_cfg_new = false; memcpy(buf, s_cfg, s_cfg_len); cmd = AOS_CMD_HMAP_CFG; len = s_cfg_len; }
    xSemaphoreGive(s_lock);
    if (cmd && s_send) s_send(cmd, 0, buf, len);

    /* 재전송 큐 — hseq 오름차순으로 한 번에 최대 4개 */
    for (int k = 0; k < 4; k++) {
        int pick = -1;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        for (int i = 0; i < Q_N; i++) {
            q_item_t *it = &s_q[i];
            if (!it->used) continue;
            if (it->t_sent && t - it->t_sent < AOS_HMAP_RESEND_MS) continue;
            if (it->cmd == AOS_CMD_HMAP_DONE) {      /* 완료는 앞선 heatmap 이 모두 ACK 된 뒤에 —
                                                        먼저 가면 서버가 run 을 닫아 늦은 heatmap 을 버린다 */
                bool older = false;
                for (int j = 0; j < Q_N; j++)
                    if (s_q[j].used && s_q[j].cmd == AOS_CMD_HMAP_DATA &&
                        (uint16_t)(s_q[j].hseq - it->hseq) > 0x8000) { older = true; break; }
                if (older) continue;
            }
            if (pick < 0 || (uint16_t)(it->hseq - s_q[pick].hseq) > 0x8000) pick = i;
        }
        if (pick >= 0) {
            q_item_t *it = &s_q[pick];
            it->t_sent = t;
            it->tries++;
            cmd = it->cmd; len = it->len;
            memcpy(buf, it->data, len);
            if (it->tries > 1)
                ESP_LOGW(TAG, "재전송 hseq=%u (%u회)", it->hseq, it->tries);
        }
        xSemaphoreGive(s_lock);
        if (pick < 0) break;
        if (s_send) s_send(cmd, 0, buf, len);
    }
}
