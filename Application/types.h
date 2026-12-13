/*
 * types.h
 *
 *  Created on: 11 Agu 2025
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */

#ifndef TYPES_H_
#define TYPES_H_

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "iec104_types.h"
#include "rf_types.h"
#include "modem_types.h"

typedef enum 
{
	SBO_IDLE = 0,
	SBO_SELECTED = 1
} sbo_state_enum_t;

typedef struct 
{
	uint8_t state; // 0: IDLE, 1: SELECTED
	uint8_t value; // 0: Undefined, 1: ON, 2: OFF, 3: Unknown
	uint32_t select_time;  // Selection timestamp
}__attribute__((packed)) sbo_state_t;

typedef struct
{
	ioa_3byte_t ariza_akimi;          //m_me_tf_1
	ioa_3byte_t ariza_suresi;         //m_me_tf_1
	ioa_3byte_t enerji_varyok;        //m_sp_tb_1
	ioa_3byte_t yuk_akimi_varyok;  //m_sp_tb_1

}__attribute__((packed)) iec104_fault_log_config_t;

typedef struct
{
	iec104_fault_log_config_t temporary_fault[PHASE_MAX][15];
	iec104_fault_log_config_t permanent_fault[PHASE_MAX][15];
}__attribute__((packed)) iec104_fault_log_line_config_t;

typedef struct
{
	ioa_3byte_t reserved_fault_current[PHASE_MAX]; /* Retired live field. */
	ioa_3byte_t reserved_fault_duration[PHASE_MAX]; /* Retired live field. */
	ioa_3byte_t anlik_akim[PHASE_MAX];           //m_me_tf_1
	ioa_3byte_t trip_failed[PHASE_MAX]; /* SCP trip-failure alarm, M_SP_TB_1. */
	ioa_3byte_t enerji_varyok[PHASE_MAX];        //m_sp_tb_1
	ioa_3byte_t yuk_akimi_varyok[PHASE_MAX];  //m_sp_tb_1
	ioa_3byte_t rf_haberlesme_varyok[PHASE_MAX]; //m_sp_tb_1

	ioa_3byte_t m_me_tf_1_ioa[PHASE_MAX]; //Faz akim bilgisi
	ioa_3byte_t m_sp_tb_1_ioa[PHASE_MAX]; //Ayirici durum bilgisi
#ifdef C_SC_NA_1_ENABLED
	ioa_3byte_t c_sc_na_1_ioa; //Hatti acma komut bilgisi
#endif

	ioa_3byte_t temporary_fault; // 15 kayit icin baz adres
	ioa_3byte_t permanent_fault; // 15 kayit icin baz adres

	uint8_t in_use;
}__attribute__((packed)) iec104_line_config_t;

_Static_assert(offsetof(iec104_line_config_t, trip_failed) == 27U,
               "Trip-failure IOAs must reuse the retired reserved slot");

typedef struct
{
    uint32_t scada_ip_address; //Ipv6 ?
    uint16_t scada_port;
	uint32_t periodical_send_interval; // periodical send interval for lines information, seconds
	uint16_t t0_max;  // Baglanti kurma zaman asimi, RTU'da onemsiz(?)
	uint16_t t1_max;  // Onay zaman asimi. RTU I-frame gonderdikten sonra baslar, sure sonuna kadar scada'dan onay gelmesi lazim, gelmezse paket kaybolmus denilir, tekrar gonderim yapilir. Belirli sayida tekrar gonderimden sonra  ack alamaz ise bagantiyi koparir
	uint16_t t2_max;  // Bir istasyonun (RTU veya SCADA) aldigı I-frame paketlerine onay gondermek icin bekleyebilecegi maks sure
	uint16_t t3_max;  // Idle timeout. Hat bu sure boyunca bosta kalirsa TESTFR gonderimi yaparak baglantiyi test eder. SCADA'da yapabilir.
	uint8_t  k_max;   // Send-window-limit: Max number of unacknowledged I format frames
	uint8_t  w_max;   // W, alim penceresi siniri: Max number of unacknowledged I format frames to be received
	uint16_t sbo_execute_timeout; // seconds. Time between SBO select and execute command
	uint8_t  is_sbo_active; // 0: Not active, 1: Active
	uint8_t  originator_address;
	uint16_t common_address;

	ioa_3byte_t ioa_aku_uyarisi;
    ioa_3byte_t ioa_modem_reset;

	uint32_t crc;
}__attribute__((packed)) iec104_config_t;

#define IEC104_RELAY_COUNT 2U
#define IEC104_DIN_COUNT   4U

typedef struct
{
    uint32_t relay[IEC104_RELAY_COUNT];
    uint32_t din[IEC104_DIN_COUNT];
} iec104_local_io_config_t;

typedef struct
{
    uint8_t device_addr;      // Modbus cihaz adresi 1-247
    uint8_t stop_bits;        // 1 veya 2 (8N1 / 8N2); default 1
    uint32_t baud_rate;
}__attribute__((packed)) modbus_configs_t;

typedef struct
{
	uint8_t phase_id:2;   // 0:Undefined, 1=Phase R/A, 2=Phase S/B, 3=Phase T/C
	uint8_t line_id:6;    // 0=Undefined, 1-62
}__attribute__((packed)) line_id_t;

typedef struct
{
	float   ariza_akimi;          //m_me_tf_1
	float   anlik_akim;           //m_me_tf_1
	float   ariza_suresi;         //m_me_tf_1
	uint8_t ariza_kalicimi;       //m_sp_tb_1
	uint8_t enerji_varyok;        //m_sp_tb_1
	uint8_t yuk_akimi_varyok;  //m_sp_tb_1
	uint8_t rf_haberlesme_varyok; //m_sp_tb_1
	cp56time2a_t tm_ariza_akimi;
	cp56time2a_t tm_anlik_akim;
	cp56time2a_t tm_ariza_suresi;
	cp56time2a_t tm_ariza_kalicimi;
	cp56time2a_t tm_enerji_varyok;
	cp56time2a_t tm_yuk_akimi_varyok;
	cp56time2a_t tm_rf_haberlesme_varyok;
}phase_data_t;

typedef struct
{
	phase_data_t phase[PHASE_MAX];
}feeder_data_t;

typedef struct
{
	feeder_data_t feeder[MAX_POWER_LINE_COUNT];
}breaker_data_t;

typedef struct
{

	uint32_t crc;
}__attribute__((packed)) fault_log_config_t;

#define RF_INVENTORY_JOURNAL_CAPACITY 12U

typedef struct
{
    uint8_t eui64[8];
    uint8_t zone;
    uint8_t phase;
    uint8_t channel;
    uint8_t reserved;
} rf_inventory_delete_t;

typedef struct
{
    rf_inventory_delete_t entries[RF_INVENTORY_JOURNAL_CAPACITY];
    uint8_t pending;
    uint8_t count;
    uint16_t reserved; /* Nonzero: interrupted/pending RF service move (R2.3). */
} rf_inventory_journal_t;

/* IEC104 olay gunlugu replay durumu. Gonderilmemis kayitlar her zaman tek
 * parca bir seq araligi olusturur: replay yeniden eskiye gider, hat acikken
 * gelen yeni kayit aninda gonderilir. Bu yuzden bitmap yerine iki sinir
 * yeterlidir. */
typedef struct
{
    uint16_t unsent_low;    /**< en eski gonderilmemis seq */
    uint16_t unsent_high;   /**< en yeni gonderilmemis seq */
    uint8_t  has_unsent;    /**< 0: aralik bos */
    uint8_t  reserved;
}iec104_evtlog_state_t;

typedef enum
{
    AUTH_ACCOUNT_ADMIN,
    AUTH_ACCOUNT_FACTORY,
    AUTH_ACCOUNT_COUNT
} auth_account_t;

typedef struct
{
    uint8_t salt[16U];
    uint8_t digest[32U];
} auth_record_t;

_Static_assert(sizeof(rf_inventory_journal_t) == 148U,
               "RF inventory journal layout");
_Static_assert(offsetof(rf_inventory_journal_t, reserved) == 146U,
               "RF service marker reuses the reserved journal tail");
_Static_assert(sizeof(auth_record_t) == 48U, "auth_record_t layout");

#endif /* TYPES_H_ */
