/*
 * MCP3202.c  — SPI1 하드웨어 구동 (2026-10-17, V2 보드)
 *
 *  구 코드(2개 ADC, GPIO bit-bang) 를 1개 ADC + SPI1 로 다시 썼다.
 *  프레임 (MCP3202 datasheet 6.1, 8-bit SPI 3 byte):
 *     TX : 0x01            | (SGL=1, ODD/SIGN=ch, MSBF=1)<<5 = 0xA0|ch<<6 | 0x00
 *     RX : --              | xxxx 0 B11 B10 B9                            | B8..B0
 *     result = ((rx[1] & 0x0F) << 8) | rx[2]
 *  SPI mode 0 (CPOL 0 / CPHA 1edge), CS 는 GPIO 로 직접 제어.
 */
#define __MCP3202_H__
#include "MCP3202.h"
#undef  __MCP3202_H__

#include "MyCTL.h"
#include "Util.h"

extern SPI_HandleTypeDef hspi1;

#define CS_LOW()   HAL_GPIO_WritePin(MCP_CS_PORT, MCP_CS_PIN, GPIO_PIN_RESET)
#define CS_HIGH()  HAL_GPIO_WritePin(MCP_CS_PORT, MCP_CS_PIN, GPIO_PIN_SET)


void MCP3202_Init(void)
{
    CS_HIGH();
    delay_us(10);
}


uint16_t MCP3202_Read(uint8_t ch)
{
    uint8_t tx[3];
    uint8_t rx[3] = {0, 0, 0};
    HAL_StatusTypeDef st;

    tx[0] = 0x01;                               /* start bit */
    tx[1] = (uint8_t)(0xA0 | ((ch & 1) << 6));  /* SGL/DIFF=1, ODD/SIGN=ch, MSBF=1 */
    tx[2] = 0x00;

    CS_LOW();
    st = HAL_SPI_TransmitReceive(&hspi1, tx, rx, 3, 2);   /* 3 byte @500 kHz ≈ 50 us. 2 ms 면 충분 */
    CS_HIGH();

    if (st != HAL_OK) return 0xFFFF;
    return (uint16_t)(((rx[1] & 0x0F) << 8) | rx[2]);
}


uint16_t MCP3202_Read_Avg(uint8_t ch, uint16_t n)
{
    uint32_t sum = 0;
    uint16_t cnt = 0;
    uint16_t v;

    if (n == 0) n = 1;
    for (uint16_t i = 0; i < n; i++) {
        v = MCP3202_Read(ch);
        if (v == 0xFFFF) break;                 /* SPI 오류(타임아웃)면 바로 포기 — 메인 루프를 잡지 않는다 */
        sum += v;
        cnt++;
    }
    return cnt ? (uint16_t)(sum / cnt) : 0;
}


uint16_t MCP3202_Read_Avg_ms(uint8_t ch, uint16_t delay_ms)
{
    uint32_t sum = 0;
    uint16_t cnt = 0;
    uint16_t v;

    MData.TM.delay_cnt = 0;
    for (;;) {
        v = MCP3202_Read(ch);
        if (v == 0xFFFF) break;                 /* SPI 오류면 포기 */
        sum += v; cnt++;
        delay_us(20);
        if (MData.TM.delay_cnt >= delay_ms) break;
    }
    return cnt ? (uint16_t)(sum / cnt) : 0;
}
