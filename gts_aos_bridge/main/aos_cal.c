/*
 * aos_cal.c — 캘리브레이션 명령 (UDP 0x46~0x4B)  (2026-09-27)
 *
 * 흐름
 *   CAL_QUERY  : 0xA1 요청 → aos_uart 가 응답을 s_cal_buf 에 넣고 count++ →
 *                tick 에서 count 가 바뀌고 type 이 맞으면 서버 seq 로 0x49 송신.
 *                AOS_CAL_QUERY_TIMEOUT_MS 안에 안 오면 버린다 (서버가 재시도).
 *   CAL_SENSE_Q: 0x03 HV_Vs 누적 시작 → window 가 지나면 평균/최소/최대/개수를
 *                0x4B 로 송신. n=0 이면 서버가 "HV_Vs 없음" 으로 판단한다.
 *   CAL_MODE   : 표시용 플래그. 서버가 끊겨도 영원히 켜져 있지 않도록
 *                AOS_CAL_MODE_TIMEOUT_MS 동안 브리지 명령이 없으면 끈다.
 */
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"

#include "aos_config.h"
#include "aos_cal.h"
#include "aos_uart.h"

static const char *TAG = "AOS-CAL";

#define CAL_TYPE_MAX   5u          /* 0 HV_DAC … 5 BIAS_VS */
#define CAL_SENSE_MIN_MS 20u

static aos_cal_send_fn s_send;
static aos_cal_ack_fn  s_ack;

static bool     s_mode;
static int64_t  s_mode_t;          /* 마지막 캘리브레이션 명령 시각 (ms) */

static struct {
    bool     on;
    uint16_t seq;
    uint8_t  type;
    uint32_t base;                 /* 요청 시점 s_cal_count */
    int64_t  t0;
} s_q;

static struct {
    bool     on;
    uint16_t seq;
    int64_t  due;
} s_s;

static uint8_t s_buf[AOS_UART_DATA_MAX];

static inline int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

void aos_cal_init(aos_cal_send_fn send, aos_cal_ack_fn ack)
{
    s_send = send;
    s_ack  = ack;
}

bool aos_cal_active(void) { return s_mode; }

static void ack(uint8_t cmd, uint8_t res, uint16_t seq)
{
    if (s_ack) s_ack(cmd, res, seq);
}

static bool type_no_ok(uint8_t type, uint8_t no)
{
    return type <= CAL_TYPE_MAX && no >= 2 && no <= AOS_CAL_NO_MAX;
}

bool aos_cal_handle(const aos_frame_t *f)
{
    const uint8_t *p = f->payload;
    uint16_t len = f->payload_len;

    switch (f->cmd) {

    case AOS_CMD_CAL_MODE:
        if (len < 1) { ack(f->cmd, AOS_RES_BAD_SIZE, f->seq); return true; }
        s_mode   = p[0] != 0;
        s_mode_t = now_ms();
        if (!s_mode) { s_q.on = false; if (s_s.on) { s_s.on = false; aos_uart_sense_end(NULL, NULL, NULL, NULL); } }
        ESP_LOGW(TAG, "CAL_MODE %s", s_mode ? "ON" : "OFF");
        ack(f->cmd, AOS_RES_OK, f->seq);
        return true;

    case AOS_CMD_CAL_WRITE: {
        s_mode_t = now_ms();
        if (len < 2) { ack(f->cmd, AOS_RES_BAD_SIZE, f->seq); return true; }
        uint8_t type = p[0], no = p[1];
        if (!type_no_ok(type, no)) {
            /* STM32 0xA0 는 경계 검사가 없다 — CAL_NO 를 넘기면 RAM 을 덮어쓴다 */
            ESP_LOGE(TAG, "CAL_WRITE 거부 type=%u no=%u (max %u)", type, no, AOS_CAL_NO_MAX);
            ack(f->cmd, AOS_RES_RANGE, f->seq);
            return true;
        }
        if (len != 2u + 6u * no) {
            ESP_LOGE(TAG, "CAL_WRITE 길이 %u != %u", len, 2u + 6u * no);
            ack(f->cmd, AOS_RES_BAD_SIZE, f->seq);
            return true;
        }
        bool ok = aos_uart_cal_write(p, len);
        ack(f->cmd, ok ? AOS_RES_OK : AOS_RES_UART_FAIL, f->seq);
        return true;
    }

    case AOS_CMD_CAL_QUERY: {
        s_mode_t = now_ms();
        if (len < 1) { ack(f->cmd, AOS_RES_BAD_SIZE, f->seq); return true; }
        uint8_t type = p[0];
        if (type > CAL_TYPE_MAX) { ack(f->cmd, AOS_RES_RANGE, f->seq); return true; }
        if (s_q.on && s_q.seq != f->seq) ESP_LOGW(TAG, "CAL_QUERY seq %u 대체 → %u", s_q.seq, f->seq);
        s_q.base = aos_uart_cal_reply(NULL, 0, NULL);
        s_q.seq  = f->seq;
        s_q.type = type;
        s_q.t0   = now_ms();
        s_q.on   = aos_uart_cal_query(type);
        if (!s_q.on) ack(f->cmd, AOS_RES_UART_FAIL, f->seq);
        return true;
    }

    case AOS_CMD_CAL_SENSE_Q: {
        s_mode_t = now_ms();
        uint16_t w = (len >= 2) ? (uint16_t)(p[0] | (p[1] << 8)) : 200;
        if (w < CAL_SENSE_MIN_MS)     w = CAL_SENSE_MIN_MS;
        if (w > AOS_CAL_SENSE_MAX_MS) w = AOS_CAL_SENSE_MAX_MS;
        aos_uart_sense_begin();        /* 진행 중이던 것은 새로 시작 */
        s_s.on  = true;
        s_s.seq = f->seq;
        s_s.due = now_ms() + w;
        return true;
    }

    case AOS_CMD_CAL_TABLE:
    case AOS_CMD_CAL_SENSE:
        return true;                   /* A→S 전용 — 무시 */

    default:
        return false;
    }
}

void aos_cal_tick(void)
{
    int64_t t = now_ms();

    if (s_q.on) {
        uint16_t n = 0;
        uint32_t c = aos_uart_cal_reply(s_buf, sizeof(s_buf), &n);
        if (c != s_q.base && n >= 2 && s_buf[0] == s_q.type) {
            s_q.on = false;
            ESP_LOGI(TAG, "CAL_TABLE type=%u no=%u (%u byte)", s_buf[0], s_buf[1], n);
            if (s_send) s_send(AOS_CMD_CAL_TABLE, s_q.seq, s_buf, n);
        } else if (c != s_q.base) {
            s_q.base = c;              /* 다른 type 응답 — 계속 기다린다 */
        } else if (t - s_q.t0 >= AOS_CAL_QUERY_TIMEOUT_MS) {
            s_q.on = false;
            ESP_LOGW(TAG, "CAL_QUERY type=%u 응답 없음 (%d ms)", s_q.type, AOS_CAL_QUERY_TIMEOUT_MS);
        }
    }

    if (s_s.on && t >= s_s.due) {
        s_s.on = false;
        float avg, mn, mx; uint32_t age;           /* packed 멤버 주소를 넘기지 않는다 */
        uint16_t n = aos_uart_sense_end(&avg, &mn, &mx, &age);
        aos_cal_sense_t r;
        memset(&r, 0, sizeof(r));
        r.avg = avg; r.min = mn; r.max = mx; r.n = n; r.age_ms = age;
        if (s_send) s_send(AOS_CMD_CAL_SENSE, s_s.seq, &r, sizeof(r));
    }

    if (s_mode && t - s_mode_t >= AOS_CAL_MODE_TIMEOUT_MS) {
        s_mode = false;
        ESP_LOGW(TAG, "CAL_MODE 시간 초과 → OFF");
    }
}
