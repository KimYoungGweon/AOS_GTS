#define	__UART_PC_H__
#include	"UART_PC.h"
#undef	__UART_PC_H__

#include "string.h"
#include "command.h"
#include "main.h"

#include "MyCTL.h"
#include "MyGPIOSet.h"



u8 SOut[4000+10];

void RxMessage_CTL_PC(void){
u16 add=0;

	MData.FLAG.HOST_Received=false;
	DO_YELLOW_TOGGLE;

	switch(RxQue1.cmd)
	{

		case CMD_PUMP_VALVE_SET:

			for(u8 i=0;i<3;i++) MData.SET.Pump[i] = RxQue1.data[add++];
			//for(u8 i=0;i<3;i++) MData.SET.Valve[i] = RxQue1.data[add++];

			TxMessage_CTL_PC(CMD_PUMP_VALVE_QUERY);
			Buzzer_On(50);
			break;
		case CMD_SENSOR_PUMP_VALVE_QUERY:
			TxMessage_CTL_PC(CMD_SENSOR_PUMP_VALVE_QUERY);
			break;


	}
}


void TxMessage_CTL_PC(u8 cmd){
u16 add=0;
u8 SOut[64];
u8 inB[2];

	switch(cmd)
	{
		case CMD_PUMP_VALVE_QUERY:
			for(u8 i=0;i<3;i++) SOut[add++] = MData.SET.Pump[i];
			//for(u8 i=0;i<3;i++) SOut[add++] = MData.SET.Valve[i];
			break;
		case CMD_SENSOR_PUMP_VALVE_QUERY:
			for(u8 i=0;i<3;i++) SOut[add++] = MData.SET.Pump[i];
			//for(u8 i=0;i<3;i++) SOut[add++] = MData.SET.Valve[i];
			for(u8 i=0;i<2;i++)
			{
				memcpy(&inB, &MData.SGP30[i].CO2, 2);
				for(u8 j=0;j<2;j++) SOut[add++] =  inB[j];

				memcpy(&inB, &MData.SGP30[i].TVOC, 2);
				for(u8 j=0;j<2;j++) SOut[add++] =  inB[j];
			}
			break;
	}

	TxMSG_PC(cmd,add, SOut);
}

//***************** Basic Functions *********************//
void Buf_Init_PC(void)
{

	RxQue1.Head =RxQue1.Tail = 0;
	RxQue1.status = eCMD_STX;
	//RxQue1.count=0;
	//RxQue1.size = 0;
	//RxQue1.chksum = 0;
	//RxQue1.cmd = 0;
}




u8 Rx_GetData_PC(u8 *ch)
{
	if(RxQue1.Tail!=RxQue1.Head)
	{
		*ch = RxQue1.Buf[RxQue1.Tail++];
		RxQue1.Tail %= CMD_QUEUE_SIZE;
		return 1;
	}
	return 0;
}



char Rx_MSG_CTL_PC(void){
u8 d;

	while(1)
	{

		if(Rx_GetData_PC(&d) == 0)	break;
		switch(RxQue1.status)
		{
			case eCMD_STX:
				if(d==0x02) RxQue1.status = eCMD_CMD;
				RxQue1.chksum = 0;
				break;

			case eCMD_CMD:
				RxQue1.status = eCMD_SIZE;
				RxQue1.cmd = d;
				RxQue1.chksum += d;
				break;

			case eCMD_SIZE:
				RxQue1.status = eCMD_DATA;
				RxQue1.size = d;
				RxQue1.chksum += d;
				RxQue1.count=0;
				if(RxQue1.size==0) RxQue1.status = eCMD_CS;
				break;

			case eCMD_DATA:
				RxQue1.data[RxQue1.count++]=d;
				RxQue1.chksum += d;
				if(RxQue1.count>=RxQue1.size) RxQue1.status = eCMD_CS;
				break;

			case eCMD_CS:
				RxQue1.status = eCMD_STX;
				if(d == 255-RxQue1.chksum){
					return 1;
				}
				break;
		}
	}

	return 0;
}






void TxMSG_PC(u8 cmd, u8 size, u8 *data){
u8 SOut[64];
u8 add=0;
u8 chksum=0;

	SOut[add++] = 0x02;
	SOut[add++] = cmd;
	SOut[add++] = size;
	for(u8 i=0;i<size;i++) SOut[add++] = data[i];

	for(u8 i=1; i<add ; i++) chksum += SOut[i];

	SOut[add++] = 255-chksum;


	UART_Data_Send(add, SOut);

}




