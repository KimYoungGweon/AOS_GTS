#define __MYCTL_H__
	#include "MyCTL.h"
#undef __MYCTL_H__

#include "main.h"
#include "UART_PC.h"
#include "MyGPIOSet.h"
#include "CAL_CTL.h"
#include "EEPROM.h"
#include "LTC2602.h"
#include "command.h"
#include "Util.h"
#include "ScanCTL.h"
#include "Shallow.h"
#include "LF_GEN.h"
#include "hmap.h"
#include "MCP3202.h"

/* 2026-10-17 V2 보드: AD7739 · LTC2602B · MCP4161(FAN) · AD9850 · Jog · 버튼 · LCD 삭제.
 *   ADC 는 MCP3202 1개(SPI1): CH0 Ion Current(+), CH1 HV_VS.                       */

void TIM2_Int_1msec()
{
	MData.TM.LED++;
	MData.TM.adc++;
	MData.TM.DISP++;
	MData.TM.adc_int_avg++;
	MData.TM.cur++;
	MData.TM.dma_count++;
	MData.TM.set++;
	MData.D_SCAN.tm++;
	MData.TM.msec++;
	MData.SHA_Line.procTime_msec++;


	MData.TM.delay_cnt++;
	MData.TM.wait_delay_cnt++;
	MData.TM.net_led++;
	if(MData.TM.net_age < 60000) MData.TM.net_age++;

	if(MData.TM.msec>=1000)
	{
		MData.TM.msec=0;
		MData.CLOCK.Sec++;
		if(MData.CLOCK.Sec>=60)
		{
			MData.CLOCK.Sec=0;
			MData.CLOCK.Min++;
			if(MData.CLOCK.Min>=60)
			{
				MData.CLOCK.Min=0;
				MData.CLOCK.Hour++;
				if(MData.CLOCK.Hour>=24)
				{
					MData.CLOCK.Hour=0;
				}
			}
		}
	}


	if(MData.START_CTL.IsStartFlag)
	{
		MData.START_CTL.tm++;
		if(MData.START_CTL.tm >2) MData.START_CTL.IsStartFlag=false;
	} else MData.START_CTL.tm=0;
	/* V2: START 신호 출력(PB0) 없음 */

	if(MData.Buzzer.IsOn)
	{
		MData.Buzzer.tm++;
		if(MData.Buzzer.tm >= MData.Buzzer.OnTime) Buzzer_Off();
	}
}

void TIM3_Int_10msec()
{
	MData.TM.uart_err_check += 10;

	PC_Port_Tick10ms();		/* 2026-10-17 USART1 + USART2 프레임 파싱 */
}

void System_Init()
{

	MData.SN=3;//0=KBSI, 1=FTLAB V1.6.0//2-> V1.7.0, 3

	/*
	CV : 1.SN = 2 와 SN = 3 동일한 값으로 해도 거의 동일함.
	*/


	DO_BIAS(true);

	Buzzer_On(200);

	EEPROM_INIT();
	LTC2602_INIT();

	Hmap_Cfg_Init();    // 측정 격자 설정 — EEPROM 에서 복원, 없으면 default




	/* 2026-09-27: 보정 테이블 — SN 별 기본값을 채운 뒤 EEPROM(v2) 이 유효하면 그것을 쓴다.
	 * 예전에는 부팅마다 기본값을 EEPROM 에 덮어써서 저장한 보정이 사라졌다. */
	CAL_Init_All();






	//MinMax Set
	MData.SET.CV = 0.0f;
	MData.SET.RF_HV = 50.0f;
	MData.SET.Frq = 500;
	MData.SET.Duty = 50.0;
	MData.SET.RF_MOD_frq = 4000;
	MData.SET.LF_MOD.amp=2;
	MData.SET.LF_MOD.frq=200;
	MData.SET.LF_MOD.type=5;
	MData.SET.LF_MOD.no=100;




	//MData.SET.MinV[0] = 50.0f; 	MData.SET.MaxV[0] = 550.0f;//V
	MData.SET.MinV[0] = 30.0f; 	MData.SET.MaxV[0] = 560.0f;//HV for cal.

	MData.SET.MinV[1] = 200.0f; MData.SET.MaxV[1] = 800.0f;//kHz
	MData.SET.MinV[2] = 20.0f; 	MData.SET.MaxV[2] = 80.0f;//duty

	MData.SET.MinV[3] = -5.0f; 	MData.SET.MaxV[3] = 5.0f;//CV	//기초연

	MData.SET.MinV[4] = 0; 		MData.SET.MaxV[4] = 24.0f;//FAN 사용하지 않음.
	MData.SET.MinV[5] = 1000.0f;MData.SET.MaxV[5] = 30000.0f;//HF MOD Frq(1MHz  ~ 30MHz)
	MData.SET.MinV[6] = 30.0f; 	MData.SET.MaxV[6] = 500.0f;//LF Frq
	MData.SET.MinV[7] = 0.0f; 	MData.SET.MaxV[7] = 5.0f;//LF Amp


	CV_Control(MData.SET.CV);
	HV_SET_Control(MData.SET.RF_HV);
	Wave_Frq_and_Duty_Init( );

	MData.SET.RF_MOD_frq = 4000000;
	MData.SET.LF_MOD.OnOff = false;//false;

	MData.SET.LF_MOD.type=6;
	MData.SET.LF_MOD.no=100;
	MData.SET.LF_MOD.amp=2.5;//Voltage
	MData.SET.LF_MOD.frq=200;//HZ


	//KBSI Setting
	//MData.SN=0;//KBSI
	//MData.MODULATED_MODE = 2; //2-> KBSI

	//FTLAB Setting

	MData.MODULATED_MODE = 0;

	//modulation RF
	switch(MData.MODULATED_MODE)
	{
		case 0://LF Mode
			LF_Modulator_Set(MData.SET.LF_MOD.type);
			break;
		case 1://HF Mode — V2 는 AD9850 미탑재
			break;
		case 2: //NONE  기초연모드
			break;

	}


	MData.SET.ch = 0;//HV

	//CAL_FRQ_Save(MData.BUS_CLOCK_CAL);
	MData.BUS_CLOCK_CAL = CAL_FRQ_Read();

	MData.BUS_CLOCK_CAL=480000;

	//MData.ION_SELECT=0;
	///ION_SELECTION(MData.ION_SELECT);
	//BIAS_SELECTION(0);


	MData.SET.Current_Type= 3;//구 PCSW 호환 (3 = ± 모두 전송). V2 는 + 만 있어 - 채널(Curr2)은 0 으로 나간다

	//Shallow_Function_Data_Read();//사용하지 않음.

	MCP3202_Init();			/* V2: MCP3202 1개, SPI1 (CH0 Ion / CH1 HV_VS) */
	MData.IsADC_MCP3202=true;

	delay_ms(500);
	DO_BIAS(false);//off
}

void Buzzer_On(u16 onTime)
{
	DO_BUZZER(true);
	MData.Buzzer.IsOn = true;
	MData.Buzzer.OnTime = onTime;
	MData.Buzzer.tm = 0;
}

void Buzzer_Off()
{
	DO_BUZZER(false);
	MData.Buzzer.IsOn = false;
	MData.Buzzer.tm = 0;
}


// 2026-10-17 ESP32 브리지의 서버 연결 상태 → YELLOW LED(PB8)
//   CMD_NET_STATUS(0x92) 1 = 0.5초 점멸, 0 = Off. 5초간 명령이 없으면(ESP32 무응답) Off.
void Net_LED_Control()
{
	if(MData.TM.net_age >= 5000 || MData.NetStatus == 0)
	{
		DO_YELLOW(false);
		MData.TM.net_led = 0;
		return;
	}
	if(MData.TM.net_led >= 500)
	{
		MData.TM.net_led = 0;
		HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_8);
	}
}

void Main_CTL()
{
	if(MData.TM.LED>=200)
	{
		MData.TM.LED=0;
		MData.FLAG.LED=true;
	}

	Net_LED_Control();

	ADC_Read_and_Disp();

	SET_Control();

	if(MData.FLAG.HOST_Received)
	{
		PC_Port_Process();		/* 2026-10-17 두 포트의 대기 프레임 처리 — 응답은 들어온 포트로 */
	}

	if(MData.FLAG.SCAN_START)
	{
		MData.FLAG.SCAN_START=false;//Reset
		switch(MData.ScanType)
		{
			case 0:	FAIMs_SCAN_CTL();	break;
			case 1://Digital Mode 지금은 사용하지 않음
				FAIMs_D_SCAN_CTL();	break;
			case 2://Fast Mode
				FAIMs_SCAN_CTL_FullRange_Mode(); break;
		}
	}
	else if(MData.FLAG.HMAP_SCAN_START)
	{
	    MData.FLAG.HMAP_SCAN_START=false;
	    Hmap_Scan_Run();                  // heatmap sweep
	}
	else if(MData.SHA_Single.IsStart) Find_Shallow_Sinlge_Point();
	else if(MData.SHA_Line.IsStart) Shallow_Find_Line_Control();
	else if(MData.FLAG.HMAP_POINT_START) Hmap_Point_Run();
	// 측정 순회 — 한 번에 heatmap 1장만 하고 복귀한다.
	// 8시간을 한 함수에서 돌면 그동안 ABORT/STATUS 명령이 처리되지 않는다.
	else if(g_hmap_run.state == HMAP_RUN_RUNNING) Hmap_Run_Step();
	else
	{
		// 2026-10-24: 100 ms 마다 전류 측정 → 0x03(호환, HV_Vs 포함) + 10점 모이면 0x05 CUR_BATCH.
		//   (구: 25 ms 마다 0x03 만. 브리지는 마지막 값 1점만 1초마다 서버로 올렸다)
		if(MData.TM.cur >= CUR_BATCH_PERIOD_MS)
		{
			MData.TM.cur = 0;
			Ion_Current_Read();
			if(MData.CurCnt < CUR_BATCH_N) MData.CurBuf[MData.CurCnt++] = MData.adcAvg_P;
			if(MData.IsAutoCurrentSend) TxMessage_CTL_PC(CMD_STATUS_QUERY);
			if(MData.CurCnt >= CUR_BATCH_N)
			{
				MData.CurTick = HAL_GetTick();
				if(MData.IsAutoCurrentSend) TxMessage_CTL_PC(CMD_CUR_BATCH);
				MData.CurCnt = 0;
			}
		}
	}


	//간혹 uart error 현상발생시 Check 후에 Update 한다.
	if(MData.TM.uart_err_check >= 2000)
	{
		MData.TM.uart_err_check=0;
	}
	//debug_ctl();

}

void SET_Control()
{
	MData.TM.set=0;
	if(MData.SET.CV != MData.OSET.CV)
	{
		CV_Control(MData.SET.CV);
	}

	if(MData.SET.RF_HV != MData.OSET.RF_HV)
	{
		HV_SET_Control(MData.SET.RF_HV);
	}

	if(MData.SET.Frq != MData.OSET.Frq || MData.SET.Duty != MData.OSET.Duty)
	{
		Wave_Frq_and_Duty_Update(MData.SET.Frq, MData.SET.Duty);
	}

	switch(MData.MODULATED_MODE)
	{
		case 0:
			if(MData.SET.LF_MOD.OnOff != MData.OSET.LF_MOD.OnOff || MData.SET.LF_MOD.frq != MData.OSET.LF_MOD.frq || MData.SET.LF_MOD.type != MData.OSET.LF_MOD.type)
			{
				LF_Modulator_Set(MData.SET.LF_MOD.type);
			}
			else if(MData.SET.LF_MOD.amp != MData.OSET.LF_MOD.amp )
			{
				LF_Modulator_Voltage_Set();
			}
			break;
		case 1:		/* HF Mode — V2 는 AD9850 미탑재, 값만 보관 */
			break;
		case 2:
			break;
	}

	MData.OSET = MData.SET;
}


/* HV 모니터 — 30 ms 마다 MCP3202 CH1(HV_VS) 16회 평균 → 보정 테이블(CAL_T_HV_VS) 로 [V]
 *   (V1: AD7739 ch0 16-bit, FAN_VS/ION_Bias_VS 도 읽었음 → V2 에서 삭제) */
void ADC_Read_and_Disp()
{
	if(MData.TM.adc >= 30)
	{
		MData.TM.adc=0;
		MData.SENSE.HV_Vs_adc = MCP3202_Read_Avg(MCP_CH_HV_VS, 8);
		MData.SENSE.HV_Vs = Find_Cal_Result_for_ADC_VS_HV(MData.SENSE.HV_Vs_adc);
	}

	if(MData.TM.DISP >= 200)
	{
		MData.TM.DISP=0;
		MData.OSENSE = MData.SENSE;
	}
}

void Parameter_Set_Control(float hv, float frq, float duty, float cv){
u16 value;

	value=Find_Cal_Result_for_DAC_CV(hv);
	LTC2602_COMMAND(0, value);

	value=Find_Cal_Result_for_DAC_HV(cv);
	LTC2602_COMMAND(1, (u16)value);

	Wave_Frq_and_Duty_Update(frq, duty);
	MData.START_CTL.IsStartFlag=true;
}



#define HV_Step 30.0

void HV_SET_Control(float volt){
float tVolt;

	/* 2026-09-27 램프 수정
	 *  - 예전: tVolt += (i+1)*HV_Step → 30, 90, 180 V … 로 누적되어 목표를 넘어갔다 (고압 안전)
	 *  - 예전: 비교를 MData.SET.RF_HV 로 해서, 인자 volt 가 다른 호출(Scan·Hmap)에서 램프가 틀렸다
	 *  → 현재 출력(OSET)에서 volt 까지 HV_Step 씩, 목표를 넘지 않게 올린다. 내릴 때는 바로. */
	tVolt = MData.OSET.RF_HV;
	if (volt > tVolt + HV_Step)
	{
		for (tVolt += HV_Step; tVolt < volt; tVolt += HV_Step)
		{
			HV_Volt_Set(tVolt);
			delay_ms(100);
		}
	}
	HV_Volt_Set(volt);


	MData.START_CTL.IsStartFlag=true;
}

void HV_Volt_Set(float volt)
{
	MData.OSET.RF_HV = volt;
	MData.SET.HV_DAC =Find_Cal_Result_for_DAC_HV(volt);
	if(MData.SET.HV_DAC>=65535) MData.SET.HV_DAC = 65535;
	LTC2602_COMMAND(1, MData.SET.HV_DAC);
}

void CV_Control(float volt){

	MData.OSET.CV = volt;
	MData.SET.CV = volt;
	MData.SET.CV_DAC = Find_Cal_Result_for_DAC_CV(volt);
	if(MData.SET.CV_DAC>=65535) MData.SET.CV_DAC = 65535;
	LTC2602_COMMAND(0, MData.SET.CV_DAC);

	MData.START_CTL.IsStartFlag=true;
}
