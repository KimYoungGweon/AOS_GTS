/*
 * aos_hmap.h — heatmap 측정 중계 (UDP 0x50~0x5B ↔ STM32 0x85~0x8F)  2026-09-27
 *
 * STM32 F/W 가 측정 순회를 스스로 돈다 (Hmap_Run.c). 브리지는
 *   - 서버 명령을 UART 로 넘기고 (샘플 세트 · 시작 · 제어 · 조회 · 격자 설정)
 *   - STM32 가 올리는 0x86 heatmap / 0x85 완료를 큐에 담아 서버 ACK(0x5A) 까지 재전송하고
 *   - 0x86 을 온전히 받으면 STM32 에 0x8D 를 보내 수신 확인을 대신한다
 *     (F/W Hmap_CMD_Send_CTL 은 2초 안에 아무 프레임이 오면 받은 것으로 본다 → 최대 3회 재송신)
 * 측정 중에는 aos_ctrl 의 1초 0x02 조회를 멈춘다 — 그 프레임이 가짜 수신 확인이 되기 때문.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aos_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*aos_hmap_send_fn)(uint8_t cmd, uint16_t seq, const void *p, uint16_t len);
typedef void (*aos_hmap_ack_fn)(uint8_t cmd, uint8_t result, uint16_t seq);

/** UART 훅 등록. aos_uart_init() 뒤, 소켓 전에 불러도 된다. */
void aos_hmap_init(void);

/** 송신 함수 등록 (소켓을 연 뒤). */
void aos_hmap_bind(aos_hmap_send_fn send, aos_hmap_ack_fn ack);

/** 0x50~0x5B 면 처리하고 true. */
bool aos_hmap_handle(const aos_frame_t *f);

/** UDP 루프에서 매번 — 큐 송신·재전송, 상태 송신. */
void aos_hmap_tick(void);

/** STM32 가 측정 중인가 (0x8E state=running, 또는 최근 0x86 수신). */
bool aos_hmap_active(void);

#ifdef __cplusplus
}
#endif
