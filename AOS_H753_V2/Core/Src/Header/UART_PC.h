#ifndef __UART_PC__
#define __UART_PC__

#ifdef __UART_PC_H__
	#define EXT_UART_PC
#else
	#define EXT_UART_PC extern
#endif


#include "MyCTL.h"

/* =========================================================
 * PC 프로토콜 포트  (2026-10-17 V2 보드)
 *   port 0 = USART1 (PA9/PA10)  ← 보드 내장 ESP32 브리지 (UDP ↔ UART)
 *   port 1 = USART2 (PA2/PA3)   ← J_PC 커넥터, PC 직결 (구 코드 그대로)
 *
 *   두 포트가 같은 파서(RxMessage_CTL_PC)를 쓴다. 프레임이 들어온 포트가
 *   "활성 포트" 가 되고, 응답과 그 뒤의 자발 송신(0x03 상태, 0x86 heatmap …)
 *   은 전부 활성 포트로 나간다. ESP32 가 1초마다 보내는 CMD_NET_STATUS 는
 *   활성 포트를 바꾸지 않는다 (PC 직결로 제어 중일 때 데이터가 ESP32 로 새지 않게).
 * ========================================================= */
#define PC_PORT_NUM		2
#define PC_PORT_ESP		0
#define PC_PORT_PC		1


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
	u8	port;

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



EXT_UART_PC __UART_QUEUE RxQue[PC_PORT_NUM];
EXT_UART_PC u8 g_pc_port;			/* 활성 포트 — TxMSG_PC / UART_Data_Send 가 여기로 보낸다 */

/* 지금 처리 중인(또는 마지막으로 처리한) 프레임 — 구 코드 호환 */
#define RxQue1	(RxQue[g_pc_port])


EXT_UART_PC void PC_Port_Init(void);						/* 큐 초기화 + 두 포트 수신 인터럽트 시작 */
EXT_UART_PC void PC_Port_RxByte(u8 port, u8 d);				/* 수신 인터럽트에서 호출 */
EXT_UART_PC void PC_Port_Tick10ms(void);					/* TIM3 10 ms 에서 호출 — 파싱, ready 갱신 */
EXT_UART_PC void PC_Port_Process(void);						/* 메인 루프 — ready 프레임 처리 */
EXT_UART_PC u8   PC_Port_Peek_Abort(void);					/* 대기 중인 프레임이 abort 명령이면 1 (소비하지 않음) */
EXT_UART_PC u8   PC_Port_Pending(void);						/* 처리 안 된 프레임이 있으면 1 */

EXT_UART_PC void Buf_Init_PC(u8 port);
EXT_UART_PC u8 Rx_GetData_PC(u8 port, u8 *ch);
EXT_UART_PC char Rx_MSG_CTL_PC(u8 port);

EXT_UART_PC void RxMessage_CTL_PC(void);
EXT_UART_PC void TxMessage_CTL_PC(u8 cmd);


EXT_UART_PC void TxMSG_PC(u8 cmd, u16 size);

#endif
