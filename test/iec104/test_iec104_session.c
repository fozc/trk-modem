/*
 * test_iec104_session.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * STARTDT ve TESTFR akisini ve tasima doluyken oturum durumunu sinar.
 */

#include "unity.h"
#include "mock_iec104_port.h"
#include "iec104_session.h"
#include "iec104_frame.h"

static const uint8_t startdt_act[] = {0x68U, 4U, 0x07U, 0U, 0U, 0U};
static const uint8_t startdt_con[] = {0x68U, 4U, 0x0BU, 0U, 0U, 0U};
static const uint8_t testfr_act[]  = {0x68U, 4U, 0x43U, 0U, 0U, 0U};
static const uint8_t testfr_con[]  = {0x68U, 4U, 0x83U, 0U, 0U, 0U};

typedef struct
{
    bool           writable;
    size_t         attempts;
    size_t         accepted;
    const uint8_t *first_frame;
    const uint8_t *next_frame;
} transport_t;

/* Tasima taklidinin yazdigi nesne; oturumu acan yardimci secer. */
static transport_t *active_transport;

static bool send_frame(const uint8_t *frame, size_t frame_len, int call_count)
{
    (void)call_count;
    transport_t *transport = active_transport;
    const uint8_t *expected_frame = transport->first_frame;

    if ((transport->attempts > 0U) && (transport->next_frame != NULL))
    {
        expected_frame = transport->next_frame;
    }

    TEST_ASSERT_EQUAL_UINT(sizeof(startdt_con), frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected_frame, frame, frame_len);

    transport->attempts++;
    if (!transport->writable)
    {
        return false;
    }

    transport->accepted++;

    return true;
}

void setUp(void)
{
    iec104_send_frame_Stub(send_frame);
    iec104_get_uptime_ms_IgnoreAndReturn(0U);
}

static void open_session(iec104_session_t *session, transport_t *transport)
{
    static uint32_t send_times_ms[1];
    const iec104_session_config_t config = {
        .k = 1U, .w = 1U, .t1_ms = 100U, .t2_ms = 10U, .send_times_ms = send_times_ms,
        .send_time_capacity = 1U
    };

    active_transport = transport;

    TEST_ASSERT_TRUE(iec104_session_open(session, &config));
}

/**
 * @brief Alim ayarlari oturum acilirken ve saat okunmadan denetlenir.
 * On kosul: Onceki baglantinin kapanis nedeni saklaniyor.
 * Yontem:   Gecersiz t1, w ve t2 ile ac, sonra ayarlari duzelt.
 * Beklenen: Retlerde onceki durum korunur. Gecerli ayarda yeni oturum STOPPED olur.
 * Kaynak:   iec104_session_open() yapilandirma sozlesmesi.
 */
void test_open_rejects_invalid_receive_configuration(void)
{
    uint32_t send_times_ms[1];
    iec104_session_config_t config = { .k = 1U, .w = 1U, .t2_ms = 5U, .send_times_ms = send_times_ms,
                                       .send_time_capacity = 1U };
    iec104_session_t session = { .state = IEC104_SESSION_CLOSED, .close_reason = IEC104_SESSION_CLOSE_INVALID_ACK,
                                 .receive_sequence = 12U };

    TEST_ASSERT_FALSE(iec104_session_open(NULL, &config));
    TEST_ASSERT_FALSE(iec104_session_open(&session, &config));
    config.t1_ms = 20U;
    config.w = 0U;
    TEST_ASSERT_FALSE(iec104_session_open(&session, &config));
    config.w = 32768U;
    TEST_ASSERT_FALSE(iec104_session_open(&session, &config));
    config.w = 32767U;
    config.t2_ms = 0U;
    TEST_ASSERT_FALSE(iec104_session_open(&session, &config));
    config.t2_ms = 20U;
    TEST_ASSERT_FALSE(iec104_session_open(&session, &config));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_ACK, session.close_reason);
    TEST_ASSERT_EQUAL_UINT16(12U, session.receive_sequence);

    config.t2_ms = 19U;
    TEST_ASSERT_TRUE(iec104_session_open(&session, &config));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_NONE, session.close_reason);
    TEST_ASSERT_EQUAL_UINT16(0U, session.receive_sequence);
}

/**
 * @brief Basarisiz acilis onceki baglantinin oturumunu kullanilmaz birakir.
 * On kosul: Oturum onceki TCP baglantisi icin acik ve sira numarasi ilerlemis.
 * Yontem:   Gecersiz yapilandirmayla yeniden ac, ardindan STARTDT_ACT ver.
 * Beklenen: Acilis false doner, oturum CLOSED olur, STARTDT reddedilir ve TX cagrilmaz.
 * Kaynak:   iec104_session_open() sozlesmesi; eski sira numaralari yeni baglantida kullanilmamali.
 */
void test_failed_open_leaves_previous_session_unusable(void)
{
    transport_t transport = { .writable = true, .first_frame = startdt_con };
    iec104_session_t session = {0};
    static uint32_t send_times_ms[1];
    const iec104_session_config_t invalid_config = {
        .k = 0U, .w = 1U, .t1_ms = 100U, .t2_ms = 10U, .send_times_ms = send_times_ms,
        .send_time_capacity = 1U
    };

    open_session(&session, &transport);
    session.receive_sequence = 5U;
    TEST_ASSERT_FALSE(iec104_session_open(&session, &invalid_config));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);

    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);
}

/**
 * @brief Tam STARTDT_ACT, kabul edilen STARTDT_CON ile aktarimi baslatir.
 * On kosul: Yeni TCP oturumu ve yazilabilir tasima.
 * Yontem:   STARTDT_ACT cercevesini APCI uzerinden oturuma ver, poll cagir.
 * Beklenen: Poll oncesi STOPPED, onaydan sonra STARTED. Yanit bir kez kabul edilir.
 * Kaynak:   IEC 104 referansi bolum 3 ve 13, STARTDT.
 */
void test_startdt_received_from_tcp_starts_transfer_after_confirmation(void)
{
    transport_t transport = { .writable = true, .first_frame = startdt_con };
    iec104_session_t session = {0};
    open_session(&session, &transport);

    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_APCI_OK, apci.status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);

    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT(1U, transport.accepted);

    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
}

/**
 * @brief Dolu tasimada onay bekler ve aktarim STOPPED kalir.
 * On kosul: Yeni TCP oturumu ve dolu tasima.
 * Yontem:   Onayi iki kere reddet, ardindan tasimayi acip poll cagir.
 * Beklenen: Her redde durum STOPPED. Onay kabul edilince STARTED ve bir kabul.
 * Kaynak:   iec104_session_poll sozlesmesi ve mevcut core flush_control akisi.
 */
void test_startdt_waits_until_transport_accepts_confirmation(void)
{
    transport_t transport = { .first_frame = startdt_con };
    iec104_session_t session = {0};
    open_session(&session, &transport);
    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(0U, transport.accepted);

    transport.writable = true;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT(3U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(1U, transport.accepted);
}

/**
 * @brief Tekrarlanan STARTDT mevcut aktarimi kesmeden yeniden onaylanir.
 * On kosul: Oturum aktif, ilk onay gonderime kabul edilmis.
 * Yontem:   Tasima doluyken STARTDT_ACT'i iki kez ver, ardindan tasimayi ac.
 * Beklenen: Beklerken STARTED korunur, bekleyen istekler icin bir onay gonderilir.
 * Kaynak:   iec104_session_handle_apci sozlesmesi ve mevcut core flush_control akisi.
 */
void test_repeated_startdt_gets_another_confirmation_without_stopping_transfer(void)
{
    transport_t transport = { .writable = true, .first_frame = startdt_con };
    iec104_session_t session = {0};
    open_session(&session, &transport);
    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT(1U, transport.accepted);

    transport.writable = false;
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT(1U, transport.accepted);

    transport.writable = true;
    iec104_session_poll(&session);
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT(2U, transport.accepted);
    TEST_ASSERT_EQUAL_UINT(3U, transport.attempts);
}

/**
 * @brief Beklenmeyen U yaniti reddedilir, bozuk U cercevesi oturumu kapatir.
 * On kosul: Oturum STOPPED, tasima yazilabilir.
 * Yontem:   STARTDT_CON ve bozuk STARTDT_ACT sonucunu oturuma ver.
 * Beklenen: Ilk ret oturumu acik birakir, ikinci ret INVALID_FRAME ile kapatir.
 * Kaynak:   IEC 104 referansi bolum 3 ve iec104_session_handle_apci sozlesmesi.
 */
void test_unexpected_and_invalid_u_frames_have_different_close_behavior(void)
{
    const uint8_t malformed[] = {0x68U, 4U, 0x07U, 0U, 0U, 1U};
    transport_t transport = { .writable = true, .first_frame = startdt_con };
    iec104_session_t session = {0};
    open_session(&session, &transport);

    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_con, sizeof(startdt_con));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_NONE, session.close_reason);

    apci = iec104_frame_parse_apci(malformed, sizeof(malformed));
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));

    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, session.close_reason);
}

/**
 * @brief TESTFR_ACT, aktarim kapaliyken TESTFR_CON ile yanitlanir.
 * On kosul: Oturum STOPPED, tasima yazilabilir.
 * Yontem:   Gecerli TESTFR_ACT istegi ver ve iki kez poll cagir.
 * Beklenen: TESTFR_CON bir kez kabul edilir, oturum STOPPED kalir.
 * Kaynak:   IEC 104 referansi bolum 3 ve 13, TESTFR.
 */
void test_testfr_confirms_without_starting_transfer(void)
{
    transport_t transport = { .writable = true, .first_frame = testfr_con };
    iec104_session_t session = {0};
    open_session(&session, &transport);
    iec104_apci_result_t apci = iec104_frame_parse_apci(testfr_act, sizeof(testfr_act));

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);
    iec104_session_poll(&session);

    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(1U, transport.accepted);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
}

/**
 * @brief Dolu tasimada TESTFR_CON bekler ve aktif aktarim surer.
 * On kosul: Oturum STARTED, tasima dolu.
 * Yontem:   TESTFR_ACT istegi ver, ilk poll'u reddet, tasimayi ac ve tekrar poll cagir.
 * Beklenen: Ilk deneme reddedilir, sonraki deneme TESTFR_CON'u kabul eder.
 *           Oturum her iki denemede de STARTED kalir.
 * Kaynak:   IEC 104 referansi bolum 3 ve mevcut core flush_control akisi.
 */
void test_testfr_retries_after_tx_rejection_without_stopping_transfer(void)
{
    transport_t transport = { .first_frame = testfr_con };
    iec104_session_t session = {0};
    open_session(&session, &transport);
    session.state = IEC104_SESSION_STARTED;
    iec104_apci_result_t apci = iec104_frame_parse_apci(testfr_act, sizeof(testfr_act));

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(1U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(0U, transport.accepted);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);

    transport.writable = true;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(1U, transport.accepted);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
}

/**
 * @brief Iki onay birlikte bekleyebilir ve TESTFR_CON once gonderilir.
 * On kosul: Oturum STOPPED, tasima yazilabilir.
 * Yontem:   Poll oncesinde STARTDT_ACT ve TESTFR_ACT istegi ver.
 * Beklenen: TESTFR_CON ve STARTDT_CON birer kez bu sirayla kabul edilir. Oturum STARTED olur.
 * Kaynak:   iec104_session_poll sozlesmesi ve mevcut core flush_control sirasi.
 */
void test_poll_sends_both_pending_confirmations(void)
{
    transport_t transport = { .writable = true, .first_frame = testfr_con, .next_frame = startdt_con };
    iec104_session_t session = {0};
    open_session(&session, &transport);
    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    apci = iec104_frame_parse_apci(testfr_act, sizeof(testfr_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));

    iec104_session_poll(&session);
    iec104_session_poll(&session);

    TEST_ASSERT_EQUAL_UINT(2U, transport.attempts);
    TEST_ASSERT_EQUAL_UINT(2U, transport.accepted);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
}

/**
 * @brief Sifirlanmis ama acilmamis oturum her istegi reddeder.
 * On kosul: Oturum nesnesi sifirlanmis, iec104_session_open() cagrilmamis.
 * Yontem:   STARTDT_ACT ver, poll cagir ve ASDU gondermeyi dene.
 * Beklenen: Istekler reddedilir, TX cagrilmaz. Durum CLOSED, neden NONE kalir.
 * Kaynak:   iec104_session_state_t sifir degeri sozlesmesi.
 */
void test_unopened_session_rejects_everything(void)
{
    const uint8_t asdu[] = {100U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 20U};
    transport_t transport = { .writable = true, .first_frame = startdt_con };
    iec104_session_t session = {0};
    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));

    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, transport.attempts);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_NONE, session.close_reason);
}

/*** end of file ***/

