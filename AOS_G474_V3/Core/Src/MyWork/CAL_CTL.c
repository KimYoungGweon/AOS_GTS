#define _CAL_CTL_H_
#include "CAL_CTL.h"
#undef _CAL_CTL_H_
#include "MyCTL.h"

#include "FlashRom.h"
#include "AIN.h"
#include "IDAC.h"
#include <string.h>

/* ═════════════════════════════════════════════════════════════════════
 * EEPROM 배치 (AT25256, 32 KB)                          2026-09-27 개정
 *   2026-12-14 V3: AT25256 없음 → 내장 Flash 32 KB (FlashRom.c) 에 같은 주소로 1:1 대응.
 *                  이 파일의 "EEPROM" 은 이제 FlashRom 을 뜻한다.
 *   0x0010            FRQ_CAL (4 B)
 *   0x0200 ~ 0x0FFF   구 보정 테이블 (헤더 없음, 부팅마다 기본값으로 덮어쓰던 것) — 더 이상 쓰지 않음
 *   0x1000            SHALLOW_2D (예약)
 *   0x2000 + type×0x400   보정 테이블 v2  (type 0~5, 슬롯 1 KB)
 *   0x4000            HMAP_CFG (hmap.h)
 *
 * 보정 테이블 v2 레코드
 *   [0..3] magic 'CAL2'   [4] type   [5] No   [6..7] CRC16-MODBUS (type · No · data)
 *   [8.. ] data = No × 6 B — UART 0xA0/0xA1 와 같은 배치
 *            DAC 형(type 0, 4) : f32 X(V),  u16 Y(DAC)
 *            ADC 형(1,2,3,5)   : u16 X(ADC), f32 Y(V)
 *   CAL_NO 101 → 최대 8 + 606 = 614 B
 *
 * 2026-10-17 V2 보드: 실제로 쓰는 type 은 0 HV_DAC · 1 HV_VS(MCP3202 12-bit) · 4 CV_DAC 뿐.
 *   type 2 HV_IS · 3 FAN_VS · 5 BIAS_VS 는 하드웨어가 없어졌지만 서버 API 의 type 번호
 *   호환을 위해 슬롯(테이블·EEPROM 레코드)만 남겨 둔다 — 읽고 쓸 수는 있으나 F/W 는 쓰지 않는다.
 *
 * 부팅: 기본값(SN 별)을 먼저 채우고, EEPROM 레코드가 유효하면 그것으로 바꾼다.
 *       (magic · type · 2 ≤ No ≤ CAL_NO · CRC · X 오름차순) — 하나라도 틀리면 기본값 유지.
 * ══════════════════════════════════════════════════════════════════ */
#define FRQ_CAL_ADDRESS 0x0010

#define SHALLOW_2D_ADDRESS 	0x1000

#define CAL_EE_BASE		0x2000
#define CAL_EE_SLOT		0x0400
#define CAL_EE_MAGIC	0x324C4143UL	/* 'C','A','L','2' (little-endian) */
#define CAL_EE_HDR		8
#define CAL_DATA_MAX	(1 + 6 * CAL_NO)	/* No + No×6 */

static u8 s_cal_src[CAL_TYPE_NUM];		/* 1 = EEPROM, 0 = 기본값 */
static u8 s_cal_rec[CAL_EE_HDR + 6 * CAL_NO];


void CAL_FRQ_Save(u32 frq){
u16 add;
u8 inB[4];

	add=FRQ_CAL_ADDRESS;
	memcpy(&inB,&frq,4);
	FLASHROM_WRITE_BUF(add, inB, 4);
}

u32 CAL_FRQ_Read( ){
u16 add=0;
u32 ret;
u8 inB[4];

	add=FRQ_CAL_ADDRESS;
	for(u8 i=0;i<4;i++) inB[i] = FLASHROM_READ(add++);
	memcpy(&ret, &inB, 4);

	return ret;
}


/* ── 테이블 ↔ type ─────────────────────────────────────────────── */

static _CAL_FACT_SET *cal_set(u8 type)
{
	if (type == CAL_T_HV_DAC) return &CSET;
	if (type == CAL_T_CV_DAC) return &CSET_CV;
	return 0;
}

static _CAL_FACT_VS *cal_vs(u8 type)
{
	switch (type) {
	case CAL_T_HV_VS:	return &CSENSE_VS;
	case CAL_T_HV_IS:	return &CSENSE_IS;
	case CAL_T_FAN_VS:	return &CSENSE_FAN_VS;
	case CAL_T_BIAS_VS:	return &CSENSE_ION_BIAS_VS;
	}
	return 0;
}

static void cal_default(u8 type)
{
	switch (type) {
	case CAL_T_HV_DAC:	Set_Cal_Default_Factor_DAC_HV();		break;
	case CAL_T_HV_VS:	Set_Cal_Default_Factor_ADC_VS_HV();		break;
	case CAL_T_HV_IS:	Set_Cal_Default_Factor_ADC_IS_HV();		break;
	case CAL_T_FAN_VS:	Set_Cal_Default_Factor_ADC_VS_FAN();	break;
	case CAL_T_CV_DAC:	Set_Cal_Default_Factor_DAC_CV();		break;
	case CAL_T_BIAS_VS:	Set_Cal_Default_Factor_ADC_ION_BIAS();	break;
	}
}

static u16 cal_crc16(u16 crc, const u8 *p, u16 n)
{
	while (n--) {
		crc ^= *p++;
		for (u8 k = 0; k < 8; k++)
			crc = (crc & 1) ? (u16)((crc >> 1) ^ 0xA001) : (u16)(crc >> 1);
	}
	return crc;
}

static u8 f32_ok(float v)		/* NaN · Inf 거부 (isfinite 없이) */
{
	return (v == v) && (v < 3.0e38f) && (v > -3.0e38f);
}

/**
 * data = [No][No × 6 B] 형식 검사.
 * 2 ≤ No ≤ CAL_NO, 길이 일치, X 가 엄격한 오름차순 (같으면 보간식이 0 으로 나눈다), float 유한.
 */
static u8 cal_check(u8 type, const u8 *d, u16 len)
{
	u8 no;

	if (type >= CAL_TYPE_NUM || len < 1) return 0;
	no = d[0];
	if (no < 2 || no > CAL_NO) return 0;
	if (len != (u16)(1 + 6 * no)) return 0;

	if (cal_set(type)) {
		float x, px = 0;
		u16 y;
		for (u8 i = 0; i < no; i++) {
			const u8 *q = &d[1 + 6 * i];
			memcpy(&x, q, 4);
			memcpy(&y, q + 4, 2);
			if (!f32_ok(x)) return 0;
			/* 2026-12-14 V3: 12-bit DAC — 16-bit(0~65535) 테이블은 거부한다.
			 *   받아 주면 Find_Cal_Result_for_DAC_* 가 4095 로 잘라 낮은 설정에서도 최대 출력이 나간다 (HV 위험). */
			if (y > IDAC_MAX) return 0;
			if (i && !(x > px)) return 0;
			px = x;
		}
	} else {
		u16 x, px = 0;
		float y;
		for (u8 i = 0; i < no; i++) {
			const u8 *q = &d[1 + 6 * i];
			memcpy(&x, q, 2);
			memcpy(&y, q + 2, 4);
			if (!f32_ok(y)) return 0;
			if (i && !(x > px)) return 0;
			px = x;
		}
	}
	return 1;
}

/** 검사를 통과한 data 를 RAM 테이블에 넣는다. */
static void cal_apply(u8 type, const u8 *d)
{
	u8 no = d[0];
	_CAL_FACT_SET *s = cal_set(type);
	_CAL_FACT_VS  *v = cal_vs(type);

	for (u8 i = 0; i < no; i++) {
		const u8 *q = &d[1 + 6 * i];
		if (s) { memcpy(&s->X[i], q, 4); memcpy(&s->Y[i], q + 4, 2); }
		else   { memcpy(&v->X[i], q, 2); memcpy(&v->Y[i], q + 2, 4); }
	}
	if (s) s->No = no; else v->No = no;
}

/**
 * RAM 테이블 → [No][No × 6 B]. UART 0xA1 응답과 EEPROM 레코드가 같이 쓴다.
 * @return 바이트 수 (type 이 틀리면 0)
 */
u16 CAL_Pack(u8 type, u8 *out)
{
	_CAL_FACT_SET *s = cal_set(type);
	_CAL_FACT_VS  *v = cal_vs(type);
	u8 no;
	u16 n = 0;

	if (!s && !v) return 0;
	no = s ? s->No : v->No;
	if (no > CAL_NO) no = CAL_NO;
	out[n++] = no;
	for (u8 i = 0; i < no; i++) {
		if (s) { memcpy(&out[n], &s->X[i], 4); memcpy(&out[n + 4], &s->Y[i], 2); }
		else   { memcpy(&out[n], &v->X[i], 2); memcpy(&out[n + 2], &v->Y[i], 4); }
		n += 6;
	}
	return n;
}


/* ── EEPROM 레코드 ─────────────────────────────────────────────── */

static u16 cal_ee_addr(u8 type) { return (u16)(CAL_EE_BASE + type * CAL_EE_SLOT); }

/** data 를 EEPROM 에 기록하고 되읽어 비교. @return 1 성공 */
static u8 cal_ee_save(u8 type, const u8 *d)
{
	u8  no  = d[0];
	u16 dn  = (u16)(6 * no);
	u16 n   = (u16)(CAL_EE_HDR + dn);
	u16 add = cal_ee_addr(type);
	u32 magic = CAL_EE_MAGIC;
	u16 crc;
	u8  hdr2[2] = { type, no };

	crc = cal_crc16(0xFFFF, hdr2, 2);
	crc = cal_crc16(crc, &d[1], dn);

	memcpy(&s_cal_rec[0], &magic, 4);
	s_cal_rec[4] = type;
	s_cal_rec[5] = no;
	memcpy(&s_cal_rec[6], &crc, 2);
	memcpy(&s_cal_rec[CAL_EE_HDR], &d[1], dn);

	FLASHROM_WRITE_BUF(add, s_cal_rec, n);

	for (u16 i = 0; i < n; i++)
		if (FLASHROM_READ((u16)(add + i)) != s_cal_rec[i]) return 0;
	return 1;
}

/** EEPROM 레코드가 유효하면 RAM 에 넣는다. @return 1 = EEPROM 값 사용 */
static u8 cal_ee_load(u8 type)
{
	u16 add = cal_ee_addr(type);
	u32 magic;
	u16 crc, dn;
	u8  no, hdr2[2];

	for (u16 i = 0; i < CAL_EE_HDR; i++) s_cal_rec[i] = FLASHROM_READ((u16)(add + i));
	memcpy(&magic, &s_cal_rec[0], 4);
	no = s_cal_rec[5];
	if (magic != CAL_EE_MAGIC || s_cal_rec[4] != type) return 0;
	if (no < 2 || no > CAL_NO) return 0;
	memcpy(&crc, &s_cal_rec[6], 2);

	/* data 앞에 No 를 붙여 [No][data] 형식으로 만든다 (cal_check / cal_apply 공용) */
	dn = (u16)(6 * no);
	s_cal_rec[CAL_EE_HDR - 1] = no;
	for (u16 i = 0; i < dn; i++)
		s_cal_rec[CAL_EE_HDR + i] = FLASHROM_READ((u16)(add + CAL_EE_HDR + i));

	hdr2[0] = type; hdr2[1] = no;
	if (cal_crc16(cal_crc16(0xFFFF, hdr2, 2), &s_cal_rec[CAL_EE_HDR], dn) != crc) return 0;
	if (!cal_check(type, &s_cal_rec[CAL_EE_HDR - 1], (u16)(1 + dn))) return 0;

	cal_apply(type, &s_cal_rec[CAL_EE_HDR - 1]);
	return 1;
}

/** 레코드 무효화 (magic 만 지운다) */
static void cal_ee_erase(u8 type)
{
	u8 z[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
	FLASHROM_WRITE_BUF(cal_ee_addr(type), z, 4);
}


/* ── 공개 함수 ────────────────────────────────────────────────── */

/** 부팅: 기본값 → EEPROM 이 유효하면 덮어쓴다 (EEPROM 에 쓰지는 않는다). */
void CAL_Init_All(void)
{
	for (u8 t = 0; t < CAL_TYPE_NUM; t++) {
		cal_default(t);
		s_cal_src[t] = cal_ee_load(t);
	}
}

/** 1 = EEPROM 값, 0 = F/W 기본값 */
u8 CAL_Source(u8 type) { return (type < CAL_TYPE_NUM) ? s_cal_src[type] : 0; }

/**
 * UART 0xA0 — d = [No][No × 6 B], len = d 길이.
 *   No = 0 : EEPROM 레코드를 지우고 F/W 기본값으로 되돌린다.
 *   그 외  : 검사 → EEPROM 기록·검증 → 성공했을 때만 RAM 교체.
 * 실패하면 RAM 은 그대로 → 서버가 0xA1 되읽기에서 불일치로 알아챈다.
 */
u8 CAL_Table_Write(u8 type, const u8 *src, u16 len)
{
	static u8 d[CAL_DATA_MAX];

	if (type >= CAL_TYPE_NUM || len < 1 || len > CAL_DATA_MAX) return CAL_ERR_DATA;
	/* RxQue1.data 는 10 ms 타이머 인터럽트가 다음 프레임으로 덮어쓸 수 있다 —
	 * EEPROM 기록(수백 ms) 전에 복사해 둔다 */
	memcpy(d, src, len);

	if (d[0] == 0) {
		cal_ee_erase(type);
		cal_default(type);
		s_cal_src[type] = 0;
		return CAL_OK;
	}
	if (!cal_check(type, d, len)) return CAL_ERR_DATA;
	if (!cal_ee_save(type, d))    return CAL_ERR_EEPROM;

	cal_apply(type, d);
	s_cal_src[type] = 1;
	return CAL_OK;
}

/* 이전 이름 호환 — RAM 테이블을 EEPROM 에 / EEPROM 에서 RAM 으로 */
void CAL_Data_Write(u8 type)
{
	static u8 buf[CAL_DATA_MAX];
	u16 n = CAL_Pack(type, buf);
	if (n && cal_check(type, buf, n) && cal_ee_save(type, buf)) s_cal_src[type] = 1;
}

void CAL_Data_Read(u8 type)
{
	if (type < CAL_TYPE_NUM && cal_ee_load(type)) s_cal_src[type] = 1;
}


////////// Cal. 수정코드


/* 2026-12-14 V3: DAC 가 LTC2602(16-bit) → 내장 DAC(12-bit, VREF 2.5 V, 보드 ×2 → 0~5 V).
 *   SN 별 기본 테이블은 V1/V2 의 16-bit 실측값이라 그대로 두고, 끝에서 12-bit 로 환산한다
 *   (출력 0~5 V 풀스케일이 같다는 가정 — round(Y/16)). V3 보드는 웹 캘리브레이션 type 0·4 로 다시 맞출 것. */
static void cal_y16_to_12(_CAL_FACT_SET *t)
{
	for (u8 i = 0; i < t->No && i < CAL_NO; i++) {
		u32 y = ((u32)t->Y[i] + 8U) >> 4;
		t->Y[i] = (u16)((y > IDAC_MAX) ? IDAC_MAX : y);
	}
}


void Set_Cal_Default_Factor_DAC_HV( ){
u16 add=0;
	//CSET.X[add] =0;		CSET.Y[add] = 0;		add++;
	//CSET.X[add] =600.0;	CSET.Y[add] = 65535;	add++;

	switch(MData.SN)
	{
		case 0:	//KBSI 2025-12-24
			CSET.X[add] = 40.7;			CSET.Y[add] = 0;			add++;//minvalue
			CSET.X[add] = 42.3;			CSET.Y[add] = 4478;			add++;
			CSET.X[add] = 44.4;			CSET.Y[add] = 4696;			add++;
			CSET.X[add] = 49.5;			CSET.Y[add] = 5251;			add++;
			CSET.X[add] = 75.5;			CSET.Y[add] = 8223;			add++;
			CSET.X[add] = 99.4;			CSET.Y[add] = 11007;		add++;
			CSET.X[add] = 149.7;		CSET.Y[add] = 16866;		add++;
			CSET.X[add] = 200.0;		CSET.Y[add] = 22842;		add++;
			CSET.X[add] = 249.0;		CSET.Y[add] = 28499;		add++;
			CSET.X[add] = 303.0;		CSET.Y[add] = 34834;		add++;
			CSET.X[add] = 352.0;		CSET.Y[add] = 40515;		add++;
			CSET.X[add] = 400.0;		CSET.Y[add] = 46192;		add++;
			CSET.X[add] = 450.0;		CSET.Y[add] = 52082;		add++;
			CSET.X[add] = 500.0;		CSET.Y[add] = 57882;		add++;
			CSET.X[add] = 520.0;		CSET.Y[add] = 60195;		add++;
			CSET.X[add] = 535.0;		CSET.Y[add] = 61126;		add++;
			CSET.X[add] = 551.0;		CSET.Y[add] = 61358;		add++;
			CSET.No = add;
			break;

		case 1:	//FTLAB V1.6.0-1 2026-01-04
			CSET.X[add] = 43.9;			CSET.Y[add] = 0;			add++;//minvalue
			CSET.X[add] = 49.9;			CSET.Y[add] = 4978;			add++;
			CSET.X[add] = 75.0;			CSET.Y[add] = 7668;			add++;
			CSET.X[add] = 99.4;			CSET.Y[add] = 10351;		add++;
			CSET.X[add] = 149.3;		CSET.Y[add] = 15852;		add++;
			CSET.X[add] = 199.3;		CSET.Y[add] = 21364;		add++;
			CSET.X[add] = 250.0;		CSET.Y[add] = 27077;		add++;
			CSET.X[add] = 300.0;		CSET.Y[add] = 32575;		add++;
			CSET.X[add] = 350.0;		CSET.Y[add] = 38195;		add++;
			CSET.X[add] = 400.0;		CSET.Y[add] = 43772;		add++;
			CSET.X[add] = 450.0;		CSET.Y[add] = 49382;		add++;
			CSET.X[add] = 500.0;		CSET.Y[add] = 54977;		add++;
			CSET.X[add] = 520.0;		CSET.Y[add] = 57301;		add++;
			CSET.X[add] = 543.0;		CSET.Y[add] = 60121;		add++; //Max Voltage Check 요망...
			CSET.X[add] = 549.0;		CSET.Y[add] = 61927;		add++;
			CSET.X[add] = 560.0;		CSET.Y[add] = 65535;		add++;
			CSET.No = add;
			break;
		case 2:	//FTLAB V1.7.0-1 2026-02-04
		case 3:	//FTLAB V1.7.0-1 2026-02-04
			CSET.X[add] = 0;			CSET.Y[add] = 0;			add++;//minvalue
			CSET.X[add] = 51.2;			CSET.Y[add] = 1;			add++;
			CSET.X[add] = 52.4;			CSET.Y[add] = 4726;			add++;
			CSET.X[add] = 75.3;			CSET.Y[add] = 7022;			add++;
			CSET.X[add] = 100.5;		CSET.Y[add] = 9562;			add++;
			CSET.X[add] = 150.0;		CSET.Y[add] = 14571;		add++;
			CSET.X[add] = 199.8;		CSET.Y[add] = 19634;		add++;
			CSET.X[add] = 250.0;		CSET.Y[add] = 24804;		add++;
			CSET.X[add] = 300.0;		CSET.Y[add] = 29906;		add++;
			CSET.X[add] = 351.0;		CSET.Y[add] = 35065;		add++;
			CSET.X[add] = 400.0;		CSET.Y[add] = 40167;		add++;
			CSET.X[add] = 450.0;		CSET.Y[add] = 45245;		add++;
			CSET.X[add] = 500.0;		CSET.Y[add] = 50315;		add++;
			CSET.X[add] = 525.0;		CSET.Y[add] = 52894;		add++;
			CSET.X[add] = 550.0;		CSET.Y[add] = 55446;		add++; //Max Voltage Check 요망...
			CSET.X[add] = 560.0;		CSET.Y[add] = 56490;		add++;
			CSET.No = add;
			break;
	}
	cal_y16_to_12(&CSET);		/* V3: 16-bit → 12-bit */

	/* 2026-12-15 V3: HV 기본 테이블 = 0 ~ 200 V ↔ HVSet 0 ~ 5 V (DAC 0 ~ 4095) 선형 2점.
	 *   위 SN 별 표(구 보드 실측)는 쓰지 않는다. 저장된 보정(FlashRom)이 있으면 그쪽이 우선. */
	CSET.X[0] = HV_MIN_V;	CSET.Y[0] = 0;
	CSET.X[1] = HV_MAX_V;	CSET.Y[1] = IDAC_MAX;
	CSET.No = 2;


}


/* HV 모니터 (CAL type 1, CSENSE_VS)  — 2026-10-17 V2
 *   2026-12-14 V3: 내장 ADC1 IN2 (HV_VS ÷2, VREF 2.5 V) → 입력 0~5 V 가 0~4095 로 V2 와 같은 스케일.
 *   V1 의 AD7739 ch0(16-bit) SN 별 실측 테이블은 V2 하드웨어와 무관하므로 삭제했다.
 *   V2 는 MCP3202 CH1 (12-bit, VREF +5V_A, 0~4095). 기본값은 선형 2점 가정(4095 → 200 V) 뿐이고,
 *   실제 값은 웹 자동 캘리브레이션(GTS_CAL_API, CMD_CAL_WRITE type 1)으로 채워 EEPROM 에 저장한다.
 *   ⚠️ 보정 전에는 HV_Vs 표시값이 실제와 다르다. */
void Set_Cal_Default_Factor_ADC_VS_HV( ){
	CSENSE_VS.No = 2;
	CSENSE_VS.X[0] = 0;						CSENSE_VS.Y[0] = 0.0f;
	CSENSE_VS.X[1] = AIN_FULL_SCALE;		CSENSE_VS.Y[1] = 200.0f;
}





/* CAL type 3 (FAN_VS) — V2 에 FAN 없음. 슬롯 번호(서버 API 호환)만 유지, 사용하지 않는다. */
void Set_Cal_Default_Factor_ADC_VS_FAN(){
	CSENSE_FAN_VS.No = 2;
	CSENSE_FAN_VS.X[0] = 0;		CSENSE_FAN_VS.Y[0] = 0.0f;
	CSENSE_FAN_VS.X[1] = 4095;	CSENSE_FAN_VS.Y[1] = 24.0f;
}

/* CAL type 5 (BIAS_VS) — V2 에 Bias 모니터 ADC 없음. 슬롯만 유지. */
void Set_Cal_Default_Factor_ADC_ION_BIAS(){
	CSENSE_ION_BIAS_VS.No = 2;
	CSENSE_ION_BIAS_VS.X[0] = 0;	CSENSE_ION_BIAS_VS.Y[0] = 0.0f;
	CSENSE_ION_BIAS_VS.X[1] = 4095;	CSENSE_ION_BIAS_VS.Y[1] = 140.0f;
}




void Set_Cal_Default_Factor_DAC_CV( ){
u8 add=0;

/*
	CSET_CV.X[add] = -12;	CSET_CV.Y[add] = 0;			add++;
	CSET_CV.X[add] = 12;	CSET_CV.Y[add] = 65535;		add++;
	CSET_CV.No=add;
*/

	switch(MData.SN)
	{
		case 0: //KBSI 중간에 오류가 있었음. 필요시 KBSI upgrade 할것.
			CSET_CV.X[add] = -5.0;		CSET_CV.Y[add] = 0;			add++;
			CSET_CV.X[add] = -4.99;		CSET_CV.Y[add] = 583;		add++;
			CSET_CV.X[add] = -3.98;		CSET_CV.Y[add] = 6713;		add++;
			CSET_CV.X[add] = -3.00;		CSET_CV.Y[add] = 13135;		add++;
			CSET_CV.X[add] = -2.02;		CSET_CV.Y[add] = 19337;		add++;
			CSET_CV.X[add] = -1.037;	CSET_CV.Y[add] = 25979;		add++;
			CSET_CV.X[add] = -0.5;		CSET_CV.Y[add] = 29490;		add++;//bug... 수정
			CSET_CV.X[add] = -0.250;	CSET_CV.Y[add] = 31128;		add++;
			CSET_CV.X[add] = -0.1002;	CSET_CV.Y[add] = 32107;		add++;
			CSET_CV.X[add] = -0.052;	CSET_CV.Y[add] = 32435;		add++;
			CSET_CV.X[add] = -0.020;	CSET_CV.Y[add] = 32631;		add++;//bug
			CSET_CV.X[add] = -0.0001;	CSET_CV.Y[add] = 32762;		add++;
			CSET_CV.X[add] = 0.0206;	CSET_CV.Y[add] = 32898;		add++;
			CSET_CV.X[add] = 0.0504;	CSET_CV.Y[add] = 33094;		add++;
			CSET_CV.X[add] = 0.1004;	CSET_CV.Y[add] = 33422;		add++;
			CSET_CV.X[add] = 0.204;		CSET_CV.Y[add] = 34109;		add++;
			CSET_CV.X[add] = 0.340;		CSET_CV.Y[add] = 34993;		add++;
			CSET_CV.X[add] = 0.500;		CSET_CV.Y[add] = 36041;		add++;
			CSET_CV.X[add] = 0.750;		CSET_CV.Y[add] = 37677;		add++;
			CSET_CV.X[add] = 1.000;		CSET_CV.Y[add] = 39341;		add++;
			CSET_CV.X[add] = 1.500;		CSET_CV.Y[add] = 42587;		add++;
			CSET_CV.X[add] = 2.000;		CSET_CV.Y[add] = 45926;		add++;
			CSET_CV.X[add] = 3.000;		CSET_CV.Y[add] = 52473;		add++;
			CSET_CV.X[add] = 4.010;		CSET_CV.Y[add] = 59020;		add++;
			CSET_CV.X[add] = 4.920;		CSET_CV.Y[add] = 61966;		add++;
			CSET_CV.X[add] = 4.930;		CSET_CV.Y[add] = 65535;		add++;
			CSET_CV.No=add;
			break;
		case 1: //FTLAB V1.6.0-1
			CSET_CV.X[add] = -5.0;		CSET_CV.Y[add] = 0;			add++;
			CSET_CV.X[add] = -4.99;		CSET_CV.Y[add] = 583;		add++;
			CSET_CV.X[add] = -3.98;		CSET_CV.Y[add] = 6713;		add++;
			CSET_CV.X[add] = -3.00;		CSET_CV.Y[add] = 13135;		add++;
			CSET_CV.X[add] = -2.02;		CSET_CV.Y[add] = 19337;		add++;
			CSET_CV.X[add] = -1.004;	CSET_CV.Y[add] = 26220;		add++;
			CSET_CV.X[add] = -0.507;	CSET_CV.Y[add] = 29489;		add++;
			CSET_CV.X[add] = -0.247;	CSET_CV.Y[add] = 31193;		add++;
			CSET_CV.X[add] = -0.098;	CSET_CV.Y[add] = 32176;		add++;
			CSET_CV.X[add] = -0.058;	CSET_CV.Y[add] = 32434;		add++;
			CSET_CV.X[add] = -0.025;	CSET_CV.Y[add] = 32657;		add++;
			CSET_CV.X[add] = -0.009;	CSET_CV.Y[add] = 32762;		add++;
			CSET_CV.X[add] = 0.0198;	CSET_CV.Y[add] = 32953;		add++;
			CSET_CV.X[add] = 0.0498;	CSET_CV.Y[add] = 33150;		add++;
			CSET_CV.X[add] = 0.1001;	CSET_CV.Y[add] = 33479;		add++;
			CSET_CV.X[add] = 0.2002;	CSET_CV.Y[add] = 34135;		add++;
			CSET_CV.X[add] = 0.307;		CSET_CV.Y[add] = 34837;		add++;
			CSET_CV.X[add] = 0.500;		CSET_CV.Y[add] = 36106;		add++;
			CSET_CV.X[add] = 0.750;		CSET_CV.Y[add] = 37743;		add++;
			CSET_CV.X[add] = 1.000;		CSET_CV.Y[add] = 39386;		add++;
			CSET_CV.X[add] = 1.500;		CSET_CV.Y[add] = 42667;		add++;
			CSET_CV.X[add] = 2.000;		CSET_CV.Y[add] = 45939;		add++;
			CSET_CV.X[add] = 3.000;		CSET_CV.Y[add] = 52505;		add++;
			CSET_CV.X[add] = 4.000;		CSET_CV.Y[add] = 59139;		add++;
			CSET_CV.X[add] = 4.450;		CSET_CV.Y[add] = 61910;		add++;
			CSET_CV.X[add] = 5.0;		CSET_CV.Y[add] = 65535;		add++;
			CSET_CV.No=add;
			break;
		case 2: //FTLAB V1.7.0
		case 3: //FTLAB V1.7.0
			CSET_CV.X[add] = -5.0;		CSET_CV.Y[add] = 0;			add++;
			CSET_CV.X[add] = -4.99;		CSET_CV.Y[add] = 583;		add++;
			CSET_CV.X[add] = -3.98;		CSET_CV.Y[add] = 6713;		add++;
			CSET_CV.X[add] = -3.00;		CSET_CV.Y[add] = 13135;		add++;
			CSET_CV.X[add] = -2.02;		CSET_CV.Y[add] = 19337;		add++;
			CSET_CV.X[add] = -1.006;	CSET_CV.Y[add] = 26220;		add++;
			CSET_CV.X[add] = -0.506;	CSET_CV.Y[add] = 29489;		add++;
			CSET_CV.X[add] = -0.206;	CSET_CV.Y[add] = 31454;		add++;
			CSET_CV.X[add] = -0.1005;	CSET_CV.Y[add] = 32142;		add++;
			CSET_CV.X[add] = -0.0502;	CSET_CV.Y[add] = 32471;		add++;
			CSET_CV.X[add] = -0.0258;	CSET_CV.Y[add] = 32630;		add++;
			CSET_CV.X[add] = -0.0055;	CSET_CV.Y[add] = 32762;		add++;
			CSET_CV.X[add] = 0.0146;	CSET_CV.Y[add] = 32894;		add++;
			CSET_CV.X[add] = 0.0504;	CSET_CV.Y[add] = 33130;		add++;
			CSET_CV.X[add] = 0.1005;	CSET_CV.Y[add] = 33459;		add++;
			CSET_CV.X[add] = 0.200;		CSET_CV.Y[add] = 34109;		add++;
			CSET_CV.X[add] = 0.300;		CSET_CV.Y[add] = 34765;		add++;
			CSET_CV.X[add] = 0.500;		CSET_CV.Y[add] = 36080;		add++;
			CSET_CV.X[add] = 0.750;		CSET_CV.Y[add] = 37710;		add++;
			CSET_CV.X[add] = 1.000;		CSET_CV.Y[add] = 39347;		add++;
			CSET_CV.X[add] = 1.500;		CSET_CV.Y[add] = 42667;		add++;
			CSET_CV.X[add] = 2.000;		CSET_CV.Y[add] = 45939;		add++;
			CSET_CV.X[add] = 3.000;		CSET_CV.Y[add] = 52505;		add++;
			CSET_CV.X[add] = 4.000;		CSET_CV.Y[add] = 59139;		add++;
			CSET_CV.X[add] = 4.450;		CSET_CV.Y[add] = 61910;		add++;
			CSET_CV.X[add] = 5.0;		CSET_CV.Y[add] = 65535;		add++;
			CSET_CV.No=add;
			break;
	}
	cal_y16_to_12(&CSET_CV);	/* V3: 16-bit → 12-bit */

}





float Find_Cal_Result_for_ADC_VS_HV(u16 inVal){
u8 i;
float Slope,B;
float CX1,CX2,CY1,CY2;
u8 no = CSENSE_VS.No;
float ret;


	if(inVal>=CSENSE_VS.X[no-1])
	{//최대값
		CY2=CSENSE_VS.Y[no-1];
		CY1=CSENSE_VS.Y[no-2];
		CX2=(float)CSENSE_VS.X[no-1];
		CX1=(float)CSENSE_VS.X[no-2];
	}
	else if(inVal<=CSENSE_VS.X[0])
	{								//최소값
		CY2=CSENSE_VS.Y[1];
		CY1=CSENSE_VS.Y[0];
		CX2=(float)CSENSE_VS.X[1];
		CX1=(float)CSENSE_VS.X[0];
	}
	else
	{
		for(i=1;i<no;i++)
		{
			if(inVal<=CSENSE_VS.X[i])
			{
				CY2=CSENSE_VS.Y[i];
				CY1=CSENSE_VS.Y[i-1];
				CX2=(float)CSENSE_VS.X[i];
				CX1=(float)CSENSE_VS.X[i-1];
				break;
			}
		}
	}

	Slope=(CY2-CY1)/(CX2-CX1);
	B=CY1-Slope*CX1;

	ret=Slope*inVal+B;

	if(ret<0.0) ret=0.0f;
	return ret;
}







u16 Find_Cal_Result_for_DAC_HV(float inVal){
u8 i;
float Slope,B;
float CX1,CX2,CY1,CY2;
u8 no = CSET.No;
float ret;


	if(inVal>=CSET.X[no-1])
	{//최대값
		CY2=(float)CSET.Y[no-1];
		CY1=(float)CSET.Y[no-2];
		CX2=CSET.X[no-1];
		CX1=CSET.X[no-2];
	}
	else if(inVal<=CSET.X[0])
	{								//최소값
		CY2=(float)CSET.Y[1];
		CY1=(float)CSET.Y[0];
		CX2=CSET.X[1];
		CX1=CSET.X[0];
	}
	else
	{
		for(i=1;i<no;i++)
		{
			if(inVal<=CSET.X[i])
			{
				CY2=(float)CSET.Y[i];
				CY1=(float)CSET.Y[i-1];
				CX2=CSET.X[i];
				CX1=CSET.X[i-1];
				break;
			}
		}
	}
	Slope=(CY2-CY1)/(CX2-CX1);
	B=CY1-Slope*CX1;

	ret=Slope*inVal+B;

	if(ret<0.0f) return 0;
	else if(ret > (float)IDAC_MAX) return IDAC_MAX;	/* V3: 12-bit DAC */
	else return (u16)ret;
}


u16 Find_Cal_Result_for_DAC_CV(float inVal){
u8 i;
float Slope,B;
float CX1,CX2,CY1,CY2;
u8 no = CSET_CV.No;
float ret;


	if(inVal>=CSET_CV.X[no-1])
	{//최대값
		CY2=(float)CSET_CV.Y[no-1];
		CY1=(float)CSET_CV.Y[no-2];
		CX2=CSET_CV.X[no-1];
		CX1=CSET_CV.X[no-2];
	}
	else if(inVal<=CSET_CV.X[0])
	{								//최소값
		CY2=(float)CSET_CV.Y[1];
		CY1=(float)CSET_CV.Y[0];
		CX2=CSET_CV.X[1];
		CX1=CSET_CV.X[0];
	}
	else
	{
		for(i=1;i<no;i++)
		{
			if(inVal<=CSET_CV.X[i])
			{
				CY2=(float)CSET_CV.Y[i];
				CY1=(float)CSET_CV.Y[i-1];
				CX2=CSET_CV.X[i];
				CX1=CSET_CV.X[i-1];
				break;
			}
		}
	}


	Slope=(CY2-CY1)/(CX2-CX1);
	B=CY1-Slope*CX1;

	ret=Slope*inVal+B;

	if(ret<0.0f) return 0;
	else if(ret > (float)IDAC_MAX) return IDAC_MAX;	/* V3: 12-bit DAC */
	else return (u16)ret;
}


















float Find_LF_Volt_from_SHALLOW(float yVolt){
u8 i;
float Slope,B;
float CX1,CX2,CY1,CY2;
u8 no = CSHALLOW.no;
float ret;


	if(yVolt>=CSHALLOW.X[no-1])
	{//최대값
		CY2=CSHALLOW.Y[no-1];
		CY1=CSHALLOW.Y[no-2];
		CX2=CSHALLOW.X[no-1];
		CX1=CSHALLOW.X[no-2];
	}
	else if(yVolt<=CSHALLOW.X[0])
	{								//최소값
		CY2=CSHALLOW.Y[1];
		CY1=CSHALLOW.Y[0];
		CX2=CSHALLOW.X[1];
		CX1=CSHALLOW.X[0];
	}
	else
	{
		for(i=1;i<no;i++)
		{
			if(yVolt<=CSHALLOW.X[i])
			{
				CY2=CSHALLOW.Y[i];
				CY1=CSHALLOW.Y[i-1];
				CX2=CSHALLOW.X[i];
				CX1=CSHALLOW.X[i-1];
				break;
			}
		}
	}

	Slope=(CY2-CY1)/(CX2-CX1);
	B=CY1-Slope*CX1;

	ret=Slope*yVolt+B;

	if(ret<0.0f) return 0;
	else if(ret > 5.0f) return 5.0f;//Max Value
	else return ret;
}



/////////////
/*
*/


/* V3: HV_IS (CAL type 2) — 구간 선형 보간 (Find_Cal_Result_for_ADC_VS_HV 와 같은 방식, 끝 구간 외삽) */
float Find_Cal_Result_for_ADC_IS_HV(u16 inVal)
{
	const _CAL_FACT_VS *t = &CSENSE_IS;
	u8 no = t->No;
	u8 i = 1;
	float x1, x2, y1, y2, ret;

	if (no < 2) return 0.0f;
	if (inVal >= t->X[no - 1])  i = (u8)(no - 1);
	else if (inVal > t->X[0])   { while (i < no - 1 && inVal > t->X[i]) i++; }
	x1 = (float)t->X[i - 1]; x2 = (float)t->X[i];
	y1 = t->Y[i - 1];        y2 = t->Y[i];
	if (x2 == x1) return y1;
	ret = y1 + (y2 - y1) * ((float)inVal - x1) / (x2 - x1);
	return (ret < 0.0f) ? 0.0f : ret;
}


/* CAL type 2 (HV_IS) — V2 에 HV 전류 모니터 없음. 슬롯만 유지.
 *   2026-12-14 V3: ADC_HVI(PA2, HV_GND 리턴 ×4) 가 생겨 이 테이블로 MData.SENSE.HV_Is 를 계산한다.
 *   기본값(4095 → 50 mA)은 자리값일 뿐 — 실제 션트값을 모르므로 보정 전에는 HV_Is 를 믿지 말 것. */
void Set_Cal_Default_Factor_ADC_IS_HV(){
	CSENSE_IS.No=2;
	CSENSE_IS.X[0]=0;		CSENSE_IS.Y[0]=0.0;
	CSENSE_IS.X[1]=4095;	CSENSE_IS.Y[1]=50.0;//mA
}
