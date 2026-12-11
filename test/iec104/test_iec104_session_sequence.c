/*
 * test_iec104_session_sequence.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * I ve S cercevelerinde sira numarasi, onay ve gonderim penceresini sinar.
 */

#include "unity.h"
#include "mock_iec104_port.h"
#include "iec104_frame.h"
#include "iec104_session.h"

#include <string.h>

static const uint8_t asdu[] = {0x01U, 0x01U, 0x03U, 0U, 0x01U, 0U, 0x10U, 0U, 0U, 0x01U};
static const uint8_t first_i[] = {
    0x68U, 0x0EU, 0U, 0U, 0U, 0U, 0x01U, 0x01U, 0x03U, 0U, 0x01U, 0U, 0x10U, 0U, 0U, 0x01U
};
static const uint8_t startdt_act[] = {0x68U, 4U, 0x07U, 0U, 0U, 0U};
static const uint8_t stopdt_con[]  = {0x68U, 4U, 0x23U, 0U, 0U, 0U};
static const uint8_t testfr_act[]  = {0x68U, 4U, 0x43U, 0U, 0U, 0U};
static const uint8_t testfr_con[]  = {0x68U, 4U, 0x83U, 0U, 0U, 0U};
static uint32_t now_ms;

typedef struct
{
    bool    writable;
    size_t  attempts;
    size_t  frame_len;
    uint8_t frame[255];
    uint32_t send_times_ms[2];
} transport_t;

/* Tasima taklidinin yazdigi nesne; oturumu acan yardimci secer. */
static transport_t *active_transport;

static bool send_frame(const uint8_t *frame, size_t frame_len, int call_count)
{
    (void)call_count;
    transport_t *transport = active_transport;

    TEST_ASSERT_LESS_OR_EQUAL_UINT(sizeof(transport->frame), frame_len);
    memcpy(transport->frame, frame, frame_len);
    transport->frame_len = frame_len;
    transport->attempts++;

    return transport->writable;
}

static uint32_t get_time_ms(int call_count)
{
    (void)call_count;

    return now_ms;
}

void setUp(void)
{
    now_ms = 0U;
    iec104_send_frame_Stub(send_frame);
    iec104_get_uptime_ms_Stub(get_time_ms);
}

/* Testin vermedigi zorunlu ayarlar en kucuk gecerli degerle doldurulur ve oturum acilir. */
static bool open_session(iec104_session_t *session, transport_t *transport, const iec104_session_config_t *test_config)
{
    iec104_session_config_t config = *test_config;

    if (config.k == 0U) {
        config.k = 1U;
    }

    if (config.w == 0U) {
        config.w = 1U;
    }

    if (config.t2_ms == 0U) {
        config.t2_ms = 1U;
    }

    config.send_times_ms      = transport->send_times_ms;
    config.send_time_capacity = sizeof(transport->send_times_ms) / sizeof(transport->send_times_ms[0]);
    active_transport          = transport;

    return iec104_session_open(session, &config);
}

/* Acik oturumda STARTDT_ACT alir ve onayin gonderilmesiyle aktarimi baslatir. */
static void start_transfer(iec104_session_t *session, transport_t *transport)
{
    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(session, &apci));
    iec104_session_poll(session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session->state);
    transport->attempts = 0U;
}

static void start_session(iec104_session_t *session, transport_t *transport, const iec104_session_config_t *config)
{
    TEST_ASSERT_TRUE(open_session(session, transport, config));
    start_transfer(session, transport);
}

static iec104_session_result_t receive_ack(iec104_session_t *session, uint16_t nr)
{
    uint32_t encoded = (uint32_t)nr * 2U;
    const uint8_t frame[] = {0x68U, 4U, 0x01U, 0U, (uint8_t)encoded, (uint8_t)(encoded / 256U)};
    iec104_apci_result_t apci = iec104_frame_parse_apci(frame, sizeof(frame));

    return iec104_session_handle_apci(session, &apci);
}

static iec104_session_result_t receive_stopdt(iec104_session_t *session)
{
    const uint8_t stopdt_act[] = {0x68U, 4U, 0x13U, 0U, 0U, 0U};
    iec104_apci_result_t apci = iec104_frame_parse_apci(stopdt_act, sizeof(stopdt_act));

    return iec104_session_handle_apci(session, &apci);
}

static iec104_session_result_t receive_i(iec104_session_t *session, uint8_t send_control)
{
    uint8_t frame[sizeof(first_i)];
    memcpy(frame, first_i, sizeof(frame));
    frame[2] = send_control;
    iec104_apci_result_t apci = iec104_frame_parse_apci(frame, sizeof(frame));

    return iec104_session_handle_apci(session, &apci);
}

/**
 * @brief TX kabul etmezse ayni I cercevesi ayni N(S) ile tekrar sunulur.
 * On kosul: STARTDT tamamlanmis, k=1.
 * Yontem:   Ilk TX denemesini reddet, ikincisini kabul et.
 * Beklenen: Her iki deneme ayni APDU'yu sunar. Yalniz kabulden sonra N(S) ilerler.
 * Kaynak:   iec104_session_send_asdu sozlesmesi ve IEC 104 referansi bolum 4.2.1.
 */
void test_send_asdu_advances_sequence_only_after_tx_accepts(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 1U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);

    transport.writable = false;
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(sizeof(first_i), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(first_i, transport.frame, sizeof(first_i));
    TEST_ASSERT_EQUAL_UINT16(0U, session.send_sequence);

    transport.writable = true;
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(first_i, transport.frame, sizeof(first_i));
    TEST_ASSERT_EQUAL_UINT16(1U, session.send_sequence);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
}

/**
 * @brief Gecerli S onayi gonderim penceresinde yer acar.
 * On kosul: STARTDT tamamlanmis, k=2.
 * Yontem:   Iki I gonder, pencere doluyken tekrar dene, S N(R)=1 al.
 * Beklenen: Ilk onay yalniz N(S)=0'i kapsar. Tekrar onay yer acmaz.
 *           Sonraki gonderim N(S)=2 kullanir.
 * Kaynak:   IEC 104 referansi bolum 4.2 ve 4.2.1.
 */
void test_s_ack_applies_only_within_the_sent_window(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 2U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, 1U));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, 1U));
    TEST_ASSERT_EQUAL_UINT16(1U, session.oldest_unacked_sequence);

    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8(0x04U, transport.frame[2]);
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(3U, transport.attempts);
}

/**
 * @brief Gonderim penceresi disindaki S onayi oturumu kapatir.
 * On kosul: Tek I cercevesi gonderilmis.
 * Yontem:   N(R)=2 ver, sonra dogru onayi gonder.
 * Beklenen: INVALID_ACK korunur, gec gelen dogru onay sayaci ilerletmez.
 * Kaynak:   Urundeki on_ack_received() denetimi.
 */
void test_s_ack_beyond_sent_window_closes_session(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 1U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, receive_ack(&session, 2U));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_ACK, session.close_reason);
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, receive_ack(&session, 1U));
    TEST_ASSERT_EQUAL_UINT16(0U, session.oldest_unacked_sequence);
}

/**
 * @brief Gecersiz N(S) I cercevesindeki gecerli N(R)'yi uygulatmaz.
 * On kosul: STARTDT tamamlanmis ve N(S)=0 gonderime kabul edilmis.
 * Yontem:   Yanlis N(S)'li bir I, sonra iki numarasi da dogru bir I ver.
 * Beklenen: Oturum SEQUENCE_ERROR ile kapanir. Iki sayac da ilerlemez.
 * Kaynak:   IEC 60870-5-104 bolum 5.1, sekil 11.
 */
void test_i_frame_bad_send_sequence_closes_session(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 1U, .w = 1U, .t2_ms = 10U };
    iec104_session_t session = {0};
    uint8_t frame[sizeof(first_i)];
    memcpy(frame, first_i, sizeof(frame));

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));

    frame[2] = 2U;
    frame[4] = 2U;
    iec104_apci_result_t apci = iec104_frame_parse_apci(frame, sizeof(frame));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_SEQUENCE_ERROR, session.close_reason);

    frame[2] = 0U;
    apci = iec104_frame_parse_apci(frame, sizeof(frame));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_SEQUENCE_ERROR, session.close_reason);
    TEST_ASSERT_EQUAL_UINT16(0U, session.oldest_unacked_sequence);
    TEST_ASSERT_EQUAL_UINT16(0U, session.receive_sequence);
}

/**
 * @brief Gecersiz N(R) I cercevesindeki gecerli N(S)'yi ilerletmez.
 * On kosul: STARTDT tamamlanmis ve bir I cercevesi gonderilmis.
 * Yontem:   Once gecersiz, sonra gecerli N(R) ile beklenen I cercevesini ver.
 * Beklenen: Oturum INVALID_ACK ile kapanir. Iki sayac da ilerlemez.
 * Kaynak:   Urundeki on_ack_received() denetimi.
 */
void test_i_frame_bad_ack_closes_session(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 1U, .w = 1U, .t2_ms = 10U };
    iec104_session_t session = {0};
    uint8_t frame[sizeof(first_i)];
    memcpy(frame, first_i, sizeof(frame));

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));

    frame[4] = 4U;
    iec104_apci_result_t apci = iec104_frame_parse_apci(frame, sizeof(frame));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_ACK, session.close_reason);

    frame[4] = 2U;
    apci = iec104_frame_parse_apci(frame, sizeof(frame));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL_UINT16(0U, session.oldest_unacked_sequence);
    TEST_ASSERT_EQUAL_UINT16(0U, session.receive_sequence);
}

/**
 * @brief Gonderim, alis ve ACK sayaclari 32767'den sifira doner.
 * On kosul: STARTDT tamamlanmis, k=2, sayaclar sifirdan baslamis.
 * Yontem:   Gercek oturum girisleriyle 32767'ye ulas, siniri gec ve S ile onayla.
 * Beklenen: Sinirda APCI 15 bit kalir. Sifir onayi gecerlidir ve sonraki I sifir kullanir.
 * Kaynak:   IEC 104 referansi bolum 4.2.1, mod 32768.
 */
void test_i_and_s_sequence_numbers_wrap_through_the_session_entry_points(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 2U, .w = 2U, .t2_ms = 10U };
    iec104_session_t session = {0};
    uint8_t frame[sizeof(first_i)];
    memcpy(frame, first_i, sizeof(frame));

    start_session(&session, &transport, &config);
    for (uint16_t sequence = 0U; sequence < 32767U; sequence++)
    {
        TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
        uint32_t send_control    = (uint32_t)sequence * 2U;
        uint32_t receive_control = ((uint32_t)sequence + 1U) * 2U;
        frame[2] = (uint8_t)send_control;
        frame[3] = (uint8_t)(send_control / 256U);
        frame[4] = (uint8_t)receive_control;
        frame[5] = (uint8_t)(receive_control / 256U);
        iec104_apci_result_t apci = iec104_frame_parse_apci(frame, sizeof(frame));
        TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    }

    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    const uint8_t last_control[] = {0xFEU, 0xFFU, 0xFEU, 0xFFU};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(last_control, &transport.frame[2], sizeof(last_control));
    TEST_ASSERT_EQUAL_UINT16(0U, session.send_sequence);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, 0U));

    frame[2] = 0xFEU;
    frame[3] = 0xFFU;
    frame[4] = 0U;
    frame[5] = 0U;
    iec104_apci_result_t apci = iec104_frame_parse_apci(frame, sizeof(frame));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL_UINT16(0U, session.receive_sequence);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(first_i, transport.frame, sizeof(first_i));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, receive_ack(&session, 32767U));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_ACK, session.close_reason);
}

/**
 * @brief Aktarim kapaliyken I ve S cerceveleri ile I gonderimi reddedilir.
 * On kosul: Oturum STOPPED, tasima yazilabilir.
 * Yontem:   Gecerli I ve S cercevelerini ver, ardindan ASDU gondermeyi dene.
 * Beklenen: I ve S, ayri oturumlari NOT_STARTED ile kapatir. Tasima cagrilmaz.
 * Kaynak:   IEC 104 referansi bolum 3, STARTDT.
 */
void test_numbered_traffic_requires_started_transfer(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 1U, .w = 1U, .t2_ms = 10U };
    iec104_session_t session = {0};
    iec104_apci_result_t apci = iec104_frame_parse_apci(first_i, sizeof(first_i));

    TEST_ASSERT_TRUE(open_session(&session, &transport, &config));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_NOT_STARTED, session.close_reason);
    TEST_ASSERT_TRUE(open_session(&session, &transport, &config));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, receive_ack(&session, 0U));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_NOT_STARTED, session.close_reason);
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);
}

/**
 * @brief Uzunluk sinirlari disindaki ASDU'lar tasimaya verilmez.
 * On kosul: STARTDT tamamlanmis ve gonderim penceresinde yer var.
 * Yontem:   Eksik baslikli ASDU, 250 baytlik ASDU ve 249 baytlik ASDU gonder.
 * Beklenen: Yalniz 249 baytlik ASDU, 255 baytlik APDU olarak tasimaya verilir.
 * Kaynak:   IEC 104 referansi bolum 2.1 ve 5.1.
 */
void test_send_asdu_enforces_length_bounds(void)
{
    const uint8_t max_asdu[249] = {0x0DU, 0xB0U, 0x03U, 0U, 0x01U, 0U, 0x10U, 0U, 0U};
    const uint8_t oversized_asdu[250] = {0};
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 1U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, asdu, 5U));
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, oversized_asdu, sizeof(oversized_asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);

    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, max_asdu, sizeof(max_asdu)));
    TEST_ASSERT_EQUAL_UINT(255U, transport.frame_len);
    TEST_ASSERT_EQUAL_UINT8(253U, transport.frame[1]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(max_asdu, &transport.frame[6], sizeof(max_asdu));
}

/**
 * @brief Alim penceresi dolunca guncel N(R) ile S onayi gonderilir.
 * On kosul: Aktarim baslamis, w=2 ve t2 dolmamis.
 * Yontem:   Iki I cercevesini sirayla al ve her alimdan sonra poll cagir.
 * Beklenen: Ilk I'da TX yok. Ikincide N(R)=2 onayini yalniz bir kez gonder.
 * Kaynak:   IEC 104 referansi bolum 4.2 ve 4.3.
 */
void test_receive_window_sends_s_ack_at_the_threshold(void)
{
    const uint8_t expected[] = {0x68U, 4U, 0x01U, 0U, 4U, 0U};
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .w = 2U, .t2_ms = 10U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_i(&session, 0U));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_i(&session, 2U));
    iec104_session_poll(&session);
    iec104_session_poll(&session);

    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(expected), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, transport.frame, sizeof(expected));
}

/**
 * @brief t2 ilk onay bekleyen I cercevesinden baslar ve sayac sarimini kapsar.
 * On kosul: Aktarim baslamis, w=3, t2=5 ms ve saat sifira donmek uzere.
 * Yontem:   Iki I al, ilk I uzerinden 4 ms ve 5 ms gectiginde poll cagir.
 * Beklenen: Ikinci I, t2 suresini yeniden baslatmaz. S onayi tam 5 ms sonunda gonderilir.
 * Kaynak:   IEC 104 referansi bolum 4.1 ve 4.3, mevcut core receive_since akisi.
 */
void test_t2_expires_from_first_unacknowledged_i_across_clock_wrap(void)
{
    const uint8_t expected[] = {0x68U, 4U, 0x01U, 0U, 4U, 0U};
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .w = 3U, .t2_ms = 5U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    now_ms = UINT32_MAX - 2U;
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_i(&session, 0U));
    now_ms = UINT32_MAX;
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_i(&session, 2U));

    now_ms = 1U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);

    now_ms = 2U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(expected), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, transport.frame, sizeof(expected));
}

/**
 * @brief TX reddinden sonra S onayi bekler ve bir sonraki N(R) ile guncellenir.
 * On kosul: Aktarim baslamis ve w=1.
 * Yontem:   Bir I al ve S onayini reddet. Sonraki I cercevesini al, TX'i ac ve poll cagir.
 * Beklenen: Ilk deneme N(R)=1, kabul edilen ikinci deneme N(R)=2 tasir.
 * Kaynak:   iec104_session_poll sozlesmesi ve mevcut core S onay yolu.
 */
void test_retried_s_ack_reports_latest_receive_sequence(void)
{
    const uint8_t first_ack[] = {0x68U, 4U, 0x01U, 0U, 2U, 0U};
    const uint8_t latest_ack[] = {0x68U, 4U, 0x01U, 0U, 4U, 0U};
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .w = 1U, .t2_ms = 10U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    transport.writable = false;
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_i(&session, 0U));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(first_ack), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(first_ack, transport.frame, sizeof(first_ack));

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_i(&session, 2U));
    transport.writable = true;
    iec104_session_poll(&session);
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(latest_ack), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(latest_ack, transport.frame, sizeof(latest_ack));
}

/**
 * @brief I ile tasinan onay yalniz TX kabul edince bekleyen S onayini karsilar.
 * On kosul: Aktarim baslamis ve bir I onay bekliyor.
 * Yontem:   Bir I gonderimini ve vadesi gelen S onayini reddet, sonra I gonderimini kabul et.
 * Beklenen: Ilk red S onayini korur. Kabul edilen I N(R)=1'i tasir ve sonraki poll susar.
 * Kaynak:   IEC 104 referansi bolum 4.3, mevcut core I gonderim yolu.
 */
void test_piggyback_ack_clears_pending_only_after_i_frame_is_accepted(void)
{
    const uint8_t expected_ack[] = {0x68U, 4U, 0x01U, 0U, 2U, 0U};
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 1U, .w = 2U, .t2_ms = 5U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_i(&session, 0U));
    transport.writable = false;
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));

    now_ms = 5U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(expected_ack), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected_ack, transport.frame, sizeof(expected_ack));

    transport.writable = true;
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8(0x02U, transport.frame[4]);
    TEST_ASSERT_EQUAL_HEX8(0x00U, transport.frame[5]);
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(3U, transport.attempts);
}

/**
 * @brief STOPDT iki yonun I cercevesi onaylarini tamamlar ve siralari korur.
 * On kosul: Aktarim baslamis, iki yonde de birer onay bekleniyor, w ve t2 dolmamis.
 * Yontem:   STOPDT al, ilk S gonderimini reddet, sonra kabul et ve karsi taraftan S onayi al.
 * Beklenen: STOPPING yeni I trafigini keser. Iki yonun onayi gelince STOPDT_CON gonderilir.
 *           Sonraki STARTDT sonrasi N(S) ve N(R) birden devam eder.
 * Kaynak:   Mevcut core ve firmware STOPDT onay akisi.
 */
void test_stopdt_drains_both_ack_directions_and_preserves_sequences(void)
{
    const uint8_t expected_ack[] = {0x68U, 4U, 0x01U, 0U, 2U, 0U};
    const uint8_t next_i_header[] = {0x68U, 0x0EU, 2U, 0U, 2U, 0U};
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 2U, .w = 3U, .t2_ms = 20U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_i(&session, 0U));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_stopdt(&session));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPING, session.state);
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);

    transport.writable = false;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(expected_ack), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected_ack, transport.frame, sizeof(expected_ack));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPING, session.state);

    transport.writable = true;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(3U, transport.attempts);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected_ack, transport.frame, sizeof(expected_ack));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPING, session.state);

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, 1U));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(4U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(stopdt_con), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frame, sizeof(stopdt_con));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);

    start_transfer(&session, &transport);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(next_i_header, transport.frame, sizeof(next_i_header));
}

/**
 * @brief STOPPING sirasinda gelen yeni I cercevesi oturumu kapatir.
 * On kosul: Aktarim baslamis, STOPDT_CON henuz gonderilmemis.
 * Yontem:   STOPDT isteginin hemen ardindan bir I cercevesi ver.
 * Beklenen: NOT_STARTED ve alim sirasi 0. Poll artik yanit gondermez.
 * Kaynak:   Urundeki STOPDT ve I cercevesi alimi davranisi.
 */
void test_i_during_stopdt_closes_session(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .w = 2U, .t2_ms = 20U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_stopdt(&session));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, receive_i(&session, 0U));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_NOT_STARTED, session.close_reason);
    TEST_ASSERT_EQUAL_UINT16(0U, session.receive_sequence);
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);
}

/**
 * @brief STOPDT_CON reddedilirse oturum STOPPING kalir.
 * On kosul: Aktarim baslamis ve iki yonde de I onayi beklemiyor.
 * Yontem:   STOPDT al, STOPDT_CON'u reddet, araya bir STARTDT istegi ver ve TX'i ac.
 * Beklenen: STARTDT istegi reddedilir. STOPDT_CON kabul edilince STOPPED olur.
 * Kaynak:   Mevcut core STOPPING gecisleri ve iec104_session_poll sozlesmesi.
 */
void test_stopdt_con_retries_until_accepted_before_entering_stopped(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_stopdt(&session));
    transport.writable = false;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPING, session.state);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frame, sizeof(stopdt_con));

    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    transport.writable = true;
    iec104_session_poll(&session);
    iec104_session_poll(&session);

    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(stopdt_con), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frame, sizeof(stopdt_con));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
}

/**
 * @brief STOPDT bekleyen STARTDT_CON onayinin yerini alir.
 * On kosul: STARTDT_ACT alinmis, STARTDT_CON henuz gonderime sunulmamis.
 * Yontem:   Poll oncesi STOPDT_ACT ver.
 * Beklenen: Yalniz STOPDT_CON gonderilir ve oturum STOPPED kalir.
 * Kaynak:   Mevcut core STOPDT_ACT gecisi.
 */
void test_stopdt_supersedes_an_unsent_startdt_confirmation(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U };
    iec104_session_t session = {0};
    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));

    TEST_ASSERT_TRUE(open_session(&session, &transport, &config));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_stopdt(&session));
    iec104_session_poll(&session);
    iec104_session_poll(&session);

    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(stopdt_con), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frame, sizeof(stopdt_con));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
}

/**
 * @brief Yalniz alim onayi beklese de STOPDT_CON, S onayindan sonra gonderilir.
 * On kosul: Aktarim baslamis, bir I alinmis ve k penceresi bos.
 * Yontem:   STOPDT al, ilk S onayini reddet ve sonraki poll'da TX'i ac.
 * Beklenen: Rette yalniz S onayi denenir. Kabulde S ve STOPDT_CON arka arkaya gonderilir.
 * Kaynak:   Mevcut core ve firmware STOPDT onay sirasi.
 */
void test_stopdt_waits_for_local_ack_when_send_window_is_empty(void)
{
    const uint8_t expected_ack[] = {0x68U, 4U, 0x01U, 0U, 2U, 0U};
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .w = 2U, .t2_ms = 20U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_i(&session, 0U));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_stopdt(&session));

    transport.writable = false;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(expected_ack), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected_ack, transport.frame, sizeof(expected_ack));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPING, session.state);

    transport.writable = true;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(3U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(stopdt_con), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frame, sizeof(stopdt_con));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
}

/**
 * @brief Kismi ACK, kalan cercevenin t1 suresini yeniden baslatmaz.
 * On kosul: Aktarim baslamis ve k=2.
 * Yontem:   Iki I cercevesini ayri zamanlarda gonder, ilkini S ile onayla.
 * Beklenen: Oturum ikinci I'nin kendi son tarihinden once aktif, tam sinirda CLOSED olur.
 * Kaynak:   Mevcut core test_stack_partial_ack_keeps_original_oldest_send_time.
 */
void test_t1_keeps_the_original_send_time_after_partial_acknowledgement(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 1000U, .k = 2U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    now_ms = 100U;
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    now_ms = 900U;
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, 1U));

    now_ms = 1099U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);

    now_ms = 1100U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_ACK_TIMEOUT, session.close_reason);
    TEST_ASSERT_EQUAL_UINT16(1U, session.oldest_unacked_sequence);
}

/**
 * @brief STOPPING durumunda gec gelen ACK, suresi dolmus I cercevesini onaylamaz.
 * On kosul: Aktarim baslamis, bir I gonderilmis ve STOPDT bekliyor.
 * Yontem:   Ilk I'nin t1 suresi tam doldugunda S onayi ver, sonra poll cagir.
 * Beklenen: ACK reddedilir, oturum CLOSED olur ve STOPDT_CON gonderilmez.
 * Kaynak:   Mevcut core gec ACK ve STOPDT sirasinda t1 testleri.
 */
void test_late_s_ack_cannot_complete_stopdt_after_t1(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 1U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    now_ms = 10U;
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_stopdt(&session));

    now_ms = 99U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPING, session.state);

    now_ms = 100U;
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, receive_ack(&session, 1U));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_ACK_TIMEOUT, session.close_reason);
    TEST_ASSERT_EQUAL_UINT16(0U, session.oldest_unacked_sequence);

    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
}

/**
 * @brief Tur t1 dolmadan basladiysa sure tur icinde dolsa da gonderim tamamlanir.
 * On kosul: Aktarim basladi, ilk I cercevesi onaysiz, t1=100 ms.
 * Yontem:   99 ms'de poll cagir, saati 100 ms'ye ilerletip ayni turda I gonder, sonra poll cagir.
 * Beklenen: Gonderim kabul edilir ve oturum acik kalir; sonraki poll CLOSED / ACK_TIMEOUT yapar.
 * Kaynak:   Tur kurali: t1 karari yalniz handle_apci ve poll girisinde verilir.
 */
void test_t1_expiring_within_turn_lets_send_complete(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 2U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));

    now_ms = 99U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);

    now_ms = 100U;
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);

    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_ACK_TIMEOUT, session.close_reason);
}

/**
 * @brief Kapali oturumda bekleyen cerceveler gonderilmez.
 * On kosul: Aktarim basladi; TX doluyken TESTFR_ACT alindi, TESTFR_CON bekliyor.
 * Yontem:   Oturumu kapat, TX'i ac ve send_pending cagir.
 * Beklenen: TX cagrilmaz.
 * Kaynak:   iec104_session_send_pending() sozlesmesi.
 */
void test_send_pending_sends_nothing_on_closed_session(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 2U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    transport.writable = false;
    iec104_apci_result_t apci = iec104_frame_parse_apci(testfr_act, sizeof(testfr_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_TRUE(session.should_send_testfr_con);

    iec104_session_close(&session, IEC104_SESSION_CLOSE_INVALID_FRAME);
    transport.writable = true;
    size_t attempts    = transport.attempts;
    iec104_session_send_pending(&session);

    TEST_ASSERT_EQUAL_UINT(attempts, transport.attempts);
}

/**
 * @brief Tur t1 dolduktan sonra basladiysa gelen ACK oturumu kurtaramaz.
 * On kosul: Aktarim basladi, ilk I cercevesi onaysiz, t1=100 ms.
 * Yontem:   100 ms'de (poll cagrilmadan) N(R)=1 tasiyan S onayi al.
 * Beklenen: REJECTED, CLOSED / ACK_TIMEOUT; onaylanan sira ilerlemez.
 * Kaynak:   Tur kurali; eski urunde t1, protocol_tick ile ACK isleminden once denetlenir.
 */
void test_t1_expired_before_turn_rejects_late_ack(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 2U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));

    now_ms = 100U;
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, receive_ack(&session, 1U));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_ACK_TIMEOUT, session.close_reason);
    TEST_ASSERT_EQUAL_UINT16(0U, session.oldest_unacked_sequence);
}

/**
 * @brief Tekrarlanan STOPDT, TX'te bekleyen kontrol onayinin suresini uzatmaz.
 * On kosul: Aktarim baslamis, TX dolu ve I'dan bekleyen onay yok.
 * Yontem:   STOPDT'yi iki kez al, t1 sinirinda TX'i tekrar yazilabilir yap.
 * Beklenen: Sinirdan once STOPDT_CON denenir. Tam sinirda CLOSED olur ve yeni deneme olmaz.
 * Kaynak:   iec104_session_poll ve mevcut core control_since akisi.
 */
void test_t1_limits_pending_stop_confirmation_even_without_i_frames(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    transport.writable = false;
    now_ms = 10U;
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_stopdt(&session));
    now_ms = 109U;
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_stopdt(&session));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPING, session.state);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frame, sizeof(stopdt_con));

    transport.writable = true;
    now_ms = 110U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_REPLY_TIMEOUT, session.close_reason);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
}

/**
 * @brief TX'e kabul edilmeyen S onayi, saat sararken de t1 ile sinirlanir.
 * On kosul: Aktarim baslamis, TX dolu ve milisaniye sayaci sifira donmek uzere.
 * Yontem:   I al, saat sarimindan sonra t1'den bir ms once ve tam t1 sinirinda poll cagir.
 * Beklenen: Sinirdan once S onayi denenir. Sinirda yeni deneme olmadan CLOSED olur.
 * Kaynak:   Mevcut core S onayi icin t1 davranisi ve zaman portu sozlesmesi.
 */
void test_t1_limits_unsent_receive_ack_across_clock_wrap(void)
{
    const uint8_t expected[] = {0x68U, 4U, 0x01U, 0U, 2U, 0U};
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 10U, .w = 2U, .t2_ms = 2U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    transport.writable = false;
    now_ms = UINT32_MAX - 2U;
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_i(&session, 0U));

    now_ms = 6U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, transport.frame, sizeof(expected));

    transport.writable = true;
    now_ms = 7U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_REPLY_TIMEOUT, session.close_reason);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
}

/**
 * @brief Gonderim penceresi zaman dizisine sigmiyorsa oturum acilmaz.
 * On kosul: Uygulama iki gonderim zamani yuvasi ayirmis.
 * Yontem:   k=3, k=0, k=32768 ve bos zaman dizisiyle, sonra gecerli k=2 ile ac.
 * Beklenen: Gecersiz ayarlarda oturum CLOSED kalir ve TX cagrilmaz. k=2 ile oturum STOPPED acilir.
 * Kaynak:   iec104_session_open yapilandirma sozlesmesi.
 */
void test_open_requires_k_slots_for_send_times(void)
{
    transport_t transport = { .writable = true };
    iec104_session_config_t config = {
        .k = 3U, .w = 1U, .t1_ms = 100U, .t2_ms = 10U, .send_times_ms = transport.send_times_ms,
        .send_time_capacity = sizeof(transport.send_times_ms) / sizeof(transport.send_times_ms[0])
    };
    iec104_session_t session = {0};

    TEST_ASSERT_FALSE(iec104_session_open(&session, &config));
    config.k = 0U;
    TEST_ASSERT_FALSE(iec104_session_open(&session, &config));
    config.k = 32768U;
    TEST_ASSERT_FALSE(iec104_session_open(&session, &config));
    config.k             = 2U;
    config.send_times_ms = NULL;
    TEST_ASSERT_FALSE(iec104_session_open(&session, &config));
    TEST_ASSERT_FALSE(iec104_session_open(&session, NULL));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);

    config.send_times_ms = transport.send_times_ms;
    TEST_ASSERT_TRUE(iec104_session_open(&session, &config));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
}

/**
 * @brief Yeni TCP baglantisi t3 suresini acilis anindan baslatir.
 * On kosul: Onceki oturum CLOSED, saat sifira donmek uzere.
 * Yontem:   Yeni baglanti ac, t3'e bir ms kala ve tam t3 sinirinda poll cagir.
 * Beklenen: Tam sinirda tek TESTFR_ACT gonderilir. Veri aktarimi STOPPED kalir.
 * Kaynak:   IEC 104 referansi bolum 4.1 ve iec104_session_open sozlesmesi.
 */
void test_t3_starts_at_tcp_open_and_sends_one_test_across_clock_wrap(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 10U, .t2_ms = 4U, .w = 1U, .t3_ms = 5U };
    iec104_session_t session = {0};

    TEST_ASSERT_TRUE(open_session(&session, &transport, &config));
    iec104_session_close(&session, IEC104_SESSION_CLOSE_INVALID_FRAME);
    iec104_session_close(&session, IEC104_SESSION_CLOSE_SEQUENCE_ERROR);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, session.close_reason);
    now_ms = UINT32_MAX - 2U;
    TEST_ASSERT_TRUE(open_session(&session, &transport, &config));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_NONE, session.close_reason);

    now_ms = 1U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);

    now_ms = 2U;
    iec104_session_poll(&session);
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(sizeof(testfr_act), transport.frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr_act, transport.frame, sizeof(testfr_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
}

/**
 * @brief Gecerli RX t3'u yeniler ve beklenmeyen TESTFR_CON sayaci etkilemez.
 * On kosul: TCP acik ve oturum STOPPED.
 * Yontem:   t3 dolmadan TESTFR_ACT al. Yeni sinirdan hemen once eslesmeyen TESTFR_CON al.
 * Beklenen: Gecerli istek t3'u yeniler. Yeni sinir dolunca oturum TESTFR_ACT gonderir.
 * Kaynak:   iec104_session_handle_apci t3 ve TESTFR akisi.
 */
void test_t3_uses_latest_accepted_receive_activity(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 10U, .t2_ms = 4U, .w = 1U, .t3_ms = 20U };
    iec104_session_t session = {0};

    TEST_ASSERT_TRUE(open_session(&session, &transport, &config));
    now_ms = 19U;
    iec104_apci_result_t apci = iec104_frame_parse_apci(testfr_act, sizeof(testfr_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr_con, transport.frame, sizeof(testfr_con));

    now_ms = 38U;
    apci = iec104_frame_parse_apci(testfr_con, sizeof(testfr_con));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_NONE, session.close_reason);
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);

    now_ms = 39U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr_act, transport.frame, sizeof(testfr_act));
}

/**
 * @brief TESTFR_ACT icin yanit suresi TX kabulunde baslar.
 * On kosul: TCP acik ve t3 doldugunda TX dolu.
 * Yontem:   Ilk TESTFR_ACT'i reddet, sonra kabul et. Arada karsi TESTFR_ACT al.
 * Beklenen: Gelen istek yanitlanir. TESTFR_CON tam t1 sinirinda gelirse oturum CLOSED olur.
 * Kaynak:   IEC 104 referansi bolum 3 ve 4.1, mevcut core TESTFR yanit suresi.
 */
void test_t1_for_late_testfr_con_starts_when_local_test_is_accepted(void)
{
    transport_t transport = {0};
    const iec104_session_config_t config = { .t1_ms = 10U, .t2_ms = 4U, .w = 1U, .t3_ms = 20U };
    iec104_session_t session = {0};

    TEST_ASSERT_TRUE(open_session(&session, &transport, &config));
    now_ms = 20U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);

    transport.writable = true;
    now_ms = 25U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr_act, transport.frame, sizeof(testfr_act));

    now_ms = 29U;
    iec104_apci_result_t apci = iec104_frame_parse_apci(testfr_act, sizeof(testfr_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(3U, transport.attempts);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr_con, transport.frame, sizeof(testfr_con));

    now_ms = 34U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);

    now_ms = 35U;
    apci = iec104_frame_parse_apci(testfr_con, sizeof(testfr_con));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_TESTFR_TIMEOUT, session.close_reason);
    TEST_ASSERT_EQUAL_UINT(3U, transport.attempts);
}

/**
 * @brief Zamaninda TESTFR_CON testi tamamlar ve yeni t3 araligi baslatir.
 * On kosul: TCP acik ve TESTFR_ACT gonderime kabul edilmis.
 * Yontem:   t1'den bir ms once TESTFR_CON ver, sonraki t3 sinirinda poll cagir.
 * Beklenen: Oturum STOPPED kalir ve yeni TESTFR_ACT yalniz yeni sinirda gonderilir.
 * Kaynak:   IEC 104 referansi bolum 3 ve 4.3.
 */
void test_testfr_con_restarts_the_idle_interval(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 10U, .t2_ms = 4U, .w = 1U, .t3_ms = 20U };
    iec104_session_t session = {0};

    TEST_ASSERT_TRUE(open_session(&session, &transport, &config));
    now_ms = 20U;
    iec104_session_poll(&session);
    now_ms = 29U;
    iec104_apci_result_t apci = iec104_frame_parse_apci(testfr_con, sizeof(testfr_con));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));

    now_ms = 48U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);

    now_ms = 49U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr_act, transport.frame, sizeof(testfr_act));
}

/**
 * @brief TX'te bekleyen TESTFR_ACT, t3'ten sonra en fazla t1 bekler.
 * On kosul: TCP acik ve TX dolu.
 * Yontem:   t3 sinirinda ve bir sonraki son tarihten once dene. Tam son tarihte TX'i ac.
 * Beklenen: Iki TX denemesi yapilir. t3+t1 sinirinda oturum CLOSED olur.
 * Kaynak:   iec104_session_poll zaman asimi sirasi ve mevcut core TX bekleme siniri.
 */
void test_t3_probe_times_out_when_tx_fails_until_deadline(void)
{
    transport_t transport = {0};
    const iec104_session_config_t config = { .t1_ms = 10U, .t2_ms = 4U, .w = 1U, .t3_ms = 20U };
    iec104_session_t session = {0};

    TEST_ASSERT_TRUE(open_session(&session, &transport, &config));
    now_ms = 20U;
    iec104_session_poll(&session);
    now_ms = 29U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr_act, transport.frame, sizeof(testfr_act));

    transport.writable = true;
    now_ms = 30U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_TESTFR_TIMEOUT, session.close_reason);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
}

/**
 * @brief Onay izlemesi yalniz izlenen son I cercevesini kapsayan N(R) ile tamamlanir.
 * On kosul: STARTDT tamamlanmis, k=2; iki I cercevesi gonderilmis ve izleme baslatilmis.
 * Yontem:   Once N(R)=1, sonra N(R)=2 ile S cercevesi al.
 * Beklenen: Ilk onay yalniz birinci cerceveyi kapsar, izleme surer. Ikinci onayla izleme tamamlanir.
 * Kaynak:   Eski iec104.c on_ack_received(): olay, son cercevesini kapsayan onayla tamamlanir.
 */
void test_tracked_ack_completes_when_last_frame_is_acked(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 2U, .w = 2U, .t2_ms = 10U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    iec104_session_track_ack(&session);
    TEST_ASSERT_FALSE(iec104_session_is_tracked_ack_received(&session));

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, 1U));
    TEST_ASSERT_FALSE(iec104_session_is_tracked_ack_received(&session));

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, 2U));
    TEST_ASSERT_TRUE(iec104_session_is_tracked_ack_received(&session));
}

/**
 * @brief Onaysiz I cercevesi yokken baslatilan izleme hemen tamamlanir; sonuc kapanistan sonra da okunur.
 * On kosul: STARTDT tamamlanmis; tek I cercevesi gonderilmis ve onaylanmis.
 * Yontem:   Izlemeyi baslat, sonra oturumu kapat.
 * Beklenen: Izleme iki durumda da tamamlanmis okunur.
 * Kaynak:   iec104_session_track_ack() sozlesmesi: ayni TCP parcasinda onaydan sonra gelen kapanis teslim
 *           bilgisini silmez.
 */
void test_tracked_ack_is_immediate_without_unacked_frames_and_survives_close(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 2U, .w = 2U, .t2_ms = 10U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, 1U));

    iec104_session_track_ack(&session);
    TEST_ASSERT_TRUE(iec104_session_is_tracked_ack_received(&session));

    iec104_session_close(&session, IEC104_SESSION_CLOSE_INVALID_FRAME);
    TEST_ASSERT_TRUE(iec104_session_is_tracked_ack_received(&session));
}

/**
 * @brief Onay izlemesi 32767'den sifira gecen sira numaralarinda dogru calisir.
 * On kosul: k=2; 32767 I cercevesi gonderilip onaylanmis. Sonra N(S)=32767 ve N(S)=0 gonderilmis, izleme baslamis.
 * Yontem:   Once N(R)=0, sonra N(R)=1 ile S cercevesi al.
 * Beklenen: N(R)=0 yalniz 32767 numarali cerceveyi kapsar, izleme surer. N(R)=1 ile tamamlanir.
 * Kaynak:   IEC 104 referansi bolum 4.2.1, mod 32768.
 */
void test_tracked_ack_handles_sequence_wrap(void)
{
    transport_t transport = { .writable = true };
    const iec104_session_config_t config = { .t1_ms = 100U, .k = 2U, .w = 2U, .t2_ms = 10U };
    iec104_session_t session = {0};

    start_session(&session, &transport, &config);
    for (uint16_t sequence = 0U; sequence < 32767U; sequence++)
    {
        TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
        TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, (uint16_t)(sequence + 1U)));
    }

    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT16(1U, session.send_sequence);
    iec104_session_track_ack(&session);

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, 0U));
    TEST_ASSERT_FALSE(iec104_session_is_tracked_ack_received(&session));

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(&session, 1U));
    TEST_ASSERT_TRUE(iec104_session_is_tracked_ack_received(&session));
}

/*** end of file ***/

