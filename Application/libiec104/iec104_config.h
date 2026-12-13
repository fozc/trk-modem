/*
 * iec104_config.h
 *
 *  Created on: Jan 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */

#ifndef LIBIEC104_IEC104_CONFIG_H_
#define LIBIEC104_IEC104_CONFIG_H_

#include <stdint.h>
#include <stdbool.h>
#include "types.h"

#define IEC104_ALARM_ACK_IOA_FIRST 300000U
#define IEC104_ALARM_ACK_IOA_LAST  300023U
#define IEC104_RELAY_IOA_FIRST    10002U
#define IEC104_DIN_IOA_FIRST      10004U
#define IEC104_DIN_IOA_LAST       (IEC104_DIN_IOA_FIRST + IEC104_DIN_COUNT - 1U)
#define IEC104_LOCAL_IO_DEFAULTS { .relay = {10002U, 10003U}, .din = {10004U, 10005U, 10006U, 10007U} }

static inline bool iec104_alarm_ack_range_overlaps(uint32_t first, uint32_t length)
{
    return (first != 0U) && (length != 0U) && (first <= IEC104_ALARM_ACK_IOA_LAST) &&
           (((uint64_t)first + length - 1U) >= IEC104_ALARM_ACK_IOA_FIRST);
}

#define IEC104_T3_MIN_SECONDS          20U
#define IEC104_T3_MAX_SECONDS          65525U
#define IEC104_T3_DEFAULT_SECONDS      60U
#define IEC104_TEST_DELAY_SECONDS      2U
#define IEC104_MODEM_IDLE_MARGIN_SECONDS 10U


#define TEMPORARY_FAULT_COUNT              15U
#define TEMPORARY_FAULT_FIELDS_PER_RECORD   4U
#define TEMPORARY_FAULT_FIELD_AKIM          0U
#define TEMPORARY_FAULT_FIELD_SURE          1U
#define TEMPORARY_FAULT_FIELD_ENERJI        2U
#define TEMPORARY_FAULT_FIELD_YUK_AKIMI  3U

#define PERMANENT_FAULT_COUNT              15U
#define PERMANENT_FAULT_FIELDS_PER_RECORD   4U
#define PERMANENT_FAULT_FIELD_AKIM          0U
#define PERMANENT_FAULT_FIELD_SURE          1U
#define PERMANENT_FAULT_FIELD_ENERJI        2U
#define PERMANENT_FAULT_FIELD_YUK_AKIMI  3U

// Basic Functions

// Global Config Access
const iec104_config_t* iec104_config_get(void);

// Global Config Field Getters/Setters

// scada_ip_address
uint32_t iec104_config_get_scada_ip(void);

// scada_port
uint16_t iec104_config_get_scada_port(void);

// periodical_send_interval
uint32_t iec104_config_get_periodical_send_interval(void);

// t0_max
uint16_t iec104_config_get_t0_max(void);

// t1_max
uint16_t iec104_config_get_t1_max(void);

// t2_max
uint16_t iec104_config_get_t2_max(void);

// t3_max
uint16_t iec104_config_get_t3_max(void);

// k_max
uint8_t iec104_config_get_k_max(void);

// w_max
uint8_t iec104_config_get_w_max(void);

// sbo_execute_timeout
uint16_t iec104_config_get_sbo_execute_timeout(void);

// is_sbo_active
uint8_t iec104_config_get_is_sbo_active(void);

// originator_address
uint8_t iec104_config_get_originator_address(void);

// common_address
uint16_t iec104_config_get_common_address(void);

// ioa_aku_uyarisi
ioa_3byte_t iec104_config_get_ioa_aku_uyarisi(void);

// ioa_modem_reset
ioa_3byte_t iec104_config_get_ioa_modem_reset(void);

// Line Config Access
const iec104_line_config_t* iec104_get_line_config(uint32_t line_index);
bool iec104_is_line_in_use(uint32_t line_index);



// Temporary Fault IOA Access
ioa_3byte_t iec104_get_feeder_temporary_fault_base_ioa(uint32_t feeder_id, uint8_t phase);
ioa_3byte_t iec104_get_feeder_temporary_fault_ariza_akimi_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index);
ioa_3byte_t iec104_get_feeder_temporary_fault_ariza_suresi_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index);
ioa_3byte_t iec104_get_feeder_temporary_fault_enerji_varyok_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index);
ioa_3byte_t iec104_get_feeder_temporary_fault_yuk_akimi_varyok_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index);

// Permanent Fault IOA Access
ioa_3byte_t iec104_get_feeder_permanent_fault_base_ioa(uint32_t feeder_id, uint8_t phase);
ioa_3byte_t iec104_get_feeder_permanent_fault_ariza_akimi_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index);
ioa_3byte_t iec104_get_feeder_permanent_fault_ariza_suresi_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index);
ioa_3byte_t iec104_get_feeder_permanent_fault_enerji_varyok_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index);
ioa_3byte_t iec104_get_feeder_permanent_fault_yuk_akimi_varyok_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index);



#endif /* LIBIEC104_IEC104_CONFIG_H_ */
