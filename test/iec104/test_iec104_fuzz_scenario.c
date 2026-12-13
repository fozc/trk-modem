/*
 * test_iec104_fuzz_scenario.c
 *
 *  Created on: Dec 08, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Uretimdeki libiec104 RX yolunu sabit tohumlu bozuk akislarla sinar.
 * GSM'den gelen bayt akisi guvenilmez dis girdidir; parser'in tampon
 * sinirlarini korumasi ve her oturum hatasindan sonra toparlanmasi gerekir.
 */

#include "unity.h"

#include "iec104.h"
#include "iec104_config.h"
#include "iec104_platform_fake.h"
#include "settings_fake.h"
#include "iec104_types.h"
#include "iec104_util.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

TEST_SOURCE_FILE("iec104_platform_fake.c")
TEST_SOURCE_FILE("settings_fake.c")
TEST_SOURCE_FILE("iec104_config.c")
TEST_SOURCE_FILE("iec104_util.c")
TEST_SOURCE_FILE("cp56time2a.c")

/* Akis sayisi ve uzunlugu tek host kosusunda birkac saniyeyi asmayacak
 * sekilde secildi; tohumlar sabit oldugundan hata birebir tekrarlanir. */
#define STREAM_COUNT            1500U
#define MAX_STREAM_LEN          600U
#define MAX_CHUNK_LEN           96U
#define TX_FRAME_MAX            255U
#define APCI_START              0x68U
#define COMMON_ADDRESS          1U
#define COT_ACTIVATION          6U
#define COT_ACTIVATION_CON      7U
#define COT_ACTIVATION_TERM     10U
#define QOI_GROUP_1             21U
#define LCG_MULTIPLIER          1664525U
#define LCG_INCREMENT           1013904223U

static uint32_t rng_state;
static uint32_t tx_frame_count;
static uint32_t close_request_count;
static bool     has_close_request;
static uint16_t expected_ns;
static bool     has_ns_gap;
static uint8_t  last_frame[TX_FRAME_MAX];
static uint16_t last_frame_len;
static bool     saw_gi_con;
static bool     saw_gi_term;
/* Hata aninda debugger'da okunur; basarida UINT32_MAX kalir. */
static uint32_t failed_stream = UINT32_MAX;

static uint32_t next_random(void)
{
    rng_state = (rng_state * LCG_MULTIPLIER) + LCG_INCREMENT;
    return rng_state >> 8U;
}

static uint8_t random_byte(void)
{
    return (uint8_t)(next_random() & 0xFFU);
}

/* Uretimdeki TX tamponu gibi her APDU'yu kabul eder ve cerceve sozlesmesini
 * denetler: baslangic bayti, uzunluk alani ve oturum ici kesintisiz N(S). */
static int capture_send(const uint8_t *data, uint16_t length)
{
    TEST_ASSERT_NOT_NULL(data);
    TEST_ASSERT_TRUE_MESSAGE(length >= 6U, "APDU shorter than APCI");
    TEST_ASSERT_TRUE_MESSAGE(length <= TX_FRAME_MAX, "APDU longer than 255 bytes");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(APCI_START, data[0], "Bad start byte");
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(length, (uint16_t)(data[1] + 2U), "Length field mismatch");

    if ((data[2] & 0x01U) == 0U)
    {
        const uint16_t ns = (uint16_t)((((uint32_t)data[3] << 7U) | ((uint32_t)data[2] >> 1U)) & 0x7FFFU);
        has_ns_gap = has_ns_gap || (ns != expected_ns);
        expected_ns = (uint16_t)((ns + 1U) & 0x7FFFU);
        if ((length >= 16U) && (data[6] == C_IC_NA_1) && (data[15] == QOI_GROUP_1))
        {
            saw_gi_con  = saw_gi_con || ((data[8] & 0x7FU) == COT_ACTIVATION_CON);
            saw_gi_term = saw_gi_term || ((data[8] & 0x7FU) == COT_ACTIVATION_TERM);
        }
    }

    (void)memcpy(last_frame, data, length);
    last_frame_len = length;
    tx_frame_count++;

    return 0;
}

static void capture_event(iec104_event_t event)
{
    if (event == IEC104_EVT_REQUEST_SOCKET_CLOSE) {
        has_close_request = true;
        close_request_count++;
    }
}

static int read_measured(uint32_t line_index, uint8_t phase, float *value,
                         qds_t *quality, cp56time2a_t *timestamp)
{
    *value     = (float)(line_index + phase);
    *quality   = (qds_t){0};
    *timestamp = (cp56time2a_t){0};

    return 0;
}

static int read_state(uint32_t line_index, uint8_t phase, siq_t *value,
                      cp56time2a_t *timestamp)
{
    *value     = (siq_t){0};
    value->spi = (uint8_t)((line_index + phase) & 0x01U);
    *timestamp = (cp56time2a_t){0};

    return 0;
}

static bool accept_relay(uint8_t channel, bool on)
{
    (void)channel;
    (void)on;

    return true;
}

static uint8_t read_din(void)
{
    return 0x05U;
}

static const iec104_io_t fuzz_io = {
    .send                     = capture_send,
    .on_event                 = capture_event,
    .get_anlik_akim           = read_measured,
    .get_enerji_varyok        = read_state,
    .get_yuk_akimi_varyok     = read_state,
    .get_rf_haberlesme_varyok = read_state,
    .get_trip_failed          = read_state,
    .set_relay                = accept_relay,
    .get_din_states           = read_din,
};

/* Uretimdeki soket kapanisini taklit eder: oturum sifirlanir, N(S) 0'dan baslar. */
static void reset_session(void)
{
    iec104_reset();
    has_close_request = false;
    expected_ns       = 0U;
}

static void start_stack(uint8_t k_max, uint8_t w_max)
{
    static const iec104_local_io_config_t local_io = IEC104_LOCAL_IO_DEFAULTS;
    const iec104_config_t config = {
        .common_address = COMMON_ADDRESS, .k_max = k_max, .w_max = w_max,
        .t0_max = 30U, .t1_max = 15U, .t2_max = 10U, .t3_max = 20U,
        .sbo_execute_timeout = 2U,
    };

    mock_platform_reset();
    for (uint8_t feeder = 0U; feeder < MAX_POWER_LINE_COUNT; feeder++) {
        mock_breaker_set_line_in_use(feeder, true);
    }
    tx_frame_count      = 0U;
    close_request_count = 0U;
    has_ns_gap          = false;
    iec104_init(&fuzz_io, &config);
    TEST_ASSERT_TRUE(iec104_apply_local_io(&local_io));
    reset_session();
}

static void feed(const uint8_t *data, uint16_t length)
{
    iec104_data_received(data, length);
    libiec104_poll();
}

/* Akis birimleri. Sirali I-frame, o anki N(S)/N(R) ile uretildiginden
 * sira denetimini gecip ASDU dogrulama ve komut islemcilerine ulasir. */
typedef enum
{
    UNIT_RANDOM_BYTES = 0,
    UNIT_APCI,
    UNIT_SEQUENCED_ASDU,
    UNIT_RANDOM_ASDU,
    UNIT_ACK,
    UNIT_KIND_COUNT
} unit_kind_t;

static uint16_t build_apci(uint8_t *out)
{
    static const uint8_t controls[] = {0x07U, 0x13U, 0x43U, 0x83U, 0x0BU, 0x23U, 0x01U, 0xFFU};

    out[0] = APCI_START;
    out[1] = 4U;
    out[2] = controls[next_random() % sizeof(controls)];
    out[3] = (uint8_t)((next_random() % 4U) == 0U ? random_byte() : 0U);
    out[4] = random_byte();
    out[5] = random_byte();

    return 6U;
}

static uint16_t build_ack(uint8_t *out)
{
    const uint16_t ack = iec104_get_send_sn();

    out[0] = APCI_START;
    out[1] = 4U;
    out[2] = 0x01U;
    out[3] = 0U;
    out[4] = (uint8_t)(ack << 1U);
    out[5] = (uint8_t)(ack >> 7U);

    return 6U;
}

/* ASDU alanlari cogunlukla gecerli, arada bir rastgele secilir; boylece hem
 * kabul hem de her olumsuz onay dali calisir. */
static uint16_t build_asdu(uint8_t *out, bool is_sequenced)
{
    static const uint8_t types[] = {C_IC_NA_1, C_CS_NA_1, C_RP_NA_1, C_SC_NA_1,
                                    C_TS_TA_1, C_DC_NA_1, M_SP_NA_1, 0U, 0xFFU};
    static const uint8_t body_lengths[] = {4U, 10U, 6U, 4U, 12U, 4U, 4U, 1U, 0U};
    const size_t type_index = next_random() % sizeof(types);
    uint8_t body_len = body_lengths[type_index];

    if ((next_random() % 4U) == 0U) {
        body_len = (uint8_t)(next_random() % 40U);
    }
    const uint8_t apdu_len = (uint8_t)(4U + 6U + body_len);
    const uint16_t ns = is_sequenced ? iec104_get_receive_sn() : (uint16_t)(next_random() & 0x7FFFU);
    const uint16_t nr = is_sequenced ? iec104_get_send_sn() : (uint16_t)(next_random() & 0x7FFFU);

    out[0] = APCI_START;
    out[1] = apdu_len;
    out[2] = (uint8_t)(ns << 1U);
    out[3] = (uint8_t)(ns >> 7U);
    out[4] = (uint8_t)(nr << 1U);
    out[5] = (uint8_t)(nr >> 7U);
    out[6] = types[type_index];
    out[7] = (uint8_t)((next_random() % 4U) == 0U ? random_byte() : 1U);
    out[8] = (uint8_t)((next_random() % 3U) == 0U ? random_byte() : COT_ACTIVATION);
    out[9] = random_byte();
    out[10] = (uint8_t)((next_random() % 4U) == 0U ? random_byte() : COMMON_ADDRESS);
    out[11] = (uint8_t)((next_random() % 8U) == 0U ? 0xFFU : 0U);
    for (uint16_t index = 12U; index < (uint16_t)(apdu_len + 2U); index++) {
        out[index] = ((next_random() % 2U) == 0U) ? random_byte() : 0U;
    }
    if (body_len >= 4U)
    {
        /* Gecerli komut degerleri: QOI 20-24, QRP 1-2, SCO secim/yurutme. */
        static const uint8_t qualifiers[] = {20U, 21U, 22U, 23U, 24U, 1U, 2U, 0x81U, 0x01U};
        out[15] = qualifiers[next_random() % sizeof(qualifiers)];
    }

    return (uint16_t)(apdu_len + 2U);
}

static uint16_t build_unit(uint8_t *out)
{
    switch ((unit_kind_t)(next_random() % (uint32_t)UNIT_KIND_COUNT))
    {
        case UNIT_RANDOM_BYTES:
        {
            const uint16_t count = (uint16_t)(1U + (next_random() % 40U));
            for (uint16_t index = 0U; index < count; index++) {
                out[index] = random_byte();
            }
            return count;
        }
        case UNIT_APCI:
            return build_apci(out);
        case UNIT_SEQUENCED_ASDU:
            return build_asdu(out, true);
        case UNIT_RANDOM_ASDU:
            return build_asdu(out, false);
        case UNIT_ACK:
            return build_ack(out);
        default:
            return 0U;
    }
}

/* Her birim o anki oturum durumuyla uretilir ve rastgele parcalara bolunerek
 * uretimdeki GSM alim callback'leri gibi verilir; arada saniye tick'leri
 * calisir. Kapanis istenince uretimdeki gibi oturum sifirlanir ve cogu
 * zaman STARTDT ile yeniden baslatilir. */
static void feed_stream(void)
{
    static const uint8_t startdt[] = {APCI_START, 4U, 0x07U, 0U, 0U, 0U};
    static uint8_t unit[TX_FRAME_MAX + 48U];
    uint16_t total = 0U;

    while (total < MAX_STREAM_LEN)
    {
        const uint16_t length = build_unit(unit);
        uint16_t offset = 0U;

        while (offset < length)
        {
            uint16_t chunk = (uint16_t)(1U + (next_random() % MAX_CHUNK_LEN));
            if (chunk > (length - offset)) {
                chunk = (uint16_t)(length - offset);
            }
            feed(&unit[offset], chunk);
            offset = (uint16_t)(offset + chunk);
        }
        total = (uint16_t)(total + length);
        if ((next_random() % 8U) == 0U) {
            iec104_tick();
            libiec104_poll();
        }
        if (has_close_request)
        {
            reset_session();
            if ((next_random() % 4U) != 0U) {
                feed(startdt, sizeof(startdt));
            }
        }
    }
}

/* Gecerli STARTDT, ACK ve GI21 ile yiginin calisir durumda oldugunu dogrular. */
static void assert_stack_recovers(uint32_t stream_index)
{
    static const uint8_t startdt[] = {APCI_START, 4U, 0x07U, 0U, 0U, 0U};
    uint8_t gi[16] = {APCI_START, 0x0EU, 0U, 0U, 0U, 0U, C_IC_NA_1, 1U, COT_ACTIVATION,
                      0U, COMMON_ADDRESS, 0U, 0U, 0U, 0U, QOI_GROUP_1};
    reset_session();
    feed(startdt, sizeof(startdt));
    const uint16_t receive_seq = iec104_get_send_sn();
    gi[4] = (uint8_t)(receive_seq << 1U);
    gi[5] = (uint8_t)(receive_seq >> 7U);
    saw_gi_con  = false;
    saw_gi_term = false;
    feed(gi, sizeof(gi));
    for (uint32_t round = 0U; (round < 64U) && !saw_gi_term; round++)
    {
        /* Pencere dolmasin diye her turda gonderilenleri onaylar. */
        const uint16_t ack = iec104_get_send_sn();
        const uint8_t ack_frame[] = {APCI_START, 4U, 0x01U, 0U,
                                     (uint8_t)(ack << 1U), (uint8_t)(ack >> 7U)};
        feed(ack_frame, sizeof(ack_frame));
    }

    /* Hata durumunda hangi akistan sonra kilitlendigi raporlanir. */
    failed_stream = stream_index;
    TEST_ASSERT_FALSE_MESSAGE(has_close_request, "Valid GI closed the session");
    TEST_ASSERT_TRUE_MESSAGE(saw_gi_con && saw_gi_term, "Stack stuck after a fuzz stream");
    failed_stream = UINT32_MAX;
}

static void run_fuzz(uint32_t seed, uint8_t k_max, uint8_t w_max)
{
    rng_state = seed;
    start_stack(k_max, w_max);
    for (uint32_t index = 0U; index < STREAM_COUNT; index++)
    {
        feed_stream();
        if ((index % 50U) == 0U) {
            assert_stack_recovers(index);
        }
    }
    assert_stack_recovers(STREAM_COUNT);
    TEST_ASSERT_FALSE_MESSAGE(has_ns_gap, "I-frame N(S) gap inside a session");
}

void setUp(void)
{
}

void tearDown(void)
{
}

/**
 * @brief Rastgele ve yari gecerli akislar cerceve sozlesmesini bozmaz.
 *
 * On kosul: Butun hatlar etkin, varsayilan yerel IO IOA'lari, K=12 W=8.
 * Yontem:   Sabit tohumla 1500 akis uretilir; her akis rastgele baytlar,
 *           U/S APCI'leri, ACK'ler, rastgele sirali ve o anki N(S)/N(R) ile
 *           sirali ASDU'lardan olusur ve rastgele parcalarla RX girisine
 *           verilir. Sirali ASDU'lar komut islemcilerine ve her olumsuz
 *           onay dalina ulasir. Kapanis istenince uretimdeki gibi oturum
 *           sifirlanip cogunlukla STARTDT ile yeniden baslatilir.
 * Beklenen: Her gonderilen APDU 0x68 ile baslar, uzunluk alani dogrudur ve
 *           255 bayti asmaz; oturum icinde N(S) kesintisizdir; her 50 akista
 *           ve sonda gecerli STARTDT + GI21 eksiksiz yanitlanir.
 * Kaynak:   IEC 60870-5-104 bolum 5.1 (APCI) ve 5.2 (sira numarasi);
 *           GSM girdisi dis girdidir (copilot-instructions Security).
 */
void test_random_streams_keep_frame_contract_and_recover(void)
{
    run_fuzz(0x13572468U, 12U, 8U);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, close_request_count);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, tx_frame_count);
}

/**
 * @brief K=1/W=1 dar pencerede bozuk akislar yigini kilitlemez.
 *
 * On kosul: K=1, W=1; bekleyen yanit ve pencere doluluk yollari sik isler.
 * Yontem:   Farkli sabit tohumla ayni akis uretimi uygulanir.
 * Beklenen: Ilk testtekiyle ayni cerceve sozlesmesi ve toparlanma.
 * Kaynak:   IEC 60870-5-104 bolum 5.5 (k/w); sahadaki K=1 test ayarlari.
 */
void test_random_streams_with_window_one_recover(void)
{
    run_fuzz(0x2468ACE1U, 1U, 1U);
    TEST_ASSERT_GREATER_THAN_UINT32(0U, close_request_count);
}

/**
 * @brief RX tamponunu asan tek parca girdi oturumu kapatir, tasma yapmaz.
 *
 * On kosul: Oturum acik ve STARTDT yapilmis.
 * Yontem:   Tamponun (1280 bayt) bir fazlasi uzunlugunda baslik bekleyen
 *           yarim cerceveler tek seferde verilir.
 * Beklenen: Kapanis istenir; sonra gecerli STARTDT + GI21 yanitlanir.
 * Kaynak:   iec104.c RX tampon siniri (IEC104_RX_BUFFER_SIZE).
 */
void test_oversized_input_closes_and_recovers(void)
{
    static uint8_t burst[1281];

    start_stack(12U, 8U);
    for (size_t index = 0U; index < sizeof(burst); index += 2U)
    {
        /* Her cift: baslangic bayti ve ulasilmamis uzunluk; cerceve asla tamamlanmaz. */
        burst[index] = APCI_START;
        if ((index + 1U) < sizeof(burst)) {
            burst[index + 1U] = 0xFDU;
        }
    }
    feed(burst, (uint16_t)sizeof(burst));
    TEST_ASSERT_TRUE(has_close_request);
    assert_stack_recovers(0U);
}

/*** end of file ***/
