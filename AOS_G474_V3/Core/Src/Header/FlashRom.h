#ifndef __FLASHROM__
#define __FLASHROM__

#ifdef __FLASHROM_H__
	#define EXT_FLASHROM
#else
	#define EXT_FLASHROM extern
#endif

#include "mType.h"

/* =========================================================
 * FlashRom — 내장 Flash 로 구 EEPROM(AT25256, 32 KB) 대체  (2026-12-14, V3 보드)
 *
 *  내장 Flash 의 마지막 32 KB (0x0807_8000 ~ 0x0807_FFFF, 링커에서 ROM 480 KB 로 줄임)를
 *  구 EEPROM 주소 0x0000 ~ 0x7FFF 에 1:1 로 대응시킨다.
 *  그래서 CAL 레코드(0x2000 + type×0x400), HMAP_CFG(0x4000), FRQ_CAL(0x0010) 배치는
 *  V2 와 같다 (CAL_CTL.c · hmap.h 주소 그대로).
 *
 *  - 읽기  : Flash 를 그대로 읽는다 (지운 곳 = 0xFF — 빈 EEPROM 과 같다).
 *  - 쓰기  : 페이지 단위 read-modify-erase-program. 바뀌는 내용이 없으면 지우지 않는다.
 *            페이지 = 2 KB (DBANK=1, 기본) / 4 KB (DBANK=0) — 실행 중 OPTR 로 판단.
 *            페이지 1장 지우기 ≈ 20 ms → 레코드는 FLASHROM_WRITE_BUF 로 한 번에 쓸 것.
 *            (바이트 단위로 여러 번 부르면 그만큼 페이지를 다시 지운다 — 수명·시간 손해)
 * ========================================================= */

#define FLASHROM_BASE		0x08078000UL
#define FLASHROM_SIZE		0x8000UL

EXT_FLASHROM void FLASHROM_INIT(void);
EXT_FLASHROM u8   FLASHROM_READ(u16 add);
EXT_FLASHROM void FLASHROM_READ_BUF(u16 add, u8 *p, u16 n);
EXT_FLASHROM u8   FLASHROM_WRITE_BUF(u16 add, const u8 *p, u16 n);	/* 1 = 성공(되읽기 일치) */

#endif
