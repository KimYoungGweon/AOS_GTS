/*
 * aos_cal.h — 캘리브레이션 명령 (UDP 0x46~0x4B) 처리  (2026-09-27)
 *
 *   0x46 CAL_MODE    S→A  u8 on, pad[3]              → ACK
 *   0x47 CAL_WRITE   S→A  STM32 0xA0 payload 그대로   → ACK (UART 송신 후)
 *   0x48 CAL_QUERY   S→A  u8 type, pad[3]            → 0x49 CAL_TABLE (seq 에코)
 *   0x4A CAL_SENSE_Q S→A  u16 window_ms, u16 rsv     → 0x4B CAL_SENSE (seq 에코)
 *
 * 브리지는 테이블 내용을 해석하지 않는다. 계산은 모두 서버(caltable.py)가 한다.
 * 브리지가 하는 일은 형식 검사(type · 점 개수 · 길이)와, STM32 가 응답하지 않는
 * 0xA0 을 대신해 ACK 을 돌려주는 것, 0xA1 응답과 0x03 HV_Vs 평균을 서버 seq 에
 * 맞춰 올려 주는 것뿐이다.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aos_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*aos_cal_send_fn)(uint8_t cmd, uint16_t seq, const void *p, uint16_t len);
typedef void (*aos_cal_ack_fn)(uint8_t cmd, uint8_t result, uint16_t seq);

/** 송신 함수를 등록한다 (소켓을 연 뒤). */
void aos_cal_init(aos_cal_send_fn send, aos_cal_ack_fn ack);

/** 0x46~0x4B 면 처리하고 true. 아니면 false (호출자가 계속 디스패치). */
bool aos_cal_handle(const aos_frame_t *f);

/** UDP 루프에서 매번 호출 — 대기 중인 조회/측정 응답을 내보낸다. */
void aos_cal_tick(void);

/** 서버가 CAL_MODE ON 을 보냈고 아직 시간 초과가 아니면 true. */
bool aos_cal_active(void);

#ifdef __cplusplus
}
#endif
