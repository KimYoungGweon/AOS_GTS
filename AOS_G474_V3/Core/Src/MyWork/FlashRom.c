/*
 * FlashRom.c — 내장 Flash 32 KB 를 구 SPI EEPROM 주소 공간처럼 쓴다 (2026-12-14, V3 보드)
 *   자세한 규칙은 FlashRom.h.
 */
#define __FLASHROM_H__
#include "FlashRom.h"
#undef  __FLASHROM_H__

#include "stm32g4xx_hal.h"
#include <string.h>

#define FLASH_BANK2_BASE	0x08040000UL

static u8 s_page[4096] __attribute__((aligned(8)));	/* 페이지 버퍼 (최대 4 KB) */


static u32 fr_page_size(void)
{
	return (FLASH->OPTR & FLASH_OPTR_DBANK) ? 2048UL : 4096UL;
}

static u8 fr_page_erase(u32 pa, u32 ps)
{
	FLASH_EraseInitTypeDef e = {0};
	uint32_t err = 0;

	e.TypeErase = FLASH_TYPEERASE_PAGES;
	e.NbPages   = 1;
	if (ps == 2048UL) {
		if (pa >= FLASH_BANK2_BASE) { e.Banks = FLASH_BANK_2; e.Page = (pa - FLASH_BANK2_BASE) / 2048UL; }
		else                        { e.Banks = FLASH_BANK_1; e.Page = (pa - FLASH_BASE) / 2048UL; }
	} else {
		e.Banks = FLASH_BANK_1;
		e.Page  = (pa - FLASH_BASE) / 4096UL;
	}
	return (HAL_FLASHEx_Erase(&e, &err) == HAL_OK && err == 0xFFFFFFFFUL) ? 1 : 0;
}

/* 지운 페이지에 버퍼를 8 byte 단위로 기록. 전부 0xFF 인 double-word 는 건너뛴다 */
static u8 fr_page_program(u32 pa, u32 ps)
{
	for (u32 o = 0; o < ps; o += 8) {
		uint64_t dw;
		memcpy(&dw, &s_page[o], 8);
		if (dw == 0xFFFFFFFFFFFFFFFFULL) continue;
		if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, pa + o, dw) != HAL_OK) return 0;
	}
	return 1;
}


void FLASHROM_INIT(void)
{
	/* 할 일 없음 — 구 EEPROM_INIT() 자리 */
}

u8 FLASHROM_READ(u16 add)
{
	if ((u32)add >= FLASHROM_SIZE) return 0xFF;
	return *(volatile const u8 *)(FLASHROM_BASE + add);
}

void FLASHROM_READ_BUF(u16 add, u8 *p, u16 n)
{
	for (u16 i = 0; i < n; i++) p[i] = FLASHROM_READ((u16)(add + i));
}

u8 FLASHROM_WRITE_BUF(u16 add, const u8 *p, u16 n)
{
	u32 ps = fr_page_size();
	u32 a  = add;
	u8  ok = 1;

	if (n == 0) return 1;
	if (a + n > FLASHROM_SIZE) return 0;

	HAL_FLASH_Unlock();
	__HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS);

	while (n && ok) {
		u32 poff = a & ~(ps - 1UL);				/* 페이지 시작 (FlashRom 기준 offset) */
		u32 in   = a - poff;
		u32 k    = ps - in;
		u32 pa   = FLASHROM_BASE + poff;
		if (k > n) k = n;

		if (memcmp((const void *)(FLASHROM_BASE + a), p, k) != 0) {
			memcpy(s_page, (const void *)pa, ps);
			memcpy(&s_page[in], p, k);
			if (!fr_page_erase(pa, ps) || !fr_page_program(pa, ps)) ok = 0;
		}
		a += k; p += k; n = (u16)(n - k);
	}

	HAL_FLASH_Lock();

	/* 되읽기 검증이 지우기 전 캐시 줄을 보지 않도록 데이터 캐시를 비운다 */
	__HAL_FLASH_DATA_CACHE_DISABLE();
	__HAL_FLASH_DATA_CACHE_RESET();
	__HAL_FLASH_DATA_CACHE_ENABLE();
	return ok;
}
