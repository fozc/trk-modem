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
    uint8_t last_error_code;
    uint32_t baud_rate;
}__attribute__((packed)) modbus_configs_t;

typedef struct
{
	uint8_t phase_id:2;   // 0:Undefined, 1=Phase R/A, 2=Phase S/B, 3=Phase T/C
	uint8_t line_id:6;    // 0=Undefined, 1-62
}__attribute__((packed)) line_id_t;


typedef struct
{
	iec104_line_config_t iec104; // IEC104 ile ilgili konfigurasyon bilgileri
	rf_feeder_t rf;              // RF ayirici konfigurasyonu (tek-blok modeli) - NVRAM last-known aynasi
	sbo_state_t sbo_state;
	uint8_t breaker_state;
}__attribute__((packed)) power_line_t;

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
	power_line_t line[MAX_POWER_LINE_COUNT];
	uint32_t crc;
}__attribute__((packed)) breaker_t;

typedef struct
{

	uint32_t crc;
}__attribute__((packed)) fault_log_config_t;


/**
 * @brief RFWU firmware-update session stored in NVRAM.
 *
 * magic == RFWU_SESSION_MAGIC (0xFEEDFACE) indicates a valid in-progress or
 * completed session.  received_bytes is always a multiple of 4096 so that a
 * resume always starts on a flash-sector boundary.
 */
typedef struct
{
    uint32_t magic;           /**< 0xFEEDFACE when record is valid          */
    uint32_t file_hash;       /**< CRC-32 of first min(1024, size) bytes     */
    uint32_t total_size;      /**< Declared firmware image size in bytes     */
    uint32_t received_bytes;  /**< Flash-committed offset (4 KB-aligned)     */
    uint32_t shared_key;      /**< PSK for auth token derivation             */
    uint32_t fw_crc;          /**< BL-21: downloaded image app_crc (0=unbound) */
    uint32_t fw_size;         /**< BL-21: downloaded image app_size (0=unbound)*/
}__attribute__((packed)) rfwu_nvram_t;

/** NVRAM layout gecerlilik magic'i - "TRKN". */
#define NVRAM_MAGIC           0x54524B4EU
/** NVRAM layout surumu. Yapi boyutu/ofseti degistiginde bump edilir
 *  (app_nvram_init eski surumu bilincli default-reset ile karsilar;
 *  release sonrasi bump = migration + test zorunlu — bkz. AGENTS.md).
 *  v1: baslikta magic + schema_version + length + sequence — goruntu
 *  kendi boyutunu tanimlar (CRC/okuma kapsami goruntuden) ve cift
 *  kopyada taze (yuksek sequence) olan kazanir.
 *  NOT: gelistirme sirasindaki v2/v3 kuyruk eklemeleri (rf_log_level,
 *  iec104_log_level) uretime/saha cihazi olmadigi icin v1'e indirildi;
 *  ilk cikistan sonraki her layout degisikligi bump + migration ister.
 *  v5: Modbus register adresleri NVRAM'den cikarildi - harita derleme
 *  zamani sabitti (modbus_map.h); modbus_line_config_t ve addr_aku/
 *  addr_modem_reset alanlari kaldirildi. Saha cihazi yok: eski goruntuler
 *  bilincli default-reset ile karsilanir. */
#define NVRAM_SCHEMA_VERSION  1U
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

typedef struct
{
    uint32_t magic;            /**< NVRAM_MAGIC - CRC'den ONCE kontrol edilir */
    uint32_t schema_version;   /**< NVRAM_SCHEMA_VERSION */
    uint32_t length;           /**< Toplam goruntu boyutu (crc dahil) - okuma ve CRC kapsami buna gore */
    uint32_t sequence;         /**< Monoton yazim sayaci; cift kopyada taze olan kazanir */
	modem_config_t modem_config;
	iec104_config_t iec104_config;
	modbus_configs_t modbus_config;
	breaker_t breaker;

	uint8_t cslog_enabled;
	uint8_t gsm_log_level;   /**< gsm_log_level_t persisted value */

    rfwu_nvram_t rfwu;

    uint8_t rf_log_level;     /**< rf_log_level_t persisted value (v2) */
    uint8_t iec104_log_level; /**< log_lvl_t persisted value (v3) */

    iec104_evtlog_state_t iec104_evtlog; /**< olay gunlugu replay durumu (v2) */

    _Alignas(4) rf_inventory_journal_t rf_inventory_journal;

    uint8_t relay_states;
    uint8_t retain_output_states;
    uint16_t auth_iterations;
    _Alignas(4) auth_record_t auth_records[AUTH_ACCOUNT_COUNT];

    iec104_local_io_config_t iec104_local_io;
    uint32_t crc;
}app_nvram_t;

/* Sema 1 icinde IOA alani CRC'den once eklenir. Onceki uzunluk acilista taninir. */
#define NVRAM_V1_PRE_LOCAL_IO_LENGTH 2072U
_Static_assert(offsetof(app_nvram_t, magic) == 0U, "app_nvram_t: magic@0");
_Static_assert(offsetof(app_nvram_t, schema_version) == 4U, "app_nvram_t: schema_version@4");
_Static_assert(offsetof(app_nvram_t, length) == 8U, "app_nvram_t: length@8");
_Static_assert(offsetof(app_nvram_t, sequence) == 12U, "app_nvram_t: sequence@12");
_Static_assert(sizeof(rf_inventory_journal_t) == 148U,
               "RF inventory journal layout");
_Static_assert(offsetof(rf_inventory_journal_t, reserved) == 146U,
               "RF service marker reuses the reserved journal tail");
_Static_assert(offsetof(app_nvram_t, rf_inventory_journal) == 1820U,
               "Schema v1 journal offset");
_Static_assert(offsetof(app_nvram_t, relay_states) == 1968U,
               "app_nvram_t: relay states offset");
_Static_assert(offsetof(app_nvram_t, retain_output_states) == 1969U,
               "app_nvram_t: output retention offset");
_Static_assert(offsetof(app_nvram_t, auth_iterations) == 1970U, "app_nvram_t: auth iterations offset");
_Static_assert(sizeof(auth_record_t) == 48U, "auth_record_t layout");
_Static_assert(offsetof(app_nvram_t, auth_records) == 1972U, "app_nvram_t: auth records");
_Static_assert(offsetof(app_nvram_t, iec104_local_io) == NVRAM_V1_PRE_LOCAL_IO_LENGTH - sizeof(uint32_t),
               "app_nvram_t: local IO replaces the previous CRC position");
_Static_assert(sizeof(app_nvram_t) == 2096U, "app_nvram_t schema v1 layout with local IO");
_Static_assert(offsetof(app_nvram_t, crc) == 2092U, "app_nvram_t: crc at tail");
_Static_assert(sizeof(app_nvram_t) <= 0x2000U, "app_nvram_t NVRAM bolumunu (8 KB, spi_flash_organization.h) asiyor");

#endif /* TYPES_H_ */
