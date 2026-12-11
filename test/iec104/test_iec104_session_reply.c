/*
 * test_iec104_session_reply.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Oturumun tek komut yaniti yuvasini, ACT_TERM devrini ve yuva doluyken alim akisini sinar.
 */

#include "unity.h"
#include "mock_iec104_port.h"
#include "iec104_frame.h"
#include "iec104_session.h"

#include <string.h>

#define MAX_TX_FRAMES    8U
#define T1_MS            1000U

/* C_SC_NA_1 yanitlari: IOA=1, SCO=0x01. COT=7 olumlu ACT_CON, 0x47 olumsuz ACT_CON. */
static const uint8_t act_con[]      = {0x2DU, 1U, 0x07U, 0U, 1U, 0U, 1U, 0U, 0U, 0x01U};
static const uint8_t negative_con[] = {0x2DU, 1U, 0x47U, 0U, 1U, 0U, 1U, 0U, 0U, 0x01U};
static const uint8_t act_term_asdu[] = {0x2DU, 1U, 0x0AU, 0U, 1U, 0U, 1U, 0U, 0U, 0x01U};
static const uint8_t event_asdu[]   = {0x01U, 1U, 0x03U, 0U, 1U, 0U, 0x10U, 0U, 0U, 0x01U};

static const uint8_t startdt_act[] = {0x68U, 4U, 0x07U, 0U, 0U, 0U};
static const uint8_t startdt_con[] = {0x68U, 4U, 0x0BU, 0U, 0U, 0U};
static const uint8_t stopdt_act[]  = {0x68U, 4U, 0x13U, 0U, 0U, 0U};
static const uint8_t stopdt_con[]  = {0x68U, 4U, 0x23U, 0U, 0U, 0U};
static const uint8_t testfr_act[]  = {0x68U, 4U, 0x43U, 0U, 0U, 0U};
static const uint8_t testfr_con[]  = {0x68U, 4U, 0x83U, 0U, 0U, 0U};

typedef struct
{
    bool        is_writable;
    uint32_t    send_delay_ms;
    size_t      frame_count;
    size_t      frame_lens[MAX_TX_FRAMES];
    uint8_t     frames[MAX_TX_FRAMES][IEC104_APDU_MAX_LEN];
} transport_t;

static transport_t      transport;
static uint32_t         now_ms;
static uint32_t         send_times_ms[2];
static iec104_session_t session;

static bool send_frame(void *tx_context, const uint8_t *frame, size_t frame_len, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_PTR(&transport, tx_context);

    if (!transport.is_writable) {
        return false;
    }

    TEST_ASSERT_LESS_THAN_UINT(MAX_TX_FRAMES, transport.frame_count);
    memcpy(transport.frames[transport.frame_count], frame, frame_len);
    transport.frame_lens[transport.frame_count] = frame_len;
    transport.frame_count++;

    /* TX cagrisi suren islem saati ilerletir; kabul sonrasi okunan saat bunu gormelidir. */
    now_ms += transport.send_delay_ms;

    return true;
}

static uint32_t get_time_ms(int call_count)
{
    (void)call_count;

    return now_ms;
}

void setUp(void)
{
    now_ms = 0U;
    memset(&transport, 0, sizeof(transport));
    transport.is_writable = true;
    iec104_send_frame_Stub(send_frame);
    iec104_get_uptime_ms_Stub(get_time_ms);
}

/* Kutuphane girisinin oturum adimlari: APCI cozulur, oturuma verilir ve bekleyen yanit gonderilir. asdu_type,
 * yalniz kabul edilen ve oturumu acik birakan I cercevesinde doludur; dolu yuva REPLY_OVERLOAD ile kapatir. */
typedef struct
{
    iec104_session_result_t session_result;
    uint16_t                asdu_type;      /* IEC104_ASDU_TYPE_NONE bir bayta sigmaz. */
} receive_result_t;

static receive_result_t receive(const uint8_t *frame, size_t frame_len)
{
    receive_result_t     result = { .session_result = IEC104_SESSION_REJECTED, .asdu_type = IEC104_ASDU_TYPE_NONE };
    iec104_apci_result_t apci   = iec104_frame_parse_apci(frame, frame_len);

    result.session_result = iec104_session_handle_apci(&session, &apci);
    iec104_session_send_pending(&session);

    bool is_i_frame = (apci.format == IEC104_APCI_I) && (result.session_result == IEC104_SESSION_ACCEPTED);

    if (is_i_frame && (session.state != IEC104_SESSION_CLOSED))
    {
        if (session.reply_len != 0U) {
            iec104_session_close(&session, IEC104_SESSION_CLOSE_REPLY_OVERLOAD);
        } else {
            result.asdu_type = frame[IEC104_APCI_LEN];
        }
    }

    return result;
}

/* Bos olay gonderimi, sira testi icin pencereyi doldurur. t3 kapali, w yuksek tutulur. */
static void start_session(uint16_t k)
{
    const iec104_session_config_t config = {
        .k = k, .w = 8U, .t1_ms = T1_MS, .t2_ms = 500U, .t3_ms = 0U,
        .send_times_ms = send_times_ms, .send_time_capacity = 2U, .tx_context = &transport
    };

    TEST_ASSERT_TRUE(iec104_session_open(&session, &config));
    (void)receive(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    transport.frame_count = 0U;
}

static receive_result_t receive_ack(uint16_t nr)
{
    const uint8_t frame[] = {0x68U, 4U, 0x01U, 0U, (uint8_t)(nr << 1U), (uint8_t)(nr >> 7U)};

    return receive(frame, sizeof(frame));
}

/* SCADA'dan C_SC_NA_1 execute komutu; N(S) ve N(R) verilen degerlerdir. */
static receive_result_t receive_command(uint16_t ns, uint16_t nr)
{
    const uint8_t frame[] = {
        0x68U, 0x0EU, (uint8_t)(ns << 1U), (uint8_t)(ns >> 7U), (uint8_t)(nr << 1U), (uint8_t)(nr >> 7U),
        0x2DU, 1U, 0x06U, 0U, 1U, 0U, 1U, 0U, 0U, 0x01U
    };

    return receive(frame, sizeof(frame));
}

/* Gonderilen I cercevesinin N(S) degerini ve ASDU'sunu dogrular. */
static void assert_i_frame(size_t index, uint16_t ns, const uint8_t *asdu, size_t asdu_len)
{
    TEST_ASSERT_LESS_THAN_UINT(transport.frame_count, index);
    TEST_ASSERT_EQUAL_UINT(asdu_len + IEC104_APCI_LEN, transport.frame_lens[index]);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(ns << 1U), transport.frames[index][2]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(asdu, &transport.frames[index][IEC104_APCI_LEN], asdu_len);
}

/* k=1 penceresini bir olayla doldurur ve yaniti yuvaya alir. */
static void fill_window_and_queue_reply(bool should_send_act_term)
{
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, event_asdu, sizeof(event_asdu)));
    TEST_ASSERT_TRUE(iec104_session_send_reply(&session, act_con, sizeof(act_con), should_send_act_term));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(sizeof(act_con), session.reply_len);
}

/**
 * @brief Pencere bosken yanit hemen gonderilir.
 * On kosul: Aktarim basladi, k=2.
 * Yontem:   ACT_CON yanitini ACT_TERM istemeden ver.
 * Beklenen: true; tek I cercevesi N(S)=0 ile gider, yuva bos kalir.
 * Kaynak:   Eski iec104.c send_command_reply() hemen gonderim yolu.
 */
void test_reply_is_sent_immediately_when_window_is_free(void)
{
    start_session(2U);

    TEST_ASSERT_TRUE(iec104_session_send_reply(&session, act_con, sizeof(act_con), false));

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 0U, act_con, sizeof(act_con));
    TEST_ASSERT_EQUAL_UINT(0U, session.reply_len);
    TEST_ASSERT_EQUAL_UINT16(1U, session.send_sequence);
}

/**
 * @brief Pencere doluyken yanit yuvada bekler ve S onayindan sonra gider.
 * On kosul: k=1 ve onaylanmamis bir olay var.
 * Yontem:   Yaniti ver, sonra SCADA'dan N(R)=1 tasiyan S onayi gonder.
 * Beklenen: Yanit once saklanir; S onayi isleyen alim akisi yaniti N(S)=1 ile gonderir.
 * Kaynak:   Eski iec104.c poll_command_reply().
 */
void test_reply_waits_in_slot_until_ack_opens_window(void)
{
    start_session(1U);
    fill_window_and_queue_reply(false);

    receive_result_t result = receive_ack(1U);

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_i_frame(1U, 1U, act_con, sizeof(act_con));
    TEST_ASSERT_EQUAL_UINT(0U, session.reply_len);
}

/**
 * @brief ACT_CON ve ACT_TERM ardisik gider.
 * On kosul: k=2, pencere bos.
 * Yontem:   ACT_CON yanitini ACT_TERM isteyerek ver.
 * Beklenen: Iki I cercevesi: N(S)=0 ile COT=7, N(S)=1 ile COT=10; yuva bos.
 * Kaynak:   Eski iec104.c handle_relay_command() execute tamamlama yolu (aea38b1).
 */
void test_act_con_and_act_term_are_sent_back_to_back(void)
{
    start_session(2U);

    TEST_ASSERT_TRUE(iec104_session_send_reply(&session, act_con, sizeof(act_con), true));

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_i_frame(0U, 0U, act_con, sizeof(act_con));
    assert_i_frame(1U, 1U, act_term_asdu, sizeof(act_term_asdu));
    TEST_ASSERT_EQUAL_UINT(0U, session.reply_len);
}

/**
 * @brief ACT_TERM suresi ACT_CON TX'e kabul edildikten sonra yeniden baslar.
 * On kosul: k=1, t1=1000 ms. Olay t=0'da gitti, yanit t=0'da yuvaya alindi.
 * Yontem:   t=600'de olayi onayla; TX, ACT_CON'u kabul ederken saati 1 ms ilerletir (t=601).
 *           t=700'de ACT_CON'u onayla ama TX'i kapat; t=1100, t=1600 ve t=1601'de poll cagir.
 * Beklenen: t=1100'de acik (ilk baslangica gore t1 dolmus olurdu); t=1600'de acik (TX oncesi
 *           okunan saate gore dolmus olurdu); t=1601'de REPLY_TIMEOUT.
 * Kaynak:   Eski iec104.c poll_command_reply() icindeki queued_at yenilemesi.
 */
void test_act_term_timer_restarts_when_act_con_is_accepted(void)
{
    start_session(1U);
    fill_window_and_queue_reply(true);

    now_ms                  = 600U;
    transport.send_delay_ms = 1U;
    (void)receive_ack(1U);
    transport.send_delay_ms = 0U;
    TEST_ASSERT_EQUAL_UINT32(601U, now_ms);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_i_frame(1U, 1U, act_con, sizeof(act_con));
    TEST_ASSERT_EQUAL_UINT(sizeof(act_con), session.reply_len);

    now_ms = 700U;
    transport.is_writable = false;
    (void)receive_ack(2U);
    TEST_ASSERT_EQUAL_UINT16(session.send_sequence, session.oldest_unacked_sequence);

    now_ms = 1100U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);

    now_ms = 1600U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);

    now_ms = 1601U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_REPLY_TIMEOUT, session.close_reason);
}

/**
 * @brief Yuva doluyken kabul edilen I cercevesi oturumu kapatir.
 * On kosul: k=1, yanit yuvada; gelen komut pencereyi acmiyor (N(R)=0).
 * Yontem:   SCADA'dan C_SC_NA_1 komutu ver.
 * Beklenen: REPLY_OVERLOAD; ASDU sonucu donmez, TX'e yeni cerceve gitmez.
 * Kaynak:   Eski iec104.c iec104_process_i_frame() dolu yuva denetimi.
 */
void test_accepted_command_with_pending_reply_closes_session(void)
{
    start_session(1U);
    fill_window_and_queue_reply(false);

    receive_result_t result = receive_command(0U, 0U);

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_NONE, result.asdu_type);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_REPLY_OVERLOAD, session.close_reason);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
}

/**
 * @brief Komutun N(R) alani yuvayi bosaltirsa komut uygulamaya verilir.
 * On kosul: k=1, ACT_TERM istenmemis yanit yuvada.
 * Yontem:   Olayi onaylayan N(R)=1 ile C_SC_NA_1 komutu ver.
 * Beklenen: Bekleyen yanit gider, oturum acik kalir ve komut sonucu doner.
 * Kaynak:   Eski iec104.c: poll_command_reply() dolu yuva denetiminden once calisir.
 */
void test_command_ack_that_drains_slot_delivers_command(void)
{
    start_session(1U);
    fill_window_and_queue_reply(false);

    receive_result_t result = receive_command(0U, 1U);

    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_C_SC_NA_1, result.asdu_type);
    assert_i_frame(1U, 1U, act_con, sizeof(act_con));
    TEST_ASSERT_EQUAL_UINT(0U, session.reply_len);
}

/**
 * @brief k=1'de ACT_CON gider ama ACT_TERM yuvada kalirsa yeni komut islenmez.
 * On kosul: k=1, ACT_TERM istenmis ACT_CON yuvada.
 * Yontem:   Olayi onaylayan N(R)=1 ile C_SC_NA_1 komutu ver.
 * Beklenen: ACT_CON gider; ACT_TERM pencere doldugu icin kalir; REPLY_OVERLOAD, ASDU sonucu yok.
 * Kaynak:   Eski iec104.c dolu yuva denetimi ve has_termination akisi.
 */
void test_act_term_left_in_slot_blocks_next_command(void)
{
    start_session(1U);
    fill_window_and_queue_reply(true);

    receive_result_t result = receive_command(0U, 1U);

    assert_i_frame(1U, 1U, act_con, sizeof(act_con));
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_NONE, result.asdu_type);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_REPLY_OVERLOAD, session.close_reason);
}

/**
 * @brief Yuva doluyken S ve U cerceveleri oturumu kapatmaz.
 * On kosul: k=1, yanit yuvada.
 * Yontem:   Pencereyi acmayan S onayi (N(R)=0) ve TESTFR_ACT ver.
 * Beklenen: Ikisi de kabul edilir, TESTFR_CON gider, oturum acik ve yanit yuvada kalir.
 * Kaynak:   Eski iec104.c: dolu yuva denetimi yalniz I cercevesi yolundadir.
 */
void test_s_and_u_frames_with_pending_reply_keep_session_open(void)
{
    start_session(1U);
    fill_window_and_queue_reply(false);

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive_ack(0U).session_result);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, receive(testfr_act, sizeof(testfr_act)).session_result);

    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr_con, transport.frames[1], sizeof(testfr_con));
    TEST_ASSERT_EQUAL_UINT(sizeof(act_con), session.reply_len);
}

/**
 * @brief Yuva doluyken olay gonderilmez; once komut yaniti gider.
 * On kosul: k=2, TX ilk denemede kapali, yanit yuvada.
 * Yontem:   TX'i ac, olay gondermeyi dene, poll cagir, olayi yeniden gonder.
 * Beklenen: Ilk olay denemesi false ve TX'e gitmez; poll yaniti N(S)=0 ile, olay N(S)=1 ile gider.
 * Kaynak:   Eski iec104.c: kuyruktaki komut yaniti diger gonderimlerden once gider.
 */
void test_event_waits_while_reply_is_pending(void)
{
    start_session(2U);
    transport.is_writable = false;
    TEST_ASSERT_TRUE(iec104_session_send_reply(&session, act_con, sizeof(act_con), false));
    TEST_ASSERT_EQUAL_UINT(sizeof(act_con), session.reply_len);

    transport.is_writable = true;
    TEST_ASSERT_FALSE(iec104_session_send_asdu(&session, event_asdu, sizeof(event_asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    iec104_session_poll(&session);
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, event_asdu, sizeof(event_asdu)));

    assert_i_frame(0U, 0U, act_con, sizeof(act_con));
    assert_i_frame(1U, 1U, event_asdu, sizeof(event_asdu));
}

/* k=1'de olay ve yanit bekliyorken STOPDT_ACT ve olayin onayi ile aktarimi durdurur. */
static void stop_transfer_with_pending_reply(void)
{
    start_session(1U);
    fill_window_and_queue_reply(false);

    now_ms = 100U;
    (void)receive(stopdt_act, sizeof(stopdt_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPING, session.state);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);

    now_ms = 200U;
    (void)receive_ack(1U);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frames[1], sizeof(stopdt_con));
    TEST_ASSERT_EQUAL_UINT(sizeof(act_con), session.reply_len);
}

/**
 * @brief STARTDT t1 dolmadan gelirse bekleyen yanit STARTDT_CON'dan sonra gider.
 * On kosul: k=1, t1=1000 ms; olay ve yanit t=0'da, STOPDT_ACT t=100'de.
 * Yontem:   t=200'de olayi onayla (STOPDT_CON gider), t=300'de STARTDT_ACT ver.
 * Beklenen: STOPDT_CON yanit yuvasini beklemez; STARTDT_CON ve ardindan yanit N(S)=1 ile gider.
 * Kaynak:   Eski iec104.c poll_command_reply() link_active kosulu.
 */
void test_pending_reply_is_sent_after_restart_within_t1(void)
{
    stop_transfer_with_pending_reply();

    now_ms = 300U;
    (void)receive(startdt_act, sizeof(startdt_act));

    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[2], sizeof(startdt_con));
    assert_i_frame(3U, 1U, act_con, sizeof(act_con));
    TEST_ASSERT_EQUAL_UINT(0U, session.reply_len);
}

/**
 * @brief Aktarim durmusken t1 dolarsa oturum REPLY_TIMEOUT ile kapanir.
 * On kosul: Yanit t=0'da yuvaya alindi, aktarim t=200'de durdu.
 * Yontem:   t=999 ve t=1000'de poll cagir.
 * Beklenen: t=999'da acik, t=1000'de CLOSED ve REPLY_TIMEOUT.
 * Kaynak:   Eski iec104.c: t1 denetimi link_active denetiminden once yapilir.
 */
void test_pending_reply_closes_session_when_t1_expires_while_stopped(void)
{
    stop_transfer_with_pending_reply();

    now_ms = T1_MS - 1U;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);

    now_ms = T1_MS;
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_REPLY_TIMEOUT, session.close_reason);
}

/**
 * @brief Dolu yuvaya ikinci yanit oturumu kapatir.
 * On kosul: k=1, yanit yuvada.
 * Yontem:   Ikinci yaniti ver.
 * Beklenen: false, CLOSED ve REPLY_OVERLOAD; ilk yanit yuvada degismeden kalir.
 * Kaynak:   Eski iec104.c send_command_reply() ikinci yanit yolu.
 */
void test_second_reply_while_slot_is_full_closes_session(void)
{
    start_session(1U);
    fill_window_and_queue_reply(false);

    TEST_ASSERT_FALSE(iec104_session_send_reply(&session, negative_con, sizeof(negative_con), false));

    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_REPLY_OVERLOAD, session.close_reason);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(act_con, session.reply_asdu, sizeof(act_con));
}

/**
 * @brief Gecersiz ACT_TERM istegi ve aktarim disi yanit reddedilir.
 * On kosul: Oturum acik; once aktarim baslamamis, sonra baslamis.
 * Yontem:   STOPPED durumunda yanit ver; STARTED durumunda olumsuz ACT_CON ve ACT_TERM ile
 *           ACT_TERM bayragi ver; NULL ve kisa ASDU ver.
 * Beklenen: Hepsi false; TX'e cerceve gitmez, yuva bos, oturum durumu degismez.
 * Kaynak:   iec104_session_send_reply() sozlesmesi.
 */
void test_send_reply_rejects_invalid_requests(void)
{
    const iec104_session_config_t config = {
        .k = 2U, .w = 8U, .t1_ms = T1_MS, .t2_ms = 500U,
        .send_times_ms = send_times_ms, .send_time_capacity = 2U, .tx_context = &transport
    };

    TEST_ASSERT_TRUE(iec104_session_open(&session, &config));
    TEST_ASSERT_FALSE(iec104_session_send_reply(&session, act_con, sizeof(act_con), false));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);

    start_session(2U);
    TEST_ASSERT_FALSE(iec104_session_send_reply(&session, negative_con, sizeof(negative_con), true));
    TEST_ASSERT_FALSE(iec104_session_send_reply(&session, act_term_asdu, sizeof(act_term_asdu), true));
    TEST_ASSERT_FALSE(iec104_session_send_reply(&session, NULL, sizeof(act_con), false));
    TEST_ASSERT_FALSE(iec104_session_send_reply(&session, act_con, IEC104_ASDU_HEADER_LEN - 1U, false));
    TEST_ASSERT_FALSE(iec104_session_send_reply(NULL, act_con, sizeof(act_con), false));

    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, session.reply_len);
}

/*** end of file ***/
