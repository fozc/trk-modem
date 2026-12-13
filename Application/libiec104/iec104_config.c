/*
 * iec104_config.c
 *
 *  Created on: Jan 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */
#include "iec104_config.h"
#include "settings.h"
#include "bsp.h"
#include "iec104_util.h"


#define iec104_config (&settings_get_iec104()->global)
#define iec104_lines  (settings_get_iec104()->line)


// ============================================
// Global Config Access
// ============================================

const iec104_config_t* iec104_config_get(void)
{
	return iec104_config;
}


// ============================================
// Global Config Field Getters/Setters
// ============================================

// scada_ip_address
uint32_t iec104_config_get_scada_ip(void)
{
	return iec104_config->scada_ip_address;
}


// scada_port
uint16_t iec104_config_get_scada_port(void)
{
	return iec104_config->scada_port;
}


// periodical_send_interval
uint32_t iec104_config_get_periodical_send_interval(void)
{
	return iec104_config->periodical_send_interval;
}


// t0_max
uint16_t iec104_config_get_t0_max(void)
{
	return iec104_config->t0_max;
}


// t1_max
uint16_t iec104_config_get_t1_max(void)
{
	return iec104_config->t1_max;
}


// t2_max
uint16_t iec104_config_get_t2_max(void)
{
	return iec104_config->t2_max;
}


// t3_max
uint16_t iec104_config_get_t3_max(void)
{
	return iec104_config->t3_max;
}


// k_max
uint8_t iec104_config_get_k_max(void)
{
	return iec104_config->k_max;
}


// w_max
uint8_t iec104_config_get_w_max(void)
{
	return iec104_config->w_max;
}


// sbo_execute_timeout
uint16_t iec104_config_get_sbo_execute_timeout(void)
{
	return iec104_config->sbo_execute_timeout;
}


// is_sbo_active
uint8_t iec104_config_get_is_sbo_active(void)
{
	return iec104_config->is_sbo_active;
}


// originator_address
uint8_t iec104_config_get_originator_address(void)
{
	return iec104_config->originator_address;
}


// common_address
uint16_t iec104_config_get_common_address(void)
{
	return iec104_config->common_address;
}


// ioa_aku_uyarisi
ioa_3byte_t iec104_config_get_ioa_aku_uyarisi(void)
{
	return iec104_config->ioa_aku_uyarisi;
}


// ioa_modem_reset
ioa_3byte_t iec104_config_get_ioa_modem_reset(void)
{
	return iec104_config->ioa_modem_reset;
}


// ============================================
// Line Config Access
// ============================================


const iec104_line_config_t* iec104_get_line_config(uint32_t line_index)
{
	if(line_index >= MAX_POWER_LINE_COUNT) {
		return NULL;
	}

    return &iec104_lines[line_index];
}

bool iec104_is_line_in_use(uint32_t line_index)
{
	if(line_index >= MAX_POWER_LINE_COUNT) {
		return false;
	}

    return iec104_lines[line_index].in_use != 0;
}



 
// IOAs per phase: 15 records * 4 fields = 60
#define TEMPORARY_FAULT_IOAS_PER_PHASE  (TEMPORARY_FAULT_COUNT * TEMPORARY_FAULT_FIELDS_PER_RECORD)

static ioa_3byte_t iec104_get_temporary_fault_field_ioa(
    uint32_t feeder_id,
    uint8_t  phase,
    uint8_t  fault_index,
    uint8_t  field_offset)
{
    if (feeder_id >= MAX_POWER_LINE_COUNT ||
        phase >= PHASE_MAX               ||
        fault_index >= TEMPORARY_FAULT_COUNT) {
        return (ioa_3byte_t){0};
    }

    uint32_t base_ioa = iec104_ioa_3byte_to_uint32(
        iec104_lines[feeder_id].temporary_fault);

    uint32_t ioa = base_ioa
    		     + (feeder_id * TEMPORARY_FAULT_IOAS_PER_PHASE * PHASE_MAX) // Her bes faz icin 60 IOA ayrilmis, fazlar sirayla gelir
                 + (phase      * TEMPORARY_FAULT_IOAS_PER_PHASE)
                 + (fault_index * TEMPORARY_FAULT_FIELDS_PER_RECORD)
                 + field_offset;

    return iec104_make_ioa_3byte(ioa);
}

ioa_3byte_t iec104_get_feeder_temporary_fault_base_ioa(uint32_t feeder_id, uint8_t phase)
{
    if (feeder_id >= MAX_POWER_LINE_COUNT || phase >= PHASE_MAX) {
        return (ioa_3byte_t){0};
    }

    uint32_t base_ioa = iec104_ioa_3byte_to_uint32(
        iec104_lines[feeder_id].temporary_fault);

    uint32_t ioa = base_ioa + (phase * TEMPORARY_FAULT_IOAS_PER_PHASE);

    return iec104_make_ioa_3byte(ioa);
}

ioa_3byte_t iec104_get_feeder_temporary_fault_ariza_akimi_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index)
{
    return iec104_get_temporary_fault_field_ioa(feeder_id, phase, fault_index, TEMPORARY_FAULT_FIELD_AKIM);
}

ioa_3byte_t iec104_get_feeder_temporary_fault_ariza_suresi_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index)
{
    return iec104_get_temporary_fault_field_ioa(feeder_id, phase, fault_index, TEMPORARY_FAULT_FIELD_SURE);
}

ioa_3byte_t iec104_get_feeder_temporary_fault_enerji_varyok_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index)
{
    return iec104_get_temporary_fault_field_ioa(feeder_id, phase, fault_index, TEMPORARY_FAULT_FIELD_ENERJI);
}

ioa_3byte_t iec104_get_feeder_temporary_fault_yuk_akimi_varyok_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index)
{
    return iec104_get_temporary_fault_field_ioa(feeder_id, phase, fault_index, TEMPORARY_FAULT_FIELD_YUK_AKIMI);
}
 
#define PERMANENT_FAULT_IOAS_PER_PHASE  (PERMANENT_FAULT_COUNT * PERMANENT_FAULT_FIELDS_PER_RECORD)

static ioa_3byte_t iec104_get_permanent_fault_field_ioa(
    uint32_t feeder_id,
    uint8_t  phase,
    uint8_t  fault_index,
    uint8_t  field_offset)
{
    if (feeder_id >= MAX_POWER_LINE_COUNT ||
        phase >= PHASE_MAX               ||
        fault_index >= PERMANENT_FAULT_COUNT) {
        return (ioa_3byte_t){0};
    }

    uint32_t base_ioa = iec104_ioa_3byte_to_uint32(
        iec104_lines[feeder_id].permanent_fault);

    uint32_t ioa = base_ioa
    		     + (feeder_id * PERMANENT_FAULT_IOAS_PER_PHASE * PHASE_MAX) // Her bes faz icin 60 IOA ayrilmis, fazlar sirayla gelir
                 + (phase      * PERMANENT_FAULT_IOAS_PER_PHASE)
                 + (fault_index * PERMANENT_FAULT_FIELDS_PER_RECORD)
                 + field_offset;

    return iec104_make_ioa_3byte(ioa);
}

ioa_3byte_t iec104_get_feeder_permanent_fault_base_ioa(uint32_t feeder_id, uint8_t phase)
{
    if (feeder_id >= MAX_POWER_LINE_COUNT || phase >= PHASE_MAX) {
        return (ioa_3byte_t){0};
    }

    uint32_t base_ioa = iec104_ioa_3byte_to_uint32(
        iec104_lines[feeder_id].permanent_fault);

    uint32_t ioa = base_ioa + (phase * PERMANENT_FAULT_IOAS_PER_PHASE);

    return iec104_make_ioa_3byte(ioa);
}

ioa_3byte_t iec104_get_feeder_permanent_fault_ariza_akimi_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index)
{
    return iec104_get_permanent_fault_field_ioa(feeder_id, phase, fault_index, PERMANENT_FAULT_FIELD_AKIM);
}

ioa_3byte_t iec104_get_feeder_permanent_fault_ariza_suresi_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index)
{
    return iec104_get_permanent_fault_field_ioa(feeder_id, phase, fault_index, PERMANENT_FAULT_FIELD_SURE);
}

ioa_3byte_t iec104_get_feeder_permanent_fault_enerji_varyok_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index)
{
    return iec104_get_permanent_fault_field_ioa(feeder_id, phase, fault_index, PERMANENT_FAULT_FIELD_ENERJI);
}

ioa_3byte_t iec104_get_feeder_permanent_fault_yuk_akimi_varyok_ioa(uint32_t feeder_id, uint8_t phase, uint8_t fault_index)
{
    return iec104_get_permanent_fault_field_ioa(feeder_id, phase, fault_index, PERMANENT_FAULT_FIELD_YUK_AKIMI);
}
 
