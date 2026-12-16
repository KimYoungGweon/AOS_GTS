#ifndef __UART_PC__
#define __UART_PC__

#ifdef __UART_PC_H__
	#define EXT_UART_PC
#else
	#define EXT_UART_PC extern
#endif


#include "MyCTL.h"

/* =========================================================
 * PC 프로토콜 포트
 *   2026-10-17 V2: USART1(ESP32) + USART2(J_PC) 2 포트, 활성 포트 전환
 *   2026-12-14 V3: 보드에 J_PC 가 없다 → USART1 (PA9/PA10, 내장 ESP32-S3 브리지) 단일 포트.
 *                  RxQue[2] · g_pc_port · 활성 포트 전환을 없앴다. 파서·프레임 규격은 그대로.
 * ========================================================= */


typedef enum
{
	eCMD_STX=0,
	eCMD_CMD,
	eCMD_SIZE1,
	eCMD_SIZE2,
	eCMD_DATA,
	eCMD_CS
} CMD_RX_STATE;


typedef struct
{
	u8	Buf[CMD_QUEUE_SIZE];		/* 수신 인터럽트 링버퍼 */
	volatile u16	Head,Tail;

	u8	status;
	u16	count;
	u16	size;
	u8	chksum;
	u8	data[CMD_QUEUE_SIZE];		/* 완성된 프레임 payload */
	u8	cmd;

	volatile u8	ready;				/* 1 = 프레임 완성, 메인 루프가 처리할 때까지 다음 프레임을 파싱하지 않는다 */
	volatile u16 tm;				/* 마지막 수신 이후 경과 [ms] — 100 ms 넘으면 파서 리셋 */
	u8	rx_byte;					/* HAL_UART_Receive_IT 용 */

}__UART_QUEUE;



EXT_UART_PC __UART_QUEUE RxQue1;	/* USART1 수신 큐 (구 코드의 RxQue1 이름 그대로) */


EXT_UART_PC void PC_Port_Init(void);						/* 큐 초기화 + USART1 수신 인터럽트 시작 */
EXT_UART_PC void PC_Port_RxByte(u8 d);						/* 수신 인터럽트에서 호출 */
EXT_UART_PC void PC_Port_Tick10ms(void);					/* TIM3 10 ms 에서 호출 — 파싱, ready 갱신 */
EXT_UART_PC void PC_Port_Process(void);						/* 메인 루프 — ready 프레임 처리 */
EXT_UART_PC u8   PC_Port_Peek_Abort(void);					/* 대기 중인 프레임이 abort 명령이면 1 (소비하지 않음) */
EXT_UART_PC u8   PC_Port_Pending(void);						/* 처리 안 된 프레임이 있으면 1 */

EXT_UART_PC void Buf_Init_PC(void);
EXT_UART_PC u8 Rx_GetData_PC(u8 *ch);
EXT_UART_PC char Rx_MSG_CTL_PC(void);

EXT_UART_PC void RxMessage_CTL_PC(void);
EXT_UART_PC void TxMessage_CTL_PC(u8 cmd);


EXT_UART_PC void TxMSG_PC(u8 cmd, u16 size);

#endif
