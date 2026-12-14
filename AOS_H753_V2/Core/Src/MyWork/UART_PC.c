#define	__UART_PC_H__
#include	"UART_PC.h"
#undef	__UART_PC_H__

#include "string.h"
#include "command.h"
#include "main.h"

#include "MyCTL.h"
#include "MyGPIOSet.h"
#include "main.h"
#include "CAL_CTL.h"
#include "Shallow.h"
#include "LF_GEN.h"
#include "hmap.h"
#include "MCP3202.h"

u8 SOut[4000 + 10];
u8 CAL_Type = 0;



void RxMessage_CTL_PC(void) {
	u16 add = 0;
	u8 inB[4];

	MData.FLAG.HOST_Received = false;

	switch (RxQue1.cmd)
	{

		case CMD_HMAP_START:
			Buzzer_On(50);
			MData.HMAP.point_count=0;
			Hmap_OnReceive_Start(RxQue1.data);
			break;

		case CMD_HMAP_POINT_REQ:

			MData.HMAP.point_count++;
			Hmap_OnReceive_PointReq(RxQue1.data);

			break;

		case CMD_HMAP_ABORT:
			Hmap_OnReceive_Abort();
			break;

		// --- 측정 격자 설정 ---
		case CMD_HMAP_CFG_QUERY:
			TxMessage_CTL_PC(CMD_HMAP_CFG);
			break;

		case CMD_HMAP_CFG_SET:
			// 측정 중에는 격자를 바꾸지 않는다
			if (MData.HMAP.scan_running) { TxMessage_CTL_PC(CMD_HMAP_CFG); break; }
			{
				__hmap_cfg in_cfg;
				// 짧은 패킷이면 큐의 잔여 바이트를 읽게 되므로 크기부터 본다
				if (RxQue1.size >= (u16)sizeof(__hmap_cfg))
				{
					memcpy(&in_cfg, RxQue1.data, sizeof(__hmap_cfg));
					if (Hmap_Cfg_Validate(&in_cfg)) g_hmap_cfg = in_cfg;
				}
				// 거부해도 현재 값을 그대로 회신 → 호스트가 반영 여부를 확인한다
				TxMessage_CTL_PC(CMD_HMAP_CFG);
			}
			break;

		// --- 측정 순회 ---
		case CMD_HMAP_RUN_START:
			Hmap_Run_Start(RxQue1.data[0]);
			TxMessage_CTL_PC(CMD_HMAP_RUN_STATUS);   // 수락 여부는 status 로 판단
			break;

		case CMD_HMAP_RUN_CTRL:
			Hmap_Run_Ctrl(RxQue1.data[0]);
			TxMessage_CTL_PC(CMD_HMAP_RUN_STATUS);
			break;

		case CMD_HMAP_RUN_QUERY:
			TxMessage_CTL_PC(CMD_HMAP_RUN_STATUS);
			break;

		case CMD_HMAP_SAMPLE_SET:
			Hmap_Run_SetSample(RxQue1.data, RxQue1.size);
			TxMessage_CTL_PC(CMD_HMAP_RUN_STATUS);
			break;

		case CMD_HMAP_CFG_SAVE:
			if (!MData.HMAP.scan_running) {
				if (Hmap_Cfg_Save()) Buzzer_On(50);
			}
			TxMessage_CTL_PC(CMD_HMAP_CFG);   // 저장 후 실제 값 회신
			break;

		case CMD_HMAP_DONE:
			MData.HMAP.done_status=1;
			TxMessage_CTL_PC(CMD_HMAP_DONE);
			break;

			///////////////////////


		case CMD_NET_STATUS:	// 2026-10-17 ESP32 → 서버 연결 상태 (1초 주기, 응답·부저 없음)
			MData.NetStatus = RxQue1.data[add++];
			MData.TM.net_age = 0;
			break;

		case CMD_BIAS_ONOFF: {
			/* 0 = 릴레이 Off, 1 = On (기존)
			 * 2 = Ion Detection Bias 시퀀스 (2026-11-22, 웹 버튼):
			 *     HV 200 V → 300 ms → 릴레이 3 s → Off → 원래 HV 로 (Hmap_Bias_Reset, 약 4~5 s)
			 *     heatmap 측정 중에는 무시 (측정 엔진이 자체적으로 Bias 를 넣는다) */
			u8 op = RxQue1.data[add++];
			if (op == 2) {
				if (g_hmap_run.state != HMAP_RUN_RUNNING && !MData.HMAP.scan_running) {
					Buzzer_On(50);
					Hmap_Bias_Reset();
				}
				break;
			}
			MData.BIAS_OnOff = op ? 1 : 0;
			DO_BIAS(MData.BIAS_OnOff);
			Buzzer_On(50);
			break;
		}

		case CMD_AD7739_RESET:		// V2: AD7739 없음 — 호환용으로 받기만 한다
			Buzzer_On(50);
			break;

		case CMD_SCAN_FULL_MODE_START:
			MData.FLAG.SCAN_START=true;
			MData.ScanType = 0x02;//Full scan mode
			Buzzer_On(50);
			break;

		case CMD_SCAN_FULL_MODE_SET:

			Buzzer_On(50);

			MData.F_SCAN.type = RxQue1.data[add++];
			MData.F_SCAN.noX = RxQue1.data[add++];
			MData.F_SCAN.noY = RxQue1.data[add++];

			for(u8 i = 0 ; i < 2 ; i++) inB[i] = RxQue1.data[add++];
			memcpy(&MData.F_SCAN.w_delay,&inB,2);

			for(u8 i=0;i<MData.F_SCAN.noX;i++)
			{
				for(u8 j=0 ; j<4 ; j++) inB[j] = RxQue1.data[add++];
				memcpy(&MData.F_SCAN.xVal[i],&inB,4);
			}

			for(u8 i=0;i<MData.F_SCAN.noY;i++)
			{
				for(u8 j=0 ; j<4 ; j++) inB[j] = RxQue1.data[add++];
				memcpy(&MData.F_SCAN.yVal[i],&inB,4);
			}

			MData.F_SCAN.IsShallowMask = RxQue1.data[add++];
			MData.F_SCAN.ShallowType = RxQue1.data[add++];

			if(MData.F_SCAN.IsShallowMask)
			{
				for(u8 i=0 ; i<MData.F_SCAN.noY ; i++)
				{
					for(u8 j=0 ; j<MData.F_SCAN.noX ; j++)
					{
						for(u8 k=0 ; k<2 ; k++) inB[k] = RxQue1.data[add++];
						memcpy(&MData.F_SCAN.Shallow[i][j], &inB, 2);
					}
				}
			}

			TxMessage_CTL_PC(CMD_SCAN_FULL_MODE_SET_RETURN);
			break;

		case CMD_SCAN_FULL_MODE_RESULT:
			TxMessage_CTL_PC(CMD_SCAN_RESULT);
			break;


		case CMD_CURRENT_TYPE:
			MData.SET.Current_Type = RxQue1.data[add++];
			Buzzer_On(20);
			break;

		case CMD_SHALLOW_LINE_FIND:

			MData.SHA_Line.type = RxQue1.data[add++];//rising, smart

			for (u8 i = 0; i < 4; i++)
			inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Line.sVolt, &inB, 4);

			for (u8 i = 0; i < 4; i++)
			inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Line.fVolt, &inB, 4);

			for (u8 i = 0; i < 4; i++)
			inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Line.stepVolt, &inB, 4);

			for (u8 i = 0; i < 2; i++)
			inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Line.ref_Is, &inB, 4);

			for (u8 i = 0; i < 4; i++)
			inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Line.duty, &inB, 4);

			for (u8 i = 0; i < 2; i++)
			inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Line.wait_delay, &inB, 2);

			MData.SHA_Line.procTime_msec=0;
			MData.SHA_Line.no=0;//reset
			MData.SHA_Line.IsStart = true;

			Buzzer_On(20);
			break;

		case CMD_SHALLOW_SINGLE_POINT_FIND:

			MData.SHA_Single.type = RxQue1.data[add++];//rising, smart
			MData.SHA_Single.IsNegative = RxQue1.data[add++];//rising, smart

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Single.sVolt, &inB, 4);

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Single.fVolt, &inB, 4);

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Single.stepVolt, &inB, 4);

			for (u8 i = 0; i < 2; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Single.Ref_Is_adc, &inB, 2);

			for (u8 i = 0; i < 2; i++) inB[i] = RxQue1.data[add++];
			memcpy(&MData.SHA_Single.wait_delay, &inB, 2);

			MData.SHA_Single.IsStart = true;

			Buzzer_On(20);

			break;

		case CMD_ATUTO_STATUS_ONOFF:
			MData.IsAutoCurrentSend = RxQue1.data[add++];
			TxMessage_CTL_PC(CMD_RECEIVED_OK);
			Buzzer_On(20);
			break;

		case CMD_HF_MOD_SET:
			MData.SET.RF_MOD_OnOff = RxQue1.data[add++];

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.RF_MOD_frq, &inB, 4);

			/* V2: AD9850(HF 모듈레이터) 미탑재 — 값만 보관 */
			Buzzer_On(20);

			break;

		case CMD_LF_MOD_SET:
			{
			u8 lf_prev = MData.SET.LF_MOD.OnOff;	/* 2026-10-24: LF On/Off 가 바뀔 때만 부저 */
			MData.SET.LF_MOD.type = RxQue1.data[add++];
			MData.SET.LF_MOD.OnOff = RxQue1.data[add++];

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.LF_MOD.amp, &inB, 4);

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.LF_MOD.frq, &inB, 4);

			LF_Modulator_Set(MData.SET.LF_MOD.type);

			if (lf_prev != MData.SET.LF_MOD.OnOff) Buzzer_On(20);
			}
			break;

		case CMD_SET_QUERY:
			TxMessage_CTL_PC(CMD_SET_QUERY);
			break;

		case CMD_SCAN_RESULT:
			TxMessage_CTL_PC(CMD_SCAN_RESULT);
			break;

		case CMD_CV_STATUS:
			TxMessage_CTL_PC(CMD_CV_STATUS);
			break;

		case CMD_SET_CONTROL:
			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.RF_HV, &inB, 4);

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.Frq, &inB, 4);

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.Duty, &inB, 4);

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.CV, &inB, 4);

			//Buzzer_On(20);

			break;

		case CMD_SET_CONTROL_ALL:
			{
			u8 lf_prev = MData.SET.LF_MOD.OnOff;	/* 2026-10-24: LF On/Off 가 바뀔 때만 부저 */
			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.RF_HV, &inB, 4);

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.Frq, &inB, 4);

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.Duty, &inB, 4);

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.CV, &inB, 4);

			MData.SET.RF_MOD_OnOff = RxQue1.data[add++];
			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.RF_MOD_frq, &inB, 4);

			MData.SET.LF_MOD.type = RxQue1.data[add++];
			MData.SET.LF_MOD.OnOff = RxQue1.data[add++];

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.LF_MOD.amp, &inB, 4);

			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.LF_MOD.frq, &inB, 4);

			LF_Modulator_Set(MData.SET.LF_MOD.type);
			if (lf_prev != MData.SET.LF_MOD.OnOff) Buzzer_On(20);
			}
			break;

		case CMD_CV_TIME_SET:
			for (u8 i = 0; i < 2; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SendCountNo, &inB, 2);

			if (MData.SendCountNo == 0)
				TxMessage_CTL_PC(CMD_CV_STATUS);
			break;

		case CMD_CV_SET: //CV Value
			for (u8 i = 0; i < 4; i++) inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.CV, &inB, 4);
			Buzzer_On(20);

			//CV_Control(MData.SET.CV);
			if (MData.SendCountNo == 0) TxMessage_CTL_PC(CMD_CV_STATUS);
			break;

		case CMD_SET_Volt:
			for (u8 i = 0; i < 4; i++) inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.RF_HV, &inB, 4);
			HV_SET_Control(MData.SET.RF_HV);
			//LCD_Data_View(eLCD_HV);
			TxMessage_CTL_PC(CMD_RECEIVED_OK);
			break;

		case CMD_FREQUENCY_SET:
			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.Frq, &inB, 4);
			break;

		case CMD_DUTY_SET:
			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&MData.SET.Duty, &inB, 4);
			break;

		case CMD_D_SCAN_SET:
			MData.D_SCAN.No = RxQue1.data[add++];
			MData.D_SCAN.xNo = RxQue1.data[add++]; //단순저
			MData.D_SCAN.yNo = RxQue1.data[add++];
			for (u8 i = 0; i < MData.D_SCAN.No; i++) {
				for (u8 j = 0; j < 4; j++)
					inB[j] = RxQue1.data[add++];
				memcpy(&MData.D_SCAN.PARA[i].hv, &inB, 4);

				for (u8 j = 0; j < 4; j++)
					inB[j] = RxQue1.data[add++];
				memcpy(&MData.D_SCAN.PARA[i].frq, &inB, 4);

				for (u8 j = 0; j < 4; j++)
					inB[j] = RxQue1.data[add++];
				memcpy(&MData.D_SCAN.PARA[i].duty, &inB, 4);

				for (u8 j = 0; j < 4; j++)
					inB[j] = RxQue1.data[add++];
				memcpy(&MData.D_SCAN.PARA[i].cv, &inB, 4);

				for (u8 j = 0; j < 2; j++)
					inB[j] = RxQue1.data[add++];
				memcpy(&MData.D_SCAN.PARA[i].delay, &inB, 2);
			}
			Buzzer_On(200);
			break;

		case CMD_SCAN_SET:

			MData.SCAN.type = RxQue1.data[add++];
			MData.SCAN.IsShallowMask = RxQue1.data[add++];
			MData.SCAN.ShallowType = RxQue1.data[add++]; /////NEW 2026.02.06

			for (u8 i = 0; i < 2; i++)	inB[i] = RxQue1.data[add++];
			memcpy(&MData.SCAN.no, &inB, 2);

			for (u8 i = 0; i < 2; i++)	inB[i] = RxQue1.data[add++];
			memcpy(&MData.SCAN.w_delay, &inB, 2);

			for (u8 i = 0; i < 4; i++) inB[i] = RxQue1.data[add++];
			memcpy(&MData.SCAN.duty, &inB, 4);
			MData.SET.Duty = MData.SCAN.duty;

			for (u8 i = 0; i < 4; i++) inB[i] = RxQue1.data[add++];
			memcpy(&MData.SCAN.startX, &inB, 4);

			for (u8 i = 0; i < 4; i++) inB[i] = RxQue1.data[add++];
			memcpy(&MData.SCAN.stepX, &inB, 4);

			if(MData.SCAN.type == eFRQ_HV) Wave_Frq_and_Duty_Update(MData.SCAN.Start_Frq, MData.SCAN.duty);


			MData.SCAN.IsStart = true;
			TxMessage_CTL_PC(CMD_SCAN_SET_RETURN);
			Buzzer_On(200);
			break;

		case CMD_SCAN_START:

			MData.ScanType = RxQue1.data[add++];
			MData.D_SCAN.Mode = RxQue1.data[add++];

			if (MData.SCAN.IsShallowMask) {
				CSHALLOW.no = RxQue1.data[add++];
				for (u8 i = 0; i < CSHALLOW.no; i++)
				{
					for (u8 j = 0; j < 4; j++) inB[j] = RxQue1.data[add++];
					memcpy(&CSHALLOW.X[i], &inB, 4);
					for (u8 j = 0; j < 4; j++) inB[j] = RxQue1.data[add++];
					memcpy(&CSHALLOW.Y[i], &inB, 4);
				}
			}

			TxMessage_CTL_PC(CMD_SCAN_START_RETURN);
			break;
		case CMD_SCAN_START_OK:
			if (MData.ScanType == 0) MData.SCAN.IsStart = true;
			else Buzzer_On(50);

			MData.FLAG.SCAN_START = true;
			TxMessage_CTL_PC(CMD_SCAN_START_OK_RETURN);
			break;

		case CMD_SCAN_STOP:
			MData.SCAN.IsStart = false;
			TxMessage_CTL_PC(CMD_SCAN_STOP_RETURN);
			Buzzer_On(200);
			break;

		case CMD_FRQ_CAL_SET:
			FRQ_CAL_CTL(); //480kHz //Default Set
			break;

		case CMD_FRQ_CAL_SAVE:
			u32 Frq_Val;
			for (u8 i = 0; i < 4; i++)
				inB[i] = RxQue1.data[add++];
			memcpy(&Frq_Val, &inB, 4);
			CAL_FRQ_Save(Frq_Val);
			MData.BUS_CLOCK_CAL = CAL_FRQ_Read();
			break;

		case CMD_CAL_WRITE:
			/* 2026-09-27: u8 type, u8 No, No × 6 B.
			 * 예전에는 No 를 검사하지 않아 CAL_NO 를 넘기면 RAM 을 덮어썼고, type 5 는 무시했다.
			 * 이제 CAL_Table_Write() 가 검사 → EEPROM 기록·검증 → 성공했을 때만 RAM 을 바꾼다.
			 * 응답은 없다 (서버가 0xA1 로 되읽어 확인). No = 0 이면 F/W 기본값으로 되돌림. */
			CAL_Type = RxQue1.data[add++];
			if (RxQue1.size >= 2)
				CAL_Table_Write(CAL_Type, &RxQue1.data[add], (u16)(RxQue1.size - 1));
			break;
		case CMD_CAL_QUERY:
			/* RAM 테이블을 회신 (RAM 은 EEPROM 기록이 검증된 뒤에만 바뀐다) */
			CAL_Type = RxQue1.data[add++];
			TxMessage_CTL_PC(CMD_CAL_QUERY);
			break;
		}
}


void TxMessage_CTL_PC(u8 cmd) {
u16 add = 0;
u8 inB[4];
u8 no=0;
	switch (cmd)
	{
		case CMD_HMAP_POINT_DATA:    // 12 byte payload
			//  0 u8    status
			//  1 u8    reserved
			//  2 u16   Is_P (ADC raw)   ★ 구 4ch → 1ch
			//  4 float LFV (실제 적용값)
			//  8 float CV  (실제 적용값)
			SOut[add++] = MData.HMAP.point_status;
			SOut[add++] = 0;
			SOut[add++] =  MData.HMAP.point_adc        & 0xFF;
			SOut[add++] = (MData.HMAP.point_adc >> 8)  & 0xFF;
			memcpy(&SOut[add], &MData.HMAP.lfv_start, 4); add += 4;
			memcpy(&SOut[add], &MData.HMAP.cv_start,  4); add += 4;
			break;

		case CMD_HMAP_DATA:
			// header 8 byte
			//  0 u8  SectionY   ★ 구 코드는 done_status 를 보냈다. 규격대로 정정.
			//  1 u8  SectionX      (1600장이 흘러올 때 어느 heatmap 인지 식별하는 토큰)
			//  2 u16 noCV
			//  4 u16 noLFV
			//  6 u8  HeatmapY  ★ 구 reserved. Section 안의 LFF 인덱스
			//  7 u8  HeatmapX  ★ 구 reserved. Section 안의 Duty 인덱스
			// data : noCV * noLFV * 2 byte  (Is_P 만, iy=CV 외부 / ix=LFV 내부)
			//        16x11 기준 352 byte → UDP 1 datagram 에 들어간다.
			//
			// Section 좌표만으로는 heatmap 을 특정할 수 없다. 한 Section 안에
			// Duty x LFF = 16 장이 있기 때문이다. 1,600장이 연속으로 올라오는
			// run 모드에서 서버가 cond_idx 를 복원하려면 네 좌표가 모두 필요하다.
			SOut[add++] = MData.HMAP.section_y;
			SOut[add++] = MData.HMAP.section_x;

			SOut[add++] = (u8)(MData.HMAP.cv_count % 256);
			SOut[add++] = (u8)(MData.HMAP.cv_count / 256);

			SOut[add++] = (u8)(MData.HMAP.lfv_count % 256);
			SOut[add++] = (u8)(MData.HMAP.lfv_count / 256);

			SOut[add++] = MData.HMAP.heatmap_y;
			SOut[add++] = MData.HMAP.heatmap_x;

			for (u16 i = 0; i < MData.HMAP.cv_count; i++)
			{
				for (u16 j = 0; j < MData.HMAP.lfv_count; j++)
				{
					u16 v = MData.HMAP.map_buf[i][j];
					SOut[add++] =  v        & 0xFF;
					SOut[add++] = (v >> 8)  & 0xFF;
				}
			}
			break;
		case CMD_HMAP_RUN_STATUS:    // 20 byte
			//  0 u8  state (0=idle 1=running 2=paused 3=done 4=aborted)
			//  1 u8  mode  (0=full 1=hour1 2=sample)
			//  2 u16 total
			//  4 u16 done_count
			//  6 u16 index        (다음에 측정할 cond_idx)
			//  8 u8  sy   9 u8 sx   10 u8 hy   11 u8 hx
			// 12 u32 elapsed_ms
			// 16 u8  scan_running
			// 17 u8  sample_count
			// 18 u16 reserved
			SOut[add++] = g_hmap_run.state;
			SOut[add++] = g_hmap_run.mode;
			SOut[add++] =  g_hmap_run.total        & 0xFF;
			SOut[add++] = (g_hmap_run.total  >> 8) & 0xFF;
			SOut[add++] =  g_hmap_run.done_count        & 0xFF;
			SOut[add++] = (g_hmap_run.done_count  >> 8) & 0xFF;
			SOut[add++] =  g_hmap_run.index        & 0xFF;
			SOut[add++] = (g_hmap_run.index  >> 8) & 0xFF;
			SOut[add++] = g_hmap_run.sy;
			SOut[add++] = g_hmap_run.sx;
			SOut[add++] = g_hmap_run.hy;
			SOut[add++] = g_hmap_run.hx;
			{
				u32 el = (g_hmap_run.state == HMAP_RUN_IDLE)
				       ? 0 : (u32)(HAL_GetTick() - g_hmap_run.t_start);
				SOut[add++] =  el        & 0xFF;
				SOut[add++] = (el >>  8) & 0xFF;
				SOut[add++] = (el >> 16) & 0xFF;
				SOut[add++] = (el >> 24) & 0xFF;
			}
			SOut[add++] = MData.HMAP.scan_running;
			SOut[add++] = g_hmap_run.sample_count;
			SOut[add++] = 0;
			SOut[add++] = 0;
			break;

		case CMD_HMAP_CFG:           // sizeof(__hmap_cfg) — 약 240 byte
			// 구조체를 그대로 싣는다. STM32 와 서버가 같은 배치를 쓰도록
			// AOS_H753_V1_Single_프로그램_수정_사항_정리.md 에 필드 순서를 명시해 둘 것.
			memcpy(&SOut[add], &g_hmap_cfg, sizeof(__hmap_cfg));
			add += (u16)sizeof(__hmap_cfg);
			break;

		case CMD_HMAP_DONE:          // 8 byte payload
			SOut[add++] = MData.HMAP.done_status;
			SOut[add++] = 0;
			SOut[add++] =  MData.HMAP.done_lines_done       & 0xFF;
			SOut[add++] = (MData.HMAP.done_lines_done >> 8) & 0xFF;
			SOut[add++] =  MData.HMAP.done_elapsed_ms        & 0xFF;
			SOut[add++] = (MData.HMAP.done_elapsed_ms >> 8)  & 0xFF;
			SOut[add++] = (MData.HMAP.done_elapsed_ms >> 16) & 0xFF;
			SOut[add++] = (MData.HMAP.done_elapsed_ms >> 24) & 0xFF;

		    break;

		// [삭제] 구 CMD_TWIN_SCAN_DATA (0x81) — line 단위 legacy 전송.
		//        batch CMD_HMAP_DATA(0x86) 로 일원화됨.

		case CMD_SCAN_FULL_MODE_SET_RETURN:
			SOut[add++] = MData.F_SCAN.type;
			SOut[add++] = MData.F_SCAN.noX;
			SOut[add++] = MData.F_SCAN.noY;

			memcpy(&inB, &MData.F_SCAN.w_delay, 2);
			for(u8 i=0;i<2;i++) SOut[add++] = inB[i];


			for(u8 i=0;i<MData.F_SCAN.noX;i++)
			{
				memcpy(&inB, &MData.F_SCAN.xVal[i], 4);
				for(u8 j=0;j<4;j++) SOut[add++] = inB[j];
			}

			for(u8 i=0;i<MData.F_SCAN.noY;i++)
			{
				memcpy(&inB, &MData.F_SCAN.yVal[i], 4);
				for(u8 j=0;j<4;j++) SOut[add++] = inB[j];
			}

			SOut[add++] = MData.F_SCAN.IsShallowMask;
			SOut[add++] = MData.F_SCAN.ShallowType;

			if(MData.F_SCAN.IsShallowMask)
			{
				for(u8 i=0;i<MData.F_SCAN.noY;i++)
				{
					for(u8 j=0;j<MData.F_SCAN.noX;j++)
					{
						memcpy(&inB, &MData.F_SCAN.Shallow[i][j],2);
						for(u8 k=0;k<2;k++) SOut[add++] = inB[k];
					}
				}
			}
			break;

		case CMD_SCAN_FULL_MODE_RESULT:
			for (u16 i = 0; i < MData.F_SCAN.noY; i++)
			{
				for (u16 j = 0; j < MData.F_SCAN.noX; j++)
				{
					memcpy(&inB, &MData.F_SCAN.Curr[i][j], 2);
					for (u8 k = 0; k < 2; k++) SOut[add++] = inB[k];
				}
			}
			break;

		case CMD_SHALLOW_SINGLE_POINT_FIND:
			SOut[add++] = MData.SHA_Single.IsFound;

			memcpy(&inB, &MData.SHA_Single.Current, 2);
			for (u8 i = 0; i < 2; i++) SOut[add++] = inB[i];

			memcpy(&inB, &MData.SHA_Single.ret_Volt, 4);
			for (u8 i = 0; i < 4; i++) SOut[add++] = inB[i];
			break;

		case CMD_SHALLOW_LINE_RESULT:
			no = MData.SHA_Line.no;
			SOut[add++] = no;
			SOut[add++] = MData.SHA_Line.IsFound[no];

			memcpy(&inB, &MData.SHA_Line.ret_volt[no], 4);
			for (u8 i = 0; i < 4; i++) SOut[add++] = inB[i];

			memcpy(&inB, &MData.SHA_Line.Is[no], 2);
			for (u8 i = 0; i < 2; i++) SOut[add++] = inB[i];
			break;

		case CMD_SHALLOW_LINE_RESULT_ALL:
			for(u8 i=0;i<25;i++)
			{
				SOut[add++] = MData.SHA_Line.IsFound[i];

				memcpy(&inB, &MData.SHA_Line.ret_volt[i], 4);
				for (u8 j = 0; j < 4; j++) SOut[add++] = inB[j];

				memcpy(&inB, &MData.SHA_Line.Is[i], 2);
				for (u8 j = 0; j < 2; j++) SOut[add++] = inB[j];
			}
			memcpy(&inB, &MData.SHA_Line.procTime_msec, 4);
			for (u8 i = 0; i < 4; i++) SOut[add++] = inB[i];

			break;

		case CMD_SCAN_SET_RETURN:
			break;

		case CMD_SCAN_START_RETURN:
			SOut[add++] = MData.ScanType;
			SOut[add++] = MData.D_SCAN.Mode;
			if (MData.SCAN.IsShallowMask)
			{
				SOut[add++] = CSHALLOW.no;
				for (u8 i = 0; i < CSHALLOW.no; i++)
				{
					memcpy(&inB, &CSHALLOW.X[i], 4);
					for (u8 j = 0; j < 4; j++) SOut[add++] = inB[j];

					memcpy(&inB, &CSHALLOW.Y[i], 4);
					for (u8 j = 0; j < 4; j++) SOut[add++] = inB[j];
				}
			}
			break;
		case CMD_SCAN_STOP_RETURN:
			break;

		case CMD_SCAN_START_OK_RETURN:
			break;


		case CMD_RECEIVED_OK:
			break;

		case CMD_STATUS_QUERY:
			/* 2026-10-17 V2: 배치는 구 보드와 같게 유지한다 (브리지 aos_uart.c 가 offset 9 의 HV_Vs 를 읽는다).
			 *   0 u8  device        : 0x02 = V2 보드 (MCP3202 1개, Ion + only)
			 *   1 u16 adcAvg_P      : Ion Current (MCP3202 CH0)
			 *   3 u16 adcAvg_N      : 0 (V2 는 - 채널 없음)
			 *   5 u16 TW_adcAvg_P   : Ion Current (같은 값) ★ 2026-10-24 — 서버 기본 표시 채널이 gas_p(offset 5) 라
			 *                         여기가 0 이면 웹에 전류가 0 으로 나온다 (server/gts/config.py AOS_CURRENT_CH)
			 *   7 u16 TW_adcAvg_N   : 0
			 *   9 f32 HV_Vs         : 보정된 HV 모니터 [V] (MCP3202 CH1)
			 *  13 f32 FAN_Vs        : 0 (FAN 삭제)
			 *  17 f32 ION_Bias_Vs   : 0 (Bias 모니터 삭제)                                  */
			SOut[add++] = 0x02;//Device AOS V2
			memcpy(&inB, &MData.adcAvg_P, 2);
			for (u8 i = 0; i < 2; i++) SOut[add++] = inB[i];		/* 1: air_p */
			SOut[add++] = 0; SOut[add++] = 0;						/* 3: air_n */
			for (u8 i = 0; i < 2; i++) SOut[add++] = inB[i];		/* 5: gas_p = 같은 Ion 값 */
			SOut[add++] = 0; SOut[add++] = 0;						/* 7: gas_n */
			memcpy(&inB, &MData.SENSE.HV_Vs, 4);
			for (u8 i = 0; i < 4; i++)
				SOut[add++] = inB[i];
			for (u8 i = 0; i < 8; i++) SOut[add++] = 0;
			break;

		case CMD_CUR_BATCH:      // 2026-10-24: u8 n, u8 period_ms, u32 tick, n × u16 (오래된 것 → 최신)
			SOut[add++] = CUR_BATCH_N;
			SOut[add++] = CUR_BATCH_PERIOD_MS;
			memcpy(&SOut[add], &MData.CurTick, 4); add += 4;
			for (u8 i = 0; i < CUR_BATCH_N; i++)
			{
				SOut[add++] =  MData.CurBuf[i]       & 0xFF;
				SOut[add++] = (MData.CurBuf[i] >> 8) & 0xFF;
			}
			break;

		case CMD_SET_QUERY:

			memcpy(&inB, &MData.SET.RF_HV, 4);
			for (u8 i = 0; i < 4; i++)
				SOut[add++] = inB[i];

			memcpy(&inB, &MData.SET.CV, 4);
			for (u8 i = 0; i < 4; i++)
				SOut[add++] = inB[i];

			memcpy(&inB, &MData.SET.Frq, 4);
			for (u8 i = 0; i < 4; i++)
				SOut[add++] = inB[i];

			memcpy(&inB, &MData.SET.Duty, 4);
			for (u8 i = 0; i < 4; i++)
				SOut[add++] = inB[i];

			//HF Mod
			SOut[add++] = MData.SET.RF_MOD_OnOff;
			memcpy(&inB, &MData.SET.RF_MOD_frq, 4);
			for (u8 i = 0; i < 4; i++)
				SOut[add++] = inB[i];

			//LF MOD
			SOut[add++] = MData.SET.LF_MOD.OnOff;
			SOut[add++] = MData.SET.LF_MOD.type;

			memcpy(&inB, &MData.SET.LF_MOD.amp, 4);
			for (u8 i = 0; i < 4; i++)
				SOut[add++] = inB[i];

			memcpy(&inB, &MData.SET.LF_MOD.frq, 4);
			for (u8 i = 0; i < 4; i++)
				SOut[add++] = inB[i];

			SOut[add++] = MData.SET.Current_Type;

			//memcpy(&inB,&MData.SET.FAN,4);
			//for(u8 i=0; i<4; i++) SOut[add++] = inB[i];

			break;

		case CMD_CV_STATUS:

			memcpy(&inB, &MData.adcAvg_P, 2);
			for (u8 i = 0; i < 2; i++)
				SOut[add++] = inB[i];

			memcpy(&inB, &MData.CV, 4);
			for (u8 i = 0; i < 4; i++)
				SOut[add++] = inB[i];

			memcpy(&inB, &MData.SendCountNo, 2);
			for (u8 i = 0; i < 2; i++)
				SOut[add++] = inB[i];

			//DMA Average Send (2025.05.06)
			for (u8 i = 0; i < 10; i++) {
				memcpy(&inB, &MData.Buf_Avg[i], 2);
				for (u8 j = 0; j < 2; j++)
					SOut[add++] = inB[j];
			}
			break;
		case CMD_D_SCAN_RESULT:
			SOut[add++] = MData.D_SCAN.Mode;
			SOut[add++] = MData.D_SCAN.No;

			for (u8 i = 0; i < MData.D_SCAN.No; i++) {
				memcpy(&inB, &MData.D_SCAN.Curr[i], 2);
				for (u8 j = 0; j < 2; j++)
					SOut[add++] = inB[j];

				switch (MData.D_SCAN.Mode) {
				case 0:
					break;
				case 1:			//delay test
					for (u8 j = 0; j < 17; j++) {
						memcpy(&inB, &MData.D_SCAN.PARA[i].d_is[j], 2);
						for (u8 k = 0; k < 2; k++)
							SOut[add++] = inB[k];
					}
					break;
				case 2:			//smart delay
					memcpy(&inB, &MData.D_SCAN.PARA[i].det_delay, 2);
					for (u8 k = 0; k < 2; k++)
						SOut[add++] = inB[k];
					break;
				}
			}
			break;

		case CMD_SCAN_RESULT:

			for (u16 i = 0; i < MData.SCAN.no; i++)
			{
				memcpy(&inB, &MData.SCAN.Curr[i], 2);
				for (u8 j = 0; j < 2; j++) SOut[add++] = inB[j];
			}

			if(MData.SET.Current_Type>1)
			{
				for (u16 i = 0; i < MData.SCAN.no; i++)
				{
					memcpy(&inB, &MData.SCAN.Curr2[i], 2);
					for (u8 j = 0; j < 2; j++) SOut[add++] = inB[j];
				}
			}

			break;

		case CMD_SHALLOW_RESULT:
			SOut[add++] = MData.Shallow.IsFound;
			memcpy(&inB, &MData.Shallow.IS, 2);
			for (u8 i = 0; i < 2; i++)
				SOut[add++] = inB[i];
			memcpy(&inB, &MData.Shallow.val_ret, 4);
			for (u8 i = 0; i < 4; i++)
				SOut[add++] = inB[i];
			break;

		case CMD_CAL_QUERY:
			/* u8 type, u8 No, No × 6 B — type 0~5 모두 (예전엔 type 5 누락) */
			SOut[add++] = CAL_Type;
			add += CAL_Pack(CAL_Type, &SOut[add]);
			break;
	}

	TxMSG_PC(cmd, add);
}

//***************** Basic Functions *********************//
// 2026-10-17 V2: 2 포트 (USART1 ESP32 / USART2 J_PC). 자세한 규칙은 UART_PC.h.

extern UART_HandleTypeDef huart1;
extern UART_HandleTypeDef huart2;

static UART_HandleTypeDef *pc_huart(u8 port)
{
	return (port == PC_PORT_PC) ? &huart2 : &huart1;
}

void PC_Port_Init(void)
{
	for (u8 p = 0; p < PC_PORT_NUM; p++)
	{
		RxQue[p].port = p;
		Buf_Init_PC(p);
		RxQue[p].ready = 0;
		RxQue[p].tm = 0;
		HAL_UART_Receive_IT(pc_huart(p), &RxQue[p].rx_byte, 1);
	}
	g_pc_port = PC_PORT_ESP;
}

/* 수신 인터럽트 — 링버퍼에 넣고 다음 바이트 수신을 건다 */
void PC_Port_RxByte(u8 port, u8 d)
{
	__UART_QUEUE *q = &RxQue[port];
	q->tm = 0;
	q->Buf[q->Head] = d;
	q->Head = (u16)((q->Head + 1) % CMD_QUEUE_SIZE);
	HAL_UART_Receive_IT(pc_huart(port), &q->rx_byte, 1);
}

/* TIM3 10 ms — 포트별로 파싱. 완성된 프레임은 메인 루프가 처리할 때까지 보관(ready) */
void PC_Port_Tick10ms(void)
{
	u8 any = 0;
	for (u8 p = 0; p < PC_PORT_NUM; p++)
	{
		RxQue[p].tm += 10;
		if (!RxQue[p].ready && Rx_MSG_CTL_PC(p)) RxQue[p].ready = 1;
		if (RxQue[p].ready) any = 1;
	}
	MData.FLAG.HOST_Received = any;
}

u8 PC_Port_Pending(void)
{
	return (RxQue[0].ready || RxQue[1].ready) ? 1 : 0;
}

/* 메인 루프 — ready 인 프레임을 들어온 포트 기준으로 처리.
 *   응답은 그 포트로 나간다. NET_STATUS 는 활성 포트를 바꾸지 않는다. */
void PC_Port_Process(void)
{
	u8 prev = g_pc_port;
	for (u8 p = 0; p < PC_PORT_NUM; p++)
	{
		if (!RxQue[p].ready) continue;
		g_pc_port = p;
		RxMessage_CTL_PC();
		if (RxQue[p].cmd == CMD_NET_STATUS) g_pc_port = prev;
		else prev = p;
		RxQue[p].ready = 0;
	}
	g_pc_port = prev;
	MData.FLAG.HOST_Received = PC_Port_Pending();
}

/* 측정 중(메인 루프가 안 도는 동안) 대기 프레임이 abort 명령인지만 본다 */
u8 PC_Port_Peek_Abort(void)
{
	for (u8 p = 0; p < PC_PORT_NUM; p++)
	{
		if (!RxQue[p].ready) continue;
		if (RxQue[p].cmd == CMD_HMAP_ABORT) return 1;
		if (RxQue[p].cmd == CMD_HMAP_RUN_CTRL && RxQue[p].size >= 1 && RxQue[p].data[0] == HMAP_CTL_ABORT) return 1;
	}
	return 0;
}

void Buf_Init_PC(u8 port) {
	RxQue[port].Head = RxQue[port].Tail = 0;
	RxQue[port].status = eCMD_STX;
}

u8 Rx_GetData_PC(u8 port, u8 *ch) {
	__UART_QUEUE *q = &RxQue[port];
	if (q->Tail != q->Head) {
		*ch = q->Buf[q->Tail];
		q->Tail = (u16)((q->Tail + 1) % CMD_QUEUE_SIZE);
		return 1;
	}
	return 0;
}

char Rx_MSG_CTL_PC(u8 port) {
u8 d;
__UART_QUEUE *q = &RxQue[port];
	while (1)
	{
		if (q->status != eCMD_STX && q->tm >= 100)	Buf_Init_PC(port);
		if (Rx_GetData_PC(port, &d) == 0)	break;
		switch (q->status) {
			case eCMD_STX:
				if (d == 0x02)
					q->status = eCMD_CMD;
				q->chksum = 0;
				break;
			case eCMD_CMD:
				q->status = eCMD_SIZE1;
				q->cmd = d;
				q->chksum += d;
				break;
			case eCMD_SIZE1:
				q->status = eCMD_SIZE2;
				q->size = d;
				q->chksum += d;
				q->count = 0;
				break;
			case eCMD_SIZE2:
				q->status = eCMD_DATA;
				q->size += (u16) d * 256;
				q->chksum += d;
				q->count = 0;
				if (q->size == 0)
					q->status = eCMD_CS;
				else if (q->size > CMD_QUEUE_SIZE)	/* 2026-09-27: data[] 넘침 방지 */
					q->status = eCMD_STX;
				break;
			case eCMD_DATA:
				q->data[q->count++] = d;
				q->chksum += d;
				if (q->count >= q->size)
					q->status = eCMD_CS;
				break;
			case eCMD_CS:
				q->status = eCMD_STX;
				if (d == 255 - q->chksum) {
					return 1;
				}
				break;
		}
	}
	return 0;
}

void TxMSG_PC(u8 cmd, u16 size) {
	u8 inDat[5];
	u8 CheckSum = 0;
	u8 inB[4];

	inDat[0] = 0x02;
	inDat[1] = cmd;
	inDat[2] = size % 256;
	inDat[3] = size / 256;

	for (u16 i = 1; i < 4; i++)
		CheckSum += inDat[i];

	for (u16 i = 0; i < size; i++)
		CheckSum += SOut[i];

	inB[0] = (~CheckSum) & 0xff;

	UART_Data_Send(4, inDat);
	UART_Data_Send(size, SOut);
	UART_Data_Send(1, inB);
}
