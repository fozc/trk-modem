/*
 * iec104_process.c
 *
 *  Created on: Oct 26, 2025
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */
#define CSLOG_MODULE LOG_MOD_IEC104
#include "iec104_process.h"
/* HAL structs must be parsed before libiec104's legacy Init macro. */
#include "stm32u3xx_hal.h"
#include "iec104.h"
#include "iec104_config.h"
#include "app_nvram.h"
#include "bsp.h"
#include "contiki.h"
#include "contiki_process.h"
#include "gsm_engine.h"
#include "gsm_socket.h"
#include "breaker.h"
#include "rf.h"
#include "iec104_application.h"
#include "iec104_replay.h"
#include "iec104_elog.h"
#include "power_board_scp.h"
#include "digital_input.h"
#include "relay.h"

_Static_assert(DIN_CH_COUNT == IEC104_DIN_COUNT, "IEC104 DIN channel count");
_Static_assert(RELAY_CH_COUNT == IEC104_RELAY_COUNT, "IEC104 relay channel count");

static void din_changed(din_channel_t channel, bool active)
{
    iec104_report_din_change((uint8_t)channel, active, cp56time2a_now());
}

static bool set_relay(uint8_t channel, bool on)
{
    return relay_set((relay_channel_t)channel, on);
}

static iec104_config_t iec104_config = {0};
static iec104_local_io_config_t local_io_config = IEC104_LOCAL_IO_DEFAULTS;
/* Owned by the cooperative main context; no ISR access. */
static bool config_apply_pending = false;

/* Slot-based TX buffer: each slot = one TCP segment */
#define IEC104_TX_SLOT_SIZE    1024  /* MTU(1500) - IP/TCP headers(40) */
#define IEC104_TX_SLOT_COUNT   32

typedef struct {
    struct {
        uint8_t  data[IEC104_TX_SLOT_SIZE];
        uint16_t len;
    } slot[IEC104_TX_SLOT_COUNT];

    uint8_t  write_idx;     /* iec104_send() writes here */
    uint8_t  read_idx;      /* iec104_tx_process() reads here */
    uint16_t pending;       /* total bytes waiting across all slots */
} iec104_tx_buffer_t;

static iec104_tx_buffer_t tx = {0};

void tick_timer()
{
	iec104_tick();
}


static void tx_reset(void)
{
	for (uint8_t slot = 0; slot < IEC104_TX_SLOT_COUNT; slot++) {
		tx.slot[slot].len = 0;
	}

	tx.write_idx = 0;
	tx.read_idx = 0;
	tx.pending = 0;
}

/* GSM katmani zaten soket basina kopus nedeni kaydediyor; elog'a burada
 * eslenir (libiec104, gsm basliklarini gormez - katmanlama korunur). */
static iec104_elog_disc_reason_t map_disc_reason(void)
{
    /* Protokol nedeni GSM genel kapanma nedeninden once gelir. */
    switch (iec104_get_close_reason())
    {
        case IEC104_CLOSE_ACK_TIMEOUT: return IEC104_ELOG_DISC_ACK_TIMEOUT;
        case IEC104_CLOSE_TESTFR_TIMEOUT: return IEC104_ELOG_DISC_TESTFR_TIMEOUT;
        case IEC104_CLOSE_REPLY_TIMEOUT: return IEC104_ELOG_DISC_REPLY_TIMEOUT;
        case IEC104_CLOSE_INIT_TIMEOUT: return IEC104_ELOG_DISC_INIT_TIMEOUT;
        case IEC104_CLOSE_INVALID_ACK: return IEC104_ELOG_DISC_INVALID_ACK;
        case IEC104_CLOSE_SEQUENCE_ERROR: return IEC104_ELOG_DISC_SEQUENCE_ERROR;
        case IEC104_CLOSE_INVALID_FRAME: return IEC104_ELOG_DISC_INVALID_FRAME;
        case IEC104_CLOSE_RX_OVERFLOW: return IEC104_ELOG_DISC_RX_OVERFLOW;
        case IEC104_CLOSE_NOT_STARTED: return IEC104_ELOG_DISC_NOT_STARTED;
        case IEC104_CLOSE_REPLY_OVERLOAD: return IEC104_ELOG_DISC_REPLY_OVERLOAD;
        case IEC104_CLOSE_NONE:
        default:
            break;
    }

	const gsm_socket_stats_t *stats = gsm_socket_get_stats(IEC104_LISTENER_SOCKET);

	if (NULL == stats)
	{
		return IEC104_ELOG_DISC_UNKNOWN;
	}

	switch ((sock_disconnect_reason_t)stats->last_disconnect_reason)
	{
		case SOCK_DISC_NO_CARRIER:        return IEC104_ELOG_DISC_NO_CARRIER;
		case SOCK_DISC_FIRST_DATA_TIMEOUT:
		case SOCK_DISC_IDLE_TIMEOUT:
		case SOCK_DISC_TIMEOUT:           return IEC104_ELOG_DISC_CONN_TIMEOUT;
		case SOCK_DISC_MANUAL:            return IEC104_ELOG_DISC_LOCAL_CLOSE;
		case SOCK_DISC_SOCKET_CLOSED:     return IEC104_ELOG_DISC_SOCKET_CLOSED;
		default:                          return IEC104_ELOG_DISC_UNKNOWN;
	}
}

void iec104_process_socket_closed_cb(void)
{
	CCSLOG(XCOLOR_RED, "IEC104 Socket Closed\r\n");
	iec104_elog_disconnected(map_disc_reason());

	/* Uygulama katmanindan once: olay isleyici ariza sureclerini oldururken
	 * exithandler'lari ACT_TERM gondermeye calisir, hat kapali gorunmeli. */
	iec104_reset();

	iec104_application_event_handler(IEC104_EVT_SOCKET_CLOSED);
	tx_reset();
    iec104_process_apply_pending_config();
}

void iec104_process_apply_pending_config(void)
{
    if (config_apply_pending && iec104_apply_config(&iec104_config))
    {
        (void)iec104_apply_local_io(&local_io_config);
        config_apply_pending = false;
    }
}

void iec104_process_config_changed(void)
{
    const iec104_config_t *new_config = app_nvram_get_iec104_config();
    if ((NULL == new_config) ||
        (IEC104_T3_MIN_SECONDS > new_config->t3_max) ||
        (IEC104_T3_MAX_SECONDS < new_config->t3_max))
    {
        return;
    }
    iec104_config = *new_config;
    local_io_config = *app_nvram_get_ioa_io();
    config_apply_pending = true;
    /* No connected master: prepare the listener with the new settings. */
    const uint8_t socket_state = gsm_get_socket_state(IEC104_LISTENER_SOCKET);
    if ((SOCKET_CONNECTED != socket_state) &&
        (SOCKET_DATA_MODE != socket_state))
    {
        iec104_application_event_handler(IEC104_EVT_REQUEST_SOCKET_CLOSE);
    }
}

static void generate_dummy_test_data(void)
{
	/* 2026-03-11 12:23:47, Carsamba (dow=3) */
	const cp56time2a_t timestamp = cp56time2a_make(47000U, 23U, 12U, 11U, 3U, 3U, 26U);

	for(uint32_t line_idx = 0; line_idx < MAX_POWER_LINE_COUNT; line_idx++)
	{
		/* Tum fazlar tek yapida toplanip bir kez yazilir: breaker_set_feeder_data()
		 * yapinin tamamini kopyalar, faz basina yazmak digerlerini bozardi. */
		feeder_data_t dummy_feeder = {0};

		for(uint8_t phase = 0; phase < PHASE_MAX; phase++)
		{
			dummy_feeder.phase[phase].ariza_akimi = 0.5f + (float)(line_idx*10 + phase);
			dummy_feeder.phase[phase].ariza_suresi = 0.5f + (float)(line_idx*10 + phase);
			dummy_feeder.phase[phase].anlik_akim = 0.5f + (float)(line_idx*10 + phase);
			dummy_feeder.phase[phase].ariza_kalicimi = 1;
			dummy_feeder.phase[phase].enerji_varyok = 0;
			dummy_feeder.phase[phase].yuk_akimi_varyok = 1;
			dummy_feeder.phase[phase].rf_haberlesme_varyok = 0;

			dummy_feeder.phase[phase].tm_ariza_akimi = timestamp;
			dummy_feeder.phase[phase].tm_ariza_suresi = timestamp;
			dummy_feeder.phase[phase].tm_anlik_akim = timestamp;
			dummy_feeder.phase[phase].tm_ariza_kalicimi = timestamp;
			dummy_feeder.phase[phase].tm_enerji_varyok = timestamp;
			dummy_feeder.phase[phase].tm_yuk_akimi_varyok = timestamp;
			dummy_feeder.phase[phase].tm_rf_haberlesme_varyok = timestamp;
		}

		breaker_set_feeder_data(line_idx, &dummy_feeder);
	}
}


static int iec104_send(const uint8_t *data, uint16_t len)
{
    if (len == 0 || len > IEC104_TX_SLOT_SIZE) {
        CCSLOG(XCOLOR_RED, "IEC104 TX: invalid len %d\r\n", len);
        return -1;
    }

    CSLOG("[RTU -> SCADA][%d]: [", len);
    for (size_t i = 0; i < len; i++) {
        CSLOG_NODT("%02X ", data[i]);
    }
    CSLOG_NODT("]\r\n");

    /* Current slot has room? */
    if (tx.slot[tx.write_idx].len + len <= IEC104_TX_SLOT_SIZE) {
        memcpy(&tx.slot[tx.write_idx].data[tx.slot[tx.write_idx].len], data, len);
        tx.slot[tx.write_idx].len += len;
        tx.pending += len;
        return 0;
    }

    /* Current slot full - advance to next slot */
    uint8_t next = (uint8_t)((tx.write_idx + 1U) % IEC104_TX_SLOT_COUNT);

    if (tx.slot[next].len > 0) {
        CCSLOG(XCOLOR_RED, "IEC104 TX: all slots full! write=%d read=%d pending=%d\r\n",
               tx.write_idx, tx.read_idx, tx.pending);
        return -1;
    }

    tx.write_idx = next;
    memcpy(tx.slot[tx.write_idx].data, data, len);
    tx.slot[tx.write_idx].len = len;
    tx.pending += len;

    return 0;
}

void iec104_process_tx_buffer_dump(void)
{
    CSLOG("[TX BUFFER] pending=%d write=%d read=%d\r\n", tx.pending, tx.write_idx, tx.read_idx);
    for (uint8_t s = 0; s < IEC104_TX_SLOT_COUNT; s++) {
        CSLOG("  [SLOT %d][%d/%d]: [", s, tx.slot[s].len, IEC104_TX_SLOT_SIZE);
        for (uint16_t i = 0; i < tx.slot[s].len; i++) {
            CSLOG_NODT("%02X ", tx.slot[s].data[i]);
        }
        CSLOG_NODT("]\r\n");
    }
}

static void iec104_tx_process(void)
{
    if (tx.pending == 0) {
        return;
    }
    if (gsm_get_tx_state() != GSM_TX_READY) {
        return;
    }

    uint16_t send_len = tx.slot[tx.read_idx].len;
    if (send_len == 0 || send_len > IEC104_TX_SLOT_SIZE) {
        tx.slot[tx.read_idx].len = 0; /* discard corrupt slot */
        return;
    }

    if (gsm_send_to_socket(tx.slot[tx.read_idx].data, send_len, GSM_TX_DIR_IEC104_SOCKET, false, false) == 0)
    {
        CSLOG("[TX SLOT %d SENT][%d] pending=%d\r\n", tx.read_idx, send_len, tx.pending - send_len);

        tx.slot[tx.read_idx].len = 0;
        if (tx.pending >= send_len) {
            tx.pending -= send_len;
        } else {
            tx.pending = 0; /* recover from corrupt counter */
        }

        if (tx.read_idx != tx.write_idx) {
            tx.read_idx = (uint8_t)((tx.read_idx + 1U) % IEC104_TX_SLOT_COUNT);
        }
    }
}

void iec104_on_data(const uint8_t *data, uint16_t len, void *user)
{
    (void)user;

    //printf("Data Received (%d byte): %.*s\n", len, len, data);
    iec104_data_received(data, len);
}


 

static int read_anlik_akim(uint32_t line_index, uint8_t phase, float *value,
                           qds_t *quality, cp56time2a_t *timestamp)
{
    if ((NULL == value) || (NULL == quality) || (NULL == timestamp))
    {
        return -1;
    }
    *value = 0.0F;
    *quality = (qds_t){.invalid = 1U};
    *timestamp = (cp56time2a_t){.iv_bit = 1U};
    if ((MAX_POWER_LINE_COUNT <= line_index) || (PHASE_MAX <= phase))
    {
        return -1;
    }
    rf_phase_data_t data;

    if (rf_get_phase_data((size_t)line_index, (phase_id_t)phase,
                         HAL_GetTick(), &data) && data.has_live)
    {
        *value = data.current_valid ? data.live.current_amps : 0.0F;
        *timestamp = data.received_time;
        *quality = (qds_t){0};
        if (!data.current_valid || !data.is_online)
        {
            quality->invalid = 1U;
        }
        if (!data.is_online)
        {
            quality->not_topical = 1U;
        }
    }
    return 0;
}


static int read_rf_flag(uint32_t line_index, uint8_t phase,
                        uint8_t mask, siq_t *value, cp56time2a_t *timestamp)
{
    if ((NULL == value) || (NULL == timestamp))
    {
        return -1;
    }
    *value = (siq_t){.invalid = 1U};
    *timestamp = (cp56time2a_t){.iv_bit = 1U};
    if ((MAX_POWER_LINE_COUNT <= line_index) || (PHASE_MAX <= phase))
    {
        return -1;
    }
    rf_phase_data_t data;

    if (rf_get_phase_data((size_t)line_index, (phase_id_t)phase,
                         HAL_GetTick(), &data) && data.has_live)
    {
        *timestamp = data.received_time;
        *value = (siq_t){0};
        if (0U != (data.live.flags & mask))
        {
            value->spi = 1U;
        }
        if (data.uptime_stalled)
        {
            value->invalid = 1U;
        }
        if (!data.is_online)
        {
            value->invalid = 1U;
            value->not_topical = 1U;
        }
    }
    return 0;
}

static int read_enerji_varyok(uint32_t line_index, uint8_t phase,
                              siq_t *value, cp56time2a_t *timestamp)
{
    return read_rf_flag(line_index, phase, 1U, value, timestamp);
}

static int read_yuk_akimi_varyok(uint32_t line_index, uint8_t phase,
                                siq_t *value, cp56time2a_t *timestamp)
{
    return read_rf_flag(line_index, phase, 2U, value, timestamp);
}

static int read_rf_haberlesme_varyok(uint32_t line_index, uint8_t phase,
                                    siq_t *value, cp56time2a_t *timestamp)
{
    if ((NULL == value) || (NULL == timestamp))
    {
        return -1;
    }
    *value = (siq_t){.invalid = 1U};
    *timestamp = (cp56time2a_t){.iv_bit = 1U};
    if ((MAX_POWER_LINE_COUNT <= line_index) || (PHASE_MAX <= phase))
    {
        return -1;
    }
    rf_phase_data_t data;

    if (rf_get_phase_data((size_t)line_index, (phase_id_t)phase,
                         HAL_GetTick(), &data) && data.has_live)
    {
        *timestamp = data.received_time;
        *value = (siq_t){0};
        if (data.is_online)
        {
            value->spi = 1U;
        }
        else
        {
            value->not_topical = 1U;
        }
    }
    return 0;
}

static int read_trip_failed(uint32_t line_index, uint8_t phase,
                            siq_t *value, cp56time2a_t *timestamp)
{
    if ((NULL == value) || (NULL == timestamp) ||
        (MAX_POWER_LINE_COUNT <= line_index) || (PHASE_MAX <= phase))
    {
        return -1;
    }
    *value = (siq_t){.invalid = 1U};
    *timestamp = (cp56time2a_t){.iv_bit = 1U};
    rf_phase_data_t data;
    if (rf_get_phase_data(line_index, (phase_id_t)phase, HAL_GetTick(), &data))
    {
        *timestamp = data.has_live ? data.received_time : cp56time2a_now();
        *value = (siq_t){.spi = data.trip_failed,
                         .invalid = timestamp->iv_bit};
    }
    return 0;
}

/* Same battery alarm set as Modbus 50000; other power alarms are excluded. */
static int read_battery_warning(siq_t *value)
{
    if (NULL == value)
    {
        return -1;
    }
    power_board_snapshot_t power;
    *value = (siq_t){.invalid = 1U};
    if (power_board_get_snapshot(HAL_GetTick(), &power) &&
        power.has_summary &&
        (0U != (power.valid_fields & POWER_VALID_ALARMS)))
    {
        const uint32_t battery_alarms = (1UL << 0U) | (1UL << 2U) |
            (1UL << 3U) | (1UL << 4U) | (1UL << 5U) | (1UL << 7U) |
            (1UL << 8U) | (1UL << 18U) | (1UL << 20U);
        *value = (siq_t){.spi =
            (uint8_t)((power.active_alarms & battery_alarms) != 0U)};
    }
    return 0;
}

PROCESS(iec104_process, "iec104_process");
PROCESS_THREAD(iec104_process, ev, data)
{
    (void)data;
    (void)ev;

	static struct etimer timer;
	static struct timer  iec104_tick_timer;
	PROCESS_BEGIN();

	  iec104_init(&(iec104_io_t){
	      .send = iec104_send,
	    .on_event = iec104_application_event_handler,
	    .get_anlik_akim = read_anlik_akim,
	    .get_enerji_varyok = read_enerji_varyok,
	    .get_yuk_akimi_varyok = read_yuk_akimi_varyok,
	    .get_rf_haberlesme_varyok = read_rf_haberlesme_varyok,
        .get_trip_failed = read_trip_failed,
        .get_battery_warning = read_battery_warning,
        .set_relay = set_relay,
        .get_din_states = digital_input_get_all
	  },
	  &iec104_config);
    (void)iec104_apply_local_io(&local_io_config);

	etimer_set(&timer, 100);
	timer_set(&iec104_tick_timer, 1000);
	while (1)
	{
 		PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
 		etimer_restart(&timer);

 		if(timer_expired(&iec104_tick_timer))
 		{
 			tick_timer();
 			timer_reset(&iec104_tick_timer);
 		}

 		libiec104_poll();


 		iec104_tx_process();

	}

	PROCESS_END();
}


void iec104_process_init(void)
{
	iec104_config = *app_nvram_get_iec104_config();
    local_io_config = *app_nvram_get_ioa_io();
    digital_input_set_change_handler(din_changed);
	generate_dummy_test_data();
	iec104_application_init();

	process_start(&iec104_process, NULL);
}
