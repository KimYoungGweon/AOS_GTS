#define __MYCTL_H__
	#include "MyCTL.h"
#undef __MYCTL_H__

#include "main.h"
#include "UART_PC.h"
#include "MyGPIOSet.h"
#include "command.h"
#include "Util.h"


void TIM2_Int_1msec()
{
	MData.TM.LED++;
	MData.TM.uart1++;
	MData.TM.sensor++;
	MData.TM.send++;
	MData.TM.btn1++;
	MData.TM.btn2++;
	if(Rx_MSG_CTL_PC())
	{
		MData.FLAG.HOST_Received=true;
		//RxMessage_CTL_PC();
	}
}

void TIM3_Int_10msec()
{
}



void System_Init()
{

	MData.VER=2;//2026.01.09 PCB C Version

	Buzzer_On(50);
}

void Buzzer_On(u16 wTime)
{

	DO_BUZZER(true);
		delay_ms(wTime);
	DO_BUZZER(false);
}

void Main_CTL()
{

	if(MData.TM.sensor>=250)
	{
		MData.TM.sensor=0;
		GasSensor_Read();
	}

	if(MData.TM.LED>=500)
	{
		MData.TM.LED=0;
		MData.FLAG.LED=true;
		DO_RED_TOGGLE;
	}

	Pump_Value_Control();

	if(MData.TM.send>=5000)
	{
		MData.TM.send=0;
		TxMessage_CTL_PC(CMD_SENSOR_PUMP_VALVE_QUERY);
	}



	if(MData.FLAG.HOST_Received)
	{
		RxMessage_CTL_PC();
	}
	else
	{
		if(RxQue1.status != eCMD_STX && MData.TM.uart1>=50) Buf_Init_PC();
	}

	if(MData.VER==2)
	{
		if(MData.TM.btn1>=500)
		{
			if(DI_BTN_01==0)
			{
				MData.TM.btn1=0;
				MData.SET.Pump[0]++;
				MData.SET.Pump[0] %=2;
			} else MData.TM.btn1=400;
		}
		if(MData.TM.btn2>=500)
		{
			if(DI_BTN_02==0)
			{
				MData.TM.btn2=0;
				MData.SET.Pump[1]++;
				MData.SET.Pump[1] %=2;
			} else MData.TM.btn2=400;
		}
	}
	//debug_ctl();
}


void Pump_Value_Control()
{
	if(MData.SET.Pump[0] !=  MData.OSET.Pump[0]) DO_FET0_12V(MData.SET.Pump[0]);
	if(MData.SET.Pump[1] !=  MData.OSET.Pump[1]) DO_FET1_12V(MData.SET.Pump[1]);
	if(MData.SET.Pump[2] !=  MData.OSET.Pump[2]) DO_FET2_12V(MData.SET.Pump[2]);

	//if(MData.SET.Valve[0] !=  MData.OSET.Valve[0]) DO_FET0_5V(MData.SET.Valve[0]);
	//if(MData.SET.Valve[1] !=  MData.OSET.Valve[1]) DO_FET1_5V(MData.SET.Valve[1]);
	//if(MData.SET.Valve[2] !=  MData.OSET.Valve[2]) DO_FET2_5V(MData.SET.Valve[2]);

	MData.OSET = MData.SET;
}

#define MaxNo	5

u8 adc_count;
u16 adc_value0[MaxNo];
u16 adc_value1[MaxNo];

void GasSensor_Read()
{
u8 cnt = adc_count;
	adc_value0[cnt] = Read_ADC_Channel(0);
	adc_value1[cnt] = Read_ADC_Channel(1);

	adc_count++;
	adc_count %= MaxNo;

u32 sum0 = 0;
u32 sum1 = 0;

	for(u8 i=0 ; i < MaxNo ; i++)
	{
		sum0 += adc_value0[i];
		sum1 += adc_value1[i];
	}

	MData.SGP30[0].fTVOC = (float)((u16)(sum0/MaxNo)*3.3f/4095);
	MData.SGP30[1].fTVOC = (float)((u16)(sum1/MaxNo)*3.3f/4095);

	MData.SGP30[0].TVOC = Convert_to_TVOC_from_adc((u16)(sum0/MaxNo));
	MData.SGP30[1].TVOC = Convert_to_TVOC_from_adc((u16)(sum1/MaxNo));


}

u16 Convert_to_TVOC_from_adc(u16 value){
u16 ret;

	ret =  value;

	return ret;
}
