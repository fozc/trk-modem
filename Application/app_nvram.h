/*
 * app_nvram.h
 *
 *  Created on: 15 Agu 2025
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */

#ifndef APP_NVRAM_H_
#define APP_NVRAM_H_

#include <spi_flash_organization.h>
#include <stdint.h>
#include <stdbool.h>
#include "types.h"


#define DEVICE_DEFAULT_SERIAL_NUMBER 99999999

#define IEC104_DEFAULT_ORIGINATOR_ADDRESS 1
#define IEC104_DEFAULT_COMMON_ADDRESS 1
#define IEC104_DEFAULT_PERIODICAL_SEND_INTERVAL 0U  /* Disabled by default. */
#define IEC104_DEFAULT_T0_MAX 90
#define IEC104_DEFAULT_T1_MAX 45
#define IEC104_DEFAULT_T2_MAX 30    
#define IEC104_DEFAULT_T3_MAX 60 
#define IEC104_DEFAULT_K_MAX  64  // k > w olmalidir
#define IEC104_DEFAULT_W_MAX  24   // k > w olmalidir
#define IEC104_DEFAULT_SBO_STATE 0
#define IEC104_DEFAULT_SBO_EXECUTE_TIMEOUT 60

#define IEC_CONFIG_INIT(phaseR_m_sp_tb_ioa, phaseS_m_sp_tb_ioa, phaseT_m_sp_tb_ioa, \
                        phaseR_m_me_tf_1_ioa, phaseS_m_me_tf_1_ioa, phaseT_m_me_tf_1_ioa, \
                        c_dc_na_1_ioa) \
(iec104_line_config_t){ \
    .m_sp_tb_1_ioa = { \
        [PHASE_L1] = iec104_make_ioa_3byte(phaseR_m_sp_tb_ioa), \
        [PHASE_L2] = iec104_make_ioa_3byte(phaseS_m_sp_tb_ioa), \
        [PHASE_L3] = iec104_make_ioa_3byte(phaseT_m_sp_tb_ioa), \
    }, \
    .m_me_tf_1_ioa = { \
        [PHASE_L1] = iec104_make_ioa_3byte(phaseR_m_me_tf_1_ioa), \
        [PHASE_L2] = iec104_make_ioa_3byte(phaseS_m_me_tf_1_ioa), \
        [PHASE_L3] = iec104_make_ioa_3byte(phaseT_m_me_tf_1_ioa), \
    }, \
}



int app_nvram_init(void);
/* Cooperative owner only; persist changes together with the desired RF store. */
rf_inventory_journal_t *app_nvram_get_rf_inventory_journal(void);
void app_nvram_dump(void);

/* Degisiklikleri iki slota (A once, B sonra; oncesinde yedek tamamlama)
 * yazar. Donus 0: kalicilastirildi (veya zaten degisiklik yoktu).
 * Donus -1: flash yazmasi basarisiz - RAM "kirli" kalir, boylece bir
 * sonraki app_nvram_sync(false) ayni veriyi yeniden dener. */
int app_nvram_sync(bool crc_no_check);

typedef enum
{
    APP_NVRAM_SAVE_FAILED,
    APP_NVRAM_SAVE_PRIMARY_ONLY,
    APP_NVRAM_SAVE_COMPLETE
} app_nvram_save_result_t;

/* Detailed result of this save, including a verified A with failed B.
 * The legacy app_nvram_sync still returns -1 unless both copies are ready. */
app_nvram_save_result_t app_nvram_save(bool crc_no_check);
const auth_record_t *app_nvram_get_auth_record(auth_account_t account);
bool app_nvram_save_auth_record(auth_account_t account, const auth_record_t *record);
uint32_t app_nvram_auth_revision(auth_account_t account);

/* Save/onarim sirasinda true: RAM goruntusu donuktur, setter'lar reddedilir.
 * Bu genel bir eszamanlilik kilidi DEGILDIR - tek islemcili, isbirlikci
 * (cooperative) baglamda yalnizca "save sirasinda goruntu degismez"
 * sozlesmesini uygular. */
bool app_nvram_is_busy(void);

/* Cooperative context only. Bit 0/1 are the commanded relay states. */
uint8_t app_nvram_get_relay_states(void);
bool app_nvram_save_relay_states(uint8_t states);
bool app_nvram_retain_output_states(void);
/* Stages the preference; the device configuration save persists it. */
bool app_nvram_set_output_retention(bool enabled);

/* *_rw() erisimcileri ve app_nvram_get_breaker() DOGRUDAN degistirilebilir
 * adres donderir: cagiran, app_nvram_is_busy() == false iken degistirmeli ve
 * degisikligi app_nvram_sync() ile kalicilastirmalidir. */
void app_nvram_set_defaults(void);

void app_nvram_set_cslog_enabled(bool enabled);
bool app_nvram_is_cslog_enabled(void);

void    app_nvram_set_gsm_log_level(uint8_t level);
uint8_t app_nvram_get_gsm_log_level(void);

void    app_nvram_set_rf_log_level(uint8_t level);
uint8_t app_nvram_get_rf_log_level(void);

void    app_nvram_set_iec104_log_level(uint8_t level);
uint8_t app_nvram_get_iec104_log_level(void);




void app_nvram_set_is_sbo_active(bool is_active);
bool app_nvram_get_is_sbo_active(void);
void app_nvram_set_sbo_execute_timeout(uint16_t timeout);
uint16_t app_nvram_get_sbo_execute_timeout(void);

breaker_t* app_nvram_get_breaker(void);
int app_nvram_set_breaker(const breaker_t* breaker);
uint32_t app_nvram_get_device_serial_number(void);
void app_nvram_set_device_serial_number(uint32_t serial_number);

void app_nvram_set_modbus_device_addr(uint8_t slave_id);
uint8_t app_nvram_get_modbus_device_addr(void);

int app_nvram_set_m_sp_na_1_ioa(uint32_t line_index, uint8_t phase, uint32_t ioa);
ioa_3byte_t app_nvram_get_m_sp_na_1_ioa(uint32_t line_index, uint8_t phase);
int app_nvram_set_m_me_tf_1_ioa(uint32_t line_index, uint8_t phase, uint32_t ioa);
ioa_3byte_t app_nvram_get_m_me_tf_1_ioa(uint32_t line_index, uint8_t phase);

int app_nvram_set_ioa(uint8_t type_id, uint32_t line_index, uint8_t phase, uint32_t ioa);
int app_nvram_get_line_config(uint32_t line_index, iec104_line_config_t* config);
int app_nvram_set_line_config(uint32_t line_index, const iec104_line_config_t* config, bool sync);









//Modem Configuration
const modem_config_t *app_nvram_get_modem_config(void);
modem_config_t *app_nvram_get_modem_config_rw(void);
void app_nvram_set_modem_config(const modem_config_t *info);

breaker_t *app_nvram_get_breaker_rw(void);




//IEC104 Configuration
const iec104_config_t *app_nvram_get_iec104_config(void);
const iec104_local_io_config_t *app_nvram_get_ioa_io(void);
void app_nvram_set_ioa_io(const iec104_local_io_config_t *settings);
iec104_config_t *app_nvram_get_iec104_config_rw(void);

/* IEC104 olay gunlugu replay durumu (gonderilmemis seq araligi). Degisiklik
 * app_nvram_sync() ile kalici olur. */
iec104_evtlog_state_t *app_nvram_get_iec104_evtlog_state(void);
bool app_nvram_is_power_line_in_use(uint32_t line_index);
void app_nvram_set_iec104_config(const iec104_config_t *cfg);
const iec104_line_config_t* app_nvram_iec104_get_line_config(uint32_t line_index);
bool app_nvram_iec104_set_line_config(uint32_t line_index, const iec104_line_config_t* config);
 

// Modbus Configuration
const modbus_configs_t *app_nvram_get_modbus_config(void);
modbus_configs_t *app_nvram_get_modbus_config_rw(void);
void app_nvram_set_modbus_config(const modbus_configs_t *cfg);

/* RF ayirici konfigurasyonu: erisim rf_config.h uzerinden (rf_store_*),
 * kalici kopya nvram.breaker.line[i].rf (rf_feeder_t). */

/* RFWU firmware-update session */
const rfwu_nvram_t *app_nvram_get_rfwu(void);
/** Persist a record; false restores its previous RAM value. A verified primary is sufficient. */
bool                app_nvram_set_rfwu(const rfwu_nvram_t *p_rfwu);

#endif /* APP_NVRAM_H_ */

/*** end of file ***/
