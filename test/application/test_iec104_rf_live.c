/*
 * test_iec104_rf_live.c
 *
 *  Created on: Oct 6, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Gercek RF onbellegi (rf.c) ile gercek IEC 104 istasyonunun birlikte calismasini sinar: RF canli verisinin
 * degeri, kalitesi ve alinma zamani SCADA'ya giden cercevelerde dogrulanir. Yalniz RF envanteri, olay gunlugu,
 * guc karti, dijital giris, role ve platform saati taklit edilir.
 */

#include "unity.h"
#include "iec104_station.h"
#include "iec104_config.h"
#include "iec104_frame.h"
#include "iec104_platform_fake.h"
#include "iec104_util.h"
#include "rf.h"
#include "mock_digital_input.h"
#include "mock_elog.h"
#include "mock_power_board_scp.h"
#include "mock_relay.h"
#include "mock_rf_inventory.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

TEST_SOURCE_FILE("rf.c")
TEST_SOURCE_FILE("iec104.c")
TEST_SOURCE_FILE("iec104_session.c")
TEST_SOURCE_FILE("iec104_frame.c")
TEST_SOURCE_FILE("iec104_asdu_builder.c")
TEST_SOURCE_FILE("iec104_platform_fake.c")
TEST_SOURCE_FILE("iec104_util.c")
TEST_SOURCE_FILE("cp56time2a.c")

#define MAX_TX_FRAMES       16U
#define MAX_FRAME_LEN       255U
#define STATION_ADDRESS     1U
#define START_TICK_MS       1000U
#define RF_SOURCE           5U      /* Fider 1, faz 1: istasyonda hat 0, faz 0. */

/* Hat 0'in nokta IOA'lari; her ailenin IOA'si taban + faz. */
#define CURRENT_IOA         3000U
#define ENERGY_IOA          3100U
#define LOAD_IOA            3200U
#define RF_IOA              3300U
#define TRIP_FAILED_IOA     3400U

/* Hattaki nesne yerlesimi: ilk nesne 12. baytta baslar; IOA 3 bayttir. */
#define FIRST_OBJECT_OFFSET 12U
#define VALUE_OFFSET        15U     /* M_ME_TF_1 kisa kayan noktali deger. */
#define QDS_OFFSET          19U     /* M_ME_TF_1 kalite bayti. */
#define CURRENT_TIME_OFFSET 20U     /* M_ME_TF_1 zaman etiketi. */
#define SIQ_OFFSET          15U     /* M_SP_TB_1 SIQ bayti. */
#define STATE_TIME_OFFSET   16U     /* M_SP_TB_1 zaman etiketi. */

/* RF canli verisindeki durum bitleri: enerji var ve yuk akimi var. */
#define LIVE_FLAG_ENERGY    0x01U
#define LIVE_FLAG_LOAD      0x02U

typedef struct
{
    uint8_t     frames[MAX_TX_FRAMES][MAX_FRAME_LEN];
    size_t      frame_count;
} transport_t;

/* SCADA'ya giden bir noktanin hattaki degerleri. */
typedef struct
{
    float       value;                          /* Yalniz akim. */
    uint8_t     quality;                        /* Akimda QDS, durumlarda SIQ bayti. */
    uint8_t     time[IEC104_CP56TIME2A_LEN];
} wire_point_t;

static transport_t  transport;
static rf_feeder_t  configured_feeder;

static const uint8_t startdt_act[] = {0x68U, 0x04U, 0x07U, 0x00U, 0x00U, 0x00U};

/* receipt() zamaninin hattaki bicimi: 59123 ms, 59. dakika, saat 23, ayin 5'i, 10. ay, 2026. */
static const uint8_t receipt_time[IEC104_CP56TIME2A_LEN] = {0xF3U, 0xE6U, 59U, 23U, 5U, 10U, 26U};
/* Gecersiz (IV=1) zaman etiketinin hattaki bicimi. */
static const uint8_t invalid_time[IEC104_CP56TIME2A_LEN] = {0x00U, 0x00U, 0x80U, 0x00U, 0x00U, 0x00U, 0x00U};

/* Sahte platformun hat deposu; nvram.h eklenirse Ceedling gercek nvram.c'yi baglar. */
breaker_t *nvram_get_breaker_rw(void);

/* rf.c'nin RF deposu bagimliliklari: yalniz hat 0 yapilandirilmistir. */
const rf_feeder_t *rf_store_get(feeder_id_t line)
{
    return (line == 0U) ? &configured_feeder : NULL;
}

bool rf_eui64_is_zero(const uint8_t eui[RF_EUI64_LEN])
{
    uint8_t combined = 0U;

    for (size_t i = 0U; i < RF_EUI64_LEN; i++) {
        combined |= eui[i];
    }

    return combined == 0U;
}

/* RF envanteri: yalniz kaynak 5 fider 1, faz 1'e baglidir. */
static bool binding(uint8_t source, rf_inventory_entry_t *out, int call_count)
{
    (void)call_count;
    if (source != RF_SOURCE) {
        return false;
    }

    *out = (rf_inventory_entry_t){ .feeder = 1U, .phase = 1U, .zone = 1U };
    (void)memcpy(out->eui64, configured_feeder.r_eui64, sizeof(out->eui64));

    return true;
}

static int send_frame(const uint8_t *data, uint16_t length)
{
    TEST_ASSERT_LESS_THAN_UINT(MAX_TX_FRAMES, transport.frame_count);
    TEST_ASSERT_LESS_OR_EQUAL_UINT(MAX_FRAME_LEN, length);
    (void)memcpy(transport.frames[transport.frame_count], data, length);
    transport.frame_count++;

    return 0;
}

static cp56time2a_t receipt(void)
{
    return (cp56time2a_t){ .milliseconds = 59123U, .minute = 59U, .hour = 23U, .day = 5U, .month = 10U,
                           .year = 26U };
}

/* RF canli paketini RTU'nun su anki tick'inde, verilen alinma zamaniyla isler. */
static void handle_live(const rf_scp_live_t *sample, const cp56time2a_t *received_time)
{
    TEST_ASSERT_TRUE(rf_handle_live(sample, bsp_get_tick(), received_time));
}

static void live(float amps, const cp56time2a_t *received_time)
{
    const rf_scp_live_t sample = { .source = RF_SOURCE, .seq = 1U, .uptime_sec = 10U, .current_amps = amps };

    handle_live(&sample, received_time);
}

static void advance_ms(uint32_t elapsed_ms)
{
    mock_platform_set_tick(bsp_get_tick() + elapsed_ms);
}

/*
 * Yeni bir oturumda verilen grup sorgusunu yapar ve ilk IOA'si first_ioa olan veri cercevesini dondurur. Her okuma
 * soket resetiyle baslar; boylece sira numaralari ve onay penceresi her seferinde sifirdan kurulur.
 */
static const uint8_t *interrogate(uint8_t qoi, uint8_t type_id, uint32_t first_ioa)
{
    uint8_t interrogation[] = {
        0x68U, 0x0EU, 0x00U, 0x00U, 0x00U, 0x00U, 100U, 0x01U, 0x06U, 0x00U, STATION_ADDRESS, 0x00U,
        0x00U, 0x00U, 0x00U, qoi
    };

    iec104_station_reset();
    iec104_station_receive(startdt_act, (uint16_t)sizeof(startdt_act));
    iec104_station_poll();
    transport.frame_count = 0U;
    iec104_station_receive(interrogation, (uint16_t)sizeof(interrogation));
    iec104_station_poll();

    for (size_t i = 0U; i < transport.frame_count; i++)
    {
        const uint8_t *frame = transport.frames[i];
        const uint32_t ioa   = (uint32_t)frame[FIRST_OBJECT_OFFSET] |
                               ((uint32_t)frame[FIRST_OBJECT_OFFSET + 1U] << 8U) |
                               ((uint32_t)frame[FIRST_OBJECT_OFFSET + 2U] << 16U);

        if ((frame[6] == type_id) && (frame[8] == qoi) && (ioa == first_ioa)) {
            return frame;
        }
    }

    TEST_FAIL_MESSAGE("Beklenen veri cercevesi gonderilmedi");

    return NULL;
}

/* Hat 0, faz 0'in anlik akimi: grup 1 sorgusunda M_ME_TF_1 olarak giden ilk nesne. */
static wire_point_t read_current(void)
{
    const uint8_t *frame = interrogate(IEC104_FRAME_QOI_GROUP_1, IEC104_ASDU_TYPE_M_ME_TF_1, CURRENT_IOA);
    wire_point_t   point = { .quality = frame[QDS_OFFSET] };

    (void)memcpy(&point.value, &frame[VALUE_OFFSET], sizeof(point.value));
    (void)memcpy(point.time, &frame[CURRENT_TIME_OFFSET], sizeof(point.time));

    return point;
}

/* Hat 0, faz 0'in durum noktasi: grup 2 sorgusunda ilk IOA'si first_ioa olan M_SP_TB_1'in ilk nesnesi. */
static wire_point_t read_state(uint32_t first_ioa)
{
    const uint8_t *frame = interrogate(IEC104_FRAME_QOI_GROUP_2, IEC104_ASDU_TYPE_M_SP_TB_1, first_ioa);
    wire_point_t   point = { .quality = frame[SIQ_OFFSET] };

    (void)memcpy(point.time, &frame[STATE_TIME_OFFSET], sizeof(point.time));

    return point;
}

/* Hat 0'i kullanima alir; aileler taban + faz IOA'lariyla yapilandirilir. */
static void use_line_0(void)
{
    power_line_t *line = &nvram_get_breaker_rw()->line[0];

    (void)memset(&line->iec104, 0, sizeof(line->iec104));
    line->iec104.in_use = 1U;
    for (uint32_t phase = 0U; phase < (uint32_t)PHASE_MAX; phase++)
    {
        line->iec104.anlik_akim[phase]           = iec104_make_ioa_3byte(CURRENT_IOA + phase);
        line->iec104.enerji_varyok[phase]        = iec104_make_ioa_3byte(ENERGY_IOA + phase);
        line->iec104.yuk_akimi_varyok[phase]     = iec104_make_ioa_3byte(LOAD_IOA + phase);
        line->iec104.rf_haberlesme_varyok[phase] = iec104_make_ioa_3byte(RF_IOA + phase);
        line->iec104.trip_failed[phase]          = iec104_make_ioa_3byte(TRIP_FAILED_IOA + phase);
    }
}

void setUp(void)
{
    const iec104_config_t config = {
        .t1_max              = 15U,
        .t2_max              = 10U,
        .t3_max              = IEC104_T3_DEFAULT_SECONDS,
        .k_max               = 12U,
        .w_max               = 8U,
        .sbo_execute_timeout = 30U,
        .originator_address  = 1U,
        .common_address      = STATION_ADDRESS
    };
    const iec104_station_io_t io = { .send = send_frame };

    mock_platform_reset();
    mock_platform_set_tick(START_TICK_MS);
    (void)memset(&transport, 0, sizeof(transport));
    power_board_get_snapshot_IgnoreAndReturn(false);
    digital_input_get_all_IgnoreAndReturn(0U);

    (void)memset(&configured_feeder, 0, sizeof(configured_feeder));
    configured_feeder.in_use          = true;
    configured_feeder.config.fider_id = 1U;
    configured_feeder.r_eui64[0]      = 0x11U;
    rf_init();
    rf_inventory_get_binding_StubWithCallback(binding);

    use_line_0();
    iec104_station_init(&io, &config);
    /* Urunun acilisindaki gibi: harita istasyon kurulduktan sonra verilir (iec104_process.c). */
    TEST_ASSERT_TRUE(iec104_station_set_io_map(&(iec104_local_io_config_t)IEC104_LOCAL_IO_DEFAULTS));
}

void tearDown(void)
{
}

/**
 * @brief Akim ve RF haberlesme noktasi, gec okunsa da RTU'nun kaydettigi alinma zamanini tasir.
 * On kosul: Hat 0 faz 0 icin 1.25 A canli veri alindi.
 * Yontem:   5 s sonra grup 1 ve grup 2 sorgusu yap.
 * Beklenen: Akim 1.25 A, QDS 0, zaman alinma zamani; RF haberlesme SIQ 0x01 ve ayni zaman.
 * Kaynak:   rf.h: received_time RTU'nun kabul zamanidir. Eski read_anlik_akim() ve read_rf_haberlesme_varyok().
 */
void test_current_uses_saved_receive_time_even_when_read_much_later(void)
{
    const cp56time2a_t received = receipt();

    live(1.25f, &received);
    advance_ms(5000U);

    const wire_point_t current = read_current();
    const wire_point_t link    = read_state(RF_IOA);

    TEST_ASSERT_EQUAL_FLOAT(1.25f, current.value);
    TEST_ASSERT_EQUAL_HEX8(0x00U, current.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(receipt_time, current.time, sizeof(receipt_time));
    TEST_ASSERT_EQUAL_HEX8(0x01U, link.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(receipt_time, link.time, sizeof(receipt_time));
}

/**
 * @brief Eskiyen akim IV ve NT alir, RF haberlesme yalniz NT alir; ikisi de alinma zamanini korur.
 * On kosul: 1.25 A canli veri alindi.
 * Yontem:   30 s (RF canli zaman asimi) sonra grup 1 ve grup 2 sorgusu yap.
 * Beklenen: Akim 1.25 A, QDS 0xC0, alinma zamani; RF haberlesme SIQ 0x40 (deger 0, NT, IV degil), alinma zamani.
 * Kaynak:   Eski read_anlik_akim(): cevrim disi IV ve NT. Eski read_rf_haberlesme_varyok(): cevrim disi yalniz NT.
 */
void test_stale_current_and_rf_link_keep_receive_time_and_quality(void)
{
    const cp56time2a_t received = receipt();

    live(1.25f, &received);
    advance_ms(30000U);

    const wire_point_t current = read_current();
    const wire_point_t link    = read_state(RF_IOA);

    TEST_ASSERT_EQUAL_FLOAT(1.25f, current.value);
    TEST_ASSERT_EQUAL_HEX8(0xC0U, current.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(receipt_time, current.time, sizeof(receipt_time));
    TEST_ASSERT_EQUAL_HEX8(0x40U, link.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(receipt_time, link.time, sizeof(receipt_time));
}

/**
 * @brief Alinma saati bilinmiyorsa (IV zaman) gecerli olcum gecersiz sayilmaz.
 * On kosul: 1.25 A canli veri alinma zamani olmadan (NULL) islendi.
 * Yontem:   Grup 1 sorgusu yap.
 * Beklenen: Akim 1.25 A, QDS 0; zaman etiketi IV=1.
 * Kaynak:   rf.h: NULL received_time bilinmeyen saattir (IV=1). Eski read_anlik_akim() kaliteyi zamandan ayirir.
 */
void test_unknown_receive_clock_does_not_invalidate_a_good_measurement(void)
{
    live(1.25f, NULL);

    const wire_point_t current = read_current();

    TEST_ASSERT_EQUAL_FLOAT(1.25f, current.value);
    TEST_ASSERT_EQUAL_HEX8(0x00U, current.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(invalid_time, current.time, sizeof(invalid_time));
}

/**
 * @brief Gecersiz olcum akimi 0 ve IV yapar; taze RF haberlesme noktasi gecerli kalir.
 * On kosul: -1 A (gecersiz olcum) canli veri alindi.
 * Yontem:   Grup 1 ve grup 2 sorgusu yap.
 * Beklenen: Akim 0 A, QDS 0x80, alinma zamani; RF haberlesme SIQ 0x01.
 * Kaynak:   Eski read_anlik_akim(): deger current_valid ? amps : 0, IV !current_valid. rf.c: negatif akim gecersiz.
 */
void test_invalid_measurement_keeps_fresh_rf_link_valid(void)
{
    const cp56time2a_t received = receipt();

    live(-1.0f, &received);

    const wire_point_t current = read_current();
    const wire_point_t link    = read_state(RF_IOA);

    TEST_ASSERT_EQUAL_FLOAT(0.0f, current.value);
    TEST_ASSERT_EQUAL_HEX8(0x80U, current.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(receipt_time, current.time, sizeof(receipt_time));
    TEST_ASSERT_EQUAL_HEX8(0x01U, link.quality);
}

/**
 * @brief RF kaynagindan veri gelmemisse hicbir aile sahte veri raporlamaz.
 * On kosul: Hat 0 yapilandirildi, RF canli verisi hic alinmadi.
 * Yontem:   Grup 1 ve grup 2 sorgusu yap.
 * Beklenen: Akim 0 A, QDS 0x80, IV zaman. Enerji, yuk akimi, RF haberlesme ve acma basarisiz SIQ 0x80, IV zaman.
 * Kaynak:   Eski read_anlik_akim(), read_rf_flag(), read_rf_haberlesme_varyok() ve read_trip_failed(): veri
 *           yoksa IV kalite ve IV zaman.
 */
void test_missing_source_never_reports_dummy_data(void)
{
    const uint32_t     state_ioas[] = {ENERGY_IOA, LOAD_IOA, RF_IOA, TRIP_FAILED_IOA};
    const wire_point_t current      = read_current();

    TEST_ASSERT_EQUAL_FLOAT(0.0f, current.value);
    TEST_ASSERT_EQUAL_HEX8(0x80U, current.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(invalid_time, current.time, sizeof(invalid_time));

    for (size_t i = 0U; i < (sizeof(state_ioas) / sizeof(state_ioas[0])); i++)
    {
        const wire_point_t state = read_state(state_ioas[i]);

        TEST_ASSERT_EQUAL_HEX8(0x80U, state.quality);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(invalid_time, state.time, sizeof(invalid_time));
    }
}

/**
 * @brief Enerji noktasi canli verideki enerji bayragini kullanir ve eskidiginde alinma zamanini korur.
 * On kosul: Bayrak 0x01 (enerji var) ile canli veri alindi.
 * Yontem:   Grup 2 sorgusu; 30 s sonra yeniden; sonra bayrak 0x80 ve ilerleyen uptime ile yeni veri ve sorgu.
 * Beklenen: Once SIQ 0x01 alinma zamaniyla; eskiyince SIQ 0xC1 (IV, NT) ayni zamanla; yeni veride SIQ 0x00.
 * Kaynak:   Eski read_rf_flag(..., 1U): deger bayrak biti, cevrim disi IV ve NT.
 */
void test_energy_uses_live_flag_and_keeps_receive_time_when_stale(void)
{
    const cp56time2a_t received = receipt();
    rf_scp_live_t      sample   = {
        .source = RF_SOURCE, .seq = 1U, .uptime_sec = 10U, .current_amps = 1.25f, .flags = LIVE_FLAG_ENERGY
    };

    handle_live(&sample, &received);
    wire_point_t energy = read_state(ENERGY_IOA);

    TEST_ASSERT_EQUAL_HEX8(0x01U, energy.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(receipt_time, energy.time, sizeof(receipt_time));

    advance_ms(30000U);
    energy = read_state(ENERGY_IOA);

    TEST_ASSERT_EQUAL_HEX8(0xC1U, energy.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(receipt_time, energy.time, sizeof(receipt_time));

    sample.flags = 0x80U;
    sample.uptime_sec++;
    handle_live(&sample, &received);
    energy = read_state(ENERGY_IOA);

    TEST_ASSERT_EQUAL_HEX8(0x00U, energy.quality);
}

/**
 * @brief Yuk akimi noktasi enerji bayragindan ve olculen akimdan bagimsiz olarak yuk bayragini kullanir.
 * On kosul: Henuz canli veri yok.
 * Yontem:   Grup 2 sorgusu; bayrak 0x02 ve -1 A ile veri al ve sorgula; 30 s sonra sorgula; bayrak 0x01 ve 100 A
 *           ile yeni veri al ve sorgula.
 * Beklenen: Veri yokken SIQ 0x80. Bayrak 0x02 ile yuk SIQ 0x01 (alinma zamani), enerji SIQ 0x00. Eskiyince yuk
 *           SIQ 0xC1. Bayrak 0x01 ve 100 A ile yuk SIQ 0x00.
 * Kaynak:   Eski read_rf_flag(..., 2U): yuk akimi bayrak bit 1'dir; akim olcumunun gecerliligi kullanilmaz.
 */
void test_load_uses_mh_flag_independently_of_energy_and_rms(void)
{
    const cp56time2a_t received = receipt();
    rf_scp_live_t      sample   = {
        .source = RF_SOURCE, .seq = 1U, .uptime_sec = 10U, .current_amps = -1.0f, .flags = LIVE_FLAG_LOAD
    };

    TEST_ASSERT_EQUAL_HEX8(0x80U, read_state(LOAD_IOA).quality);

    handle_live(&sample, &received);
    const wire_point_t load = read_state(LOAD_IOA);

    TEST_ASSERT_EQUAL_HEX8(0x01U, load.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(receipt_time, load.time, sizeof(receipt_time));
    TEST_ASSERT_EQUAL_HEX8(0x00U, read_state(ENERGY_IOA).quality);

    advance_ms(30000U);
    TEST_ASSERT_EQUAL_HEX8(0xC1U, read_state(LOAD_IOA).quality);

    sample.current_amps = 100.0f;
    sample.flags        = LIVE_FLAG_ENERGY;
    sample.uptime_sec++;
    handle_live(&sample, &received);

    TEST_ASSERT_EQUAL_HEX8(0x00U, read_state(LOAD_IOA).quality);
}

/**
 * @brief Duraksayan uptime akim, enerji ve yuk akimini gecersiz yapar; RF haberlesme ve acma basarisiz etkilenmez.
 * FSM hatasi tek basina olcumu gecersiz yapmaz.
 * On kosul: Bayrak 0x03 ve fsm_error ile canli veri alindi.
 * Yontem:   Grup 1 sorgusu; 5 s sonra ayni uptime ile ayni veri ve grup 1, grup 2 sorgulari; sonra uptime ilerler.
 * Beklenen: Ilk akim QDS 0. Duraksayinca akim QDS 0x80 (NT yok), enerji ve yuk SIQ 0x81, RF SIQ 0x01, acma
 *           basarisiz SIQ 0x00 alinma zamaniyla. Uptime ilerleyince akim QDS 0.
 * Kaynak:   rf.c: uptime_stalled current_valid'i kapatir. Eski read_rf_flag(): uptime_stalled IV. Eski
 *           read_rf_haberlesme_varyok() ve read_trip_failed() uptime_stalled kullanmaz.
 */
void test_stalled_uptime_invalidates_measurements_but_fsm_error_does_not(void)
{
    const cp56time2a_t received = receipt();
    rf_scp_live_t      sample   = {
        .source = RF_SOURCE, .seq = 1U, .uptime_sec = 10U, .current_amps = 1.25f,
        .flags = LIVE_FLAG_ENERGY | LIVE_FLAG_LOAD, .fsm_error = true
    };

    handle_live(&sample, &received);
    TEST_ASSERT_EQUAL_HEX8(0x00U, read_current().quality);

    advance_ms(5000U);
    handle_live(&sample, &received);

    const wire_point_t trip_failed = read_state(TRIP_FAILED_IOA);

    TEST_ASSERT_EQUAL_HEX8(0x80U, read_current().quality);
    TEST_ASSERT_EQUAL_HEX8(0x81U, read_state(ENERGY_IOA).quality);
    TEST_ASSERT_EQUAL_HEX8(0x81U, read_state(LOAD_IOA).quality);
    TEST_ASSERT_EQUAL_HEX8(0x01U, read_state(RF_IOA).quality);
    TEST_ASSERT_EQUAL_HEX8(0x00U, trip_failed.quality);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(receipt_time, trip_failed.time, sizeof(receipt_time));

    sample.uptime_sec++;
    handle_live(&sample, &received);
    TEST_ASSERT_EQUAL_HEX8(0x00U, read_current().quality);
}

/*** end of file ***/
