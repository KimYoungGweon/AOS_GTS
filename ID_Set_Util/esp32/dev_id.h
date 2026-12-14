/*
 * dev_id.h — 장치 ID(DID) NVS 저장 + UART0 시리얼 콘솔 명령
 *
 * GFC(GTS_GTC_ESP32_FW) 와 Main Controller Bridge(gts_aos_bridge) 공용.
 * 원본은 ID_Set_Util/esp32/ 에 있고, 각 프로젝트 main/ 에 복사해 쓴다.
 * 고칠 때는 원본을 고치고 양쪽에 다시 복사할 것.
 *
 * 시리얼 콘솔 규격 (UART0, 로그와 같은 포트, 115200 8N1, 줄 끝 \n)
 *
 *   PC → ESP32            ESP32 → PC
 *   ─────────────         ──────────────────────────────────────────────
 *   ID?                   #ID DTYPE=2 DID=7 MAC=AA:BB:CC:DD:EE:FF MODEL=GTS-GFC FW=1.0.0
 *   ID=7                  #ID OK DID=7            (NVS 저장 후 1초 뒤 재부팅)
 *   ID=99                 #ID ERR range 1..20
 *   REBOOT                #ID OK REBOOT
 *
 *   WIFI?                 #ID WIFI STATE=CONNECTED IP=192.168.0.31 RSSI=-55 SRC=NVS SSID=my ap
 *   WSCAN                 #ID SCAN BEGIN
 *                         #ID AP 1 RSSI=-50 AUTH=3 SSID=my ap      (RSSI 순, 최대 20)
 *                         #ID SCAN END 7
 *   WSET=<ssid>|<pass>    #ID OK WIFI SSID=my ap   (NVS 저장 후 1초 뒤 재부팅)
 *   WCLR                  #ID OK WCLR               (NVS 삭제 → 컴파일 기본값, 재부팅)
 *
 *   SSID 는 공백을 포함할 수 있어 항상 줄의 마지막 필드다.
 *
 *   응답은 항상 "#ID " 로 시작한다 — PC 쪽은 로그 줄을 버리고 이 접두사만 본다.
 *   PC 도구: ID_Set_Util/id_util.py
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DEV_ID_NONE     0           /* 미할당 — UDP 통신을 시작하지 않는다 */
#define DEV_ID_MIN      1
#define DEV_ID_MAX      20

typedef struct {
    uint8_t     dtype;          /* 1=AOS, 2=GFC, 3=CONTROL                 */
    uint8_t     default_did;    /* NVS 에 값이 없을 때 쓰는 기본 DID (보통 0=미할당) */
    const char *model;          /* "GTS-GFC" 등 — ID? 응답에 실린다        */
    const char *fw;             /* "1.0.0" 등                              */
} dev_id_cfg_t;

/**
 * NVS 에서 DID 를 읽고(없으면 default_did) UART0 콘솔 태스크를 띄운다.
 * nvs_flash_init() 이후, Wi-Fi 초기화 **전에** 호출한다 (hostname 이 DID 를 쓴다).
 */
void dev_id_init(const dev_id_cfg_t *cfg);

/** 현재 DID. 0 이면 미할당. */
uint8_t dev_id_get(void);

/** DID 가 1~20 으로 설정되어 있는가. */
bool dev_id_is_set(void);

/** DID 를 NVS 에 저장. 범위 밖이면 false. 재부팅은 하지 않는다. */
bool dev_id_set(uint8_t did);

/** "gts-gfc-07" 형태의 hostname 을 만들어 준다 (prefix 는 "gts-gfc" 등). */
void dev_id_hostname(char *out, int len, const char *prefix);

/**
 * NVS 에 저장된 Wi-Fi 접속 정보를 읽는다. 없으면 false 를 돌려주고
 * ssid/pass 는 건드리지 않는다 — 호출 전에 컴파일 기본값을 넣어 두면 된다.
 * ssid 는 33, pass 는 65 byte 이상.
 */
bool dev_id_wifi_get(char *ssid, int ssid_len, char *pass, int pass_len);

/** Wi-Fi 접속 정보를 NVS 에 저장 (재부팅은 하지 않는다). */
bool dev_id_wifi_set(const char *ssid, const char *pass);

/** NVS 의 Wi-Fi 접속 정보 삭제 → 다음 부팅부터 컴파일 기본값. */
bool dev_id_wifi_clear(void);

#ifdef __cplusplus
}
#endif
