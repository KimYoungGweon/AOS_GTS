#ifndef __MYCTL__
#define __MYCTL__

#ifdef __MYCTL_H__
#define EXT_MYCTL
#else
#define EXT_MYCTL extern
#endif

#define CMD_QUEUE_SIZE  255

#include "mType.h"





typedef struct
{
	u16	Main;
	u16	RS232_SendCount;


	u16	msec;
	u16	LED;


	u16	uart1;

	u16	set;


	u16	sensor;

	u16	send;
	u16 btn1;
	u16 btn2;
}__tm;



typedef struct
{
	u16 On_sec;
	u16 Off_sec;
	u32 Total_proc_sec;
}__CLOCK;




typedef struct
{
	u8 HOST_Received;
	u8 REC_OK;
   	u16 LED;

}__FLAG;





typedef struct
{
   	u8 FLAG;
   	float pTime;
}__debug;









typedef struct
{

	u8	Pump[3];
	u8	Valve[3];

}__set;


typedef struct
{
	u16		CO2;
	u16		TVOC;
	float		fTVOC;

}__sensor;


typedef struct
{
	__tm 		TM;
	__CLOCK 	CLOCK;
	__FLAG		FLAG;


	__debug		debug;



   	__set		SET;
   	__set		OSET;

   	__sensor SGP30[2];


   		u8 VER;


}__mdata;





EXT_MYCTL __mdata MData;

EXT_MYCTL void System_Init();
EXT_MYCTL void Main_CTL();

EXT_MYCTL void TIM2_Int_1msec();
EXT_MYCTL void TIM3_Int_10msec();

EXT_MYCTL void GasSensor_Read();
EXT_MYCTL void Pump_Value_Control();
EXT_MYCTL void Buzzer_On(u16 wTime);

EXT_MYCTL u16 Convert_to_TVOC_from_adc(u16 value);

#endif







