/*
 * iec104_legacy_fixture.c
 *
 *  Created on: Dec 08, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Uretimdeki libiec104 yigininin gercek RX/poll/tick girislerini Python
 * TCP testine acar. Yalniz tasima, saat ve cihaz verisi taklit edilir;
 * protokol, pencere, zamanlayici ve komut isleme uretim kodudur.
 */

#include "iec104_legacy_fixture.h"

#include "iec104.h"
#include "iec104_config.h"
#include "iec104_platform_fake.h"
#include "settings_fake.h"
#include "iec104_util.h"

#include <string.h>

/* iec104_process.c ile ayni cevrim: poll 100 ms, tick 1 s. */
#define TICK_PERIOD_MS          1000U
#define TX_QUEUE_COUNT          512U
#define TX_FRAME_MAX            255U
#define FIXTURE_LINE_COUNT      2U
#define LINE_IOA_BASE           1000U
#define LINE_IOA_STEP           100U
#define GROUP_IOA_STEP          10U

typedef struct
{
    uint8_t     frames[TX_QUEUE_COUNT][TX_FRAME_MAX];
    size_t      lengths[TX_QUEUE_COUNT];
    size_t      head;
    size_t      count;
    uint32_t    last_tick_ms;
    uint32_t    state;
    uint32_t    reboot_count;
    uint32_t    acked_events;
    uint8_t     relay_mask;
    uint8_t     din_mask;
    uint16_t    event_id;
} legacy_fixture_t;

static legacy_fixture_t fixture;
static iec104_config_t   legacy_config;

static int capture_frame(const uint8_t *data, uint16_t length)
{
    /* Uretimdeki TX tamponu gibi yalniz bos yer kalmadiginda reddeder. */
    if ((length == 0U) || (length > TX_FRAME_MAX) || (fixture.count == TX_QUEUE_COUNT))
    {
        return -1;
    }

    const size_t tail = (fixture.head + fixture.count) % TX_QUEUE_COUNT;
    (void)memcpy(fixture.frames[tail], data, length);
    fixture.lengths[tail] = length;
    fixture.count++;

    return 0;
}

static void handle_event(iec104_event_t event)
{
    if (event == IEC104_EVT_REQUEST_SOCKET_CLOSE) {
        fixture.state = IEC104_LEGACY_STATE_CLOSE_REQUESTED;
    } else if (event == IEC104_EVT_REBOOT_REQUESTED) {
        fixture.reboot_count++;
    } else {
        /* Ariza ve baglanti olaylari uygulama katmanina aittir. */
    }
}

/* Olcum degerleri sabit tutulur; Python tarafi bunlari bagimsiz bekler. */
static int read_current(uint32_t line_index, uint8_t phase, float *value,
                        qds_t *quality, cp56time2a_t *timestamp)
{
    *value     = (float)((line_index * GROUP_IOA_STEP) + phase) + 0.5F;
    *quality   = (qds_t){0};
    *timestamp = (cp56time2a_t){0};

    return 0;
}

static int read_flag(uint32_t line_index, uint8_t phase, siq_t *value,
                     cp56time2a_t *timestamp)
{
    *value     = (siq_t){0};
    value->spi = (uint8_t)((line_index + phase) & 0x01U);
    *timestamp = (cp56time2a_t){0};

    return 0;
}

static bool set_relay(uint8_t channel, bool on)
{
    const uint8_t mask = (uint8_t)(1U << channel);
    fixture.relay_mask = on ? (uint8_t)(fixture.relay_mask | mask) :
                              (uint8_t)(fixture.relay_mask & (uint8_t)~mask);

    return true;
}

static uint8_t read_din_states(void)
{
    return fixture.din_mask;
}

static void count_acked_event(uint16_t record_id)
{
    (void)record_id;
    fixture.acked_events++;
}

static bool configure_lines(void)
{
    for (uint32_t index = 0U; index < FIXTURE_LINE_COUNT; index++)
    {
        iec104_line_config_t line = {.in_use = 1U};

        for (uint8_t phase = 0U; phase < 3U; phase++)
        {
            const uint32_t base = LINE_IOA_BASE + (index * LINE_IOA_STEP) + phase;
            line.anlik_akim[phase]           = iec104_make_ioa_3byte(base);
            line.enerji_varyok[phase]        = iec104_make_ioa_3byte(base + GROUP_IOA_STEP);
            line.yuk_akimi_varyok[phase]     = iec104_make_ioa_3byte(base + (2U * GROUP_IOA_STEP));
            line.rf_haberlesme_varyok[phase] = iec104_make_ioa_3byte(base + (3U * GROUP_IOA_STEP));
        }

        settings_fake_iec104()->line[index] = line;
    }

    return true;
}

bool iec104_legacy_start(uint8_t k_max, uint8_t w_max, uint16_t t1_s,
                         uint16_t t2_s, uint16_t t3_s)
{
    static const iec104_local_io_config_t local_io = IEC104_LOCAL_IO_DEFAULTS;

    (void)memset(&fixture, 0, sizeof(fixture));
    fixture.state = IEC104_LEGACY_STATE_OPEN;
    mock_platform_reset();

    const iec104_io_t io = {
        .send                     = capture_frame,
        .on_event                 = handle_event,
        .get_anlik_akim           = read_current,
        .get_enerji_varyok        = read_flag,
        .get_yuk_akimi_varyok     = read_flag,
        .get_rf_haberlesme_varyok = read_flag,
        .set_relay                = set_relay,
        .get_din_states           = read_din_states,
    };
    legacy_config = (iec104_config_t){
        .common_address      = 1U,
        .originator_address  = 0U,
        .k_max               = k_max,
        .w_max               = w_max,
        .t0_max              = 30U,
        .t1_max              = t1_s,
        .t2_max              = t2_s,
        .t3_max              = t3_s,
        .sbo_execute_timeout = 10U,
    };

    iec104_init(&io, &legacy_config);

    return configure_lines() && iec104_apply_local_io(&local_io);
}

bool iec104_legacy_set_sbo(bool is_active)
{
    legacy_config.is_sbo_active = is_active ? 1U : 0U;

    return iec104_apply_config(&legacy_config);
}

size_t iec104_legacy_feed(const uint8_t *data, size_t length, uint32_t now_ms)
{
    size_t offset = 0U;

    mock_platform_set_tick(now_ms);
    /* Uretim RX callback'i uint16_t uzunluk alir; buyuk okumalar bolunur. */
    while (offset < length)
    {
        const size_t remaining = length - offset;
        const uint16_t chunk = (remaining > UINT16_MAX) ? UINT16_MAX : (uint16_t)remaining;
        iec104_data_received(&data[offset], chunk);
        offset += chunk;
    }

    return offset;
}

void iec104_legacy_poll(uint32_t now_ms)
{
    mock_platform_set_tick(now_ms);
    while ((uint32_t)(now_ms - fixture.last_tick_ms) >= TICK_PERIOD_MS)
    {
        fixture.last_tick_ms += TICK_PERIOD_MS;
        iec104_tick();
    }
    libiec104_poll();
}

size_t iec104_legacy_pop(uint8_t *data, size_t capacity)
{
    if ((fixture.count == 0U) || (capacity < fixture.lengths[fixture.head]))
    {
        return 0U;
    }

    const size_t length = fixture.lengths[fixture.head];
    (void)memcpy(data, fixture.frames[fixture.head], length);
    fixture.head = (fixture.head + 1U) % TX_QUEUE_COUNT;
    fixture.count--;

    return length;
}

void iec104_legacy_close(void)
{
    /* iec104_process_socket_closed_cb() ile ayni sira: yigin sifirlanir,
     * gonderilmemis TX verisi atilir. */
    iec104_reset();
    fixture.head  = 0U;
    fixture.count = 0U;
    fixture.state = IEC104_LEGACY_STATE_OPEN;
}

uint32_t iec104_legacy_state(void)
{
    return fixture.state;
}

uint32_t iec104_legacy_close_reason(void)
{
    return (uint32_t)iec104_get_close_reason();
}

uint32_t iec104_legacy_reboot_count(void)
{
    return fixture.reboot_count;
}

uint32_t iec104_legacy_clock_count(void)
{
    return mock_rtc_sync_count();
}

uint32_t iec104_legacy_relay_state(uint8_t channel)
{
    return (uint32_t)((fixture.relay_mask >> channel) & 0x01U);
}

bool iec104_legacy_emit_din(uint8_t channel, bool active)
{
    iec104_event_record_t record;

    (void)memset(&record, 0, sizeof(record));
    record.kind                = IEC104_EVENT_DIN_CHANGE;
    record.payload.din.channel = channel;
    record.payload.din.active  = active ? 1U : 0U;
    fixture.din_mask = active ? (uint8_t)(fixture.din_mask | (1U << channel)) :
                                (uint8_t)(fixture.din_mask & (uint8_t)~(1U << channel));
    fixture.event_id++;

    return iec104_emit_event_record_tracked(&record, fixture.event_id, count_acked_event);
}

uint32_t iec104_legacy_acked_events(void)
{
    return fixture.acked_events;
}

/*** end of file ***/
