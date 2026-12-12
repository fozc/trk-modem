/*
 * iec104_session.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kontrol isteklerini, I cercevesi gonderimini ve sira numaralarini yonetir.
 */

#include "iec104_session.h"

#include "iec104_log.h"
#include "iec104_port.h"

#include <string.h>

#define SEQUENCE_MODULUS  32768U
#define SEQUENCE_MASK     (SEQUENCE_MODULUS - 1U)

static uint16_t sequence_distance(uint16_t first, uint16_t next)
{
    return (uint16_t)(((uint32_t)next + SEQUENCE_MODULUS - first) & SEQUENCE_MASK);
}

static bool has_elapsed(uint32_t now_ms, uint32_t since_ms, uint32_t duration_ms)
{
    /* Isaretsiz fark, milisaniye sayaci sifira dondugunde de gecen sureyi verir. */

    return (uint32_t)(now_ms - since_ms) >= duration_ms;
}

static bool has_pending_u_reply(const iec104_session_t *session)
{
    /* STOPPING durumunda STOPDT_CON gonderilmeyi bekler. */
    return session->should_send_startdt_con || session->should_send_testfr_con ||
           (session->state == IEC104_SESSION_STOPPING);
}

/*
 * t1 dolmussa oturumu ilgili nedenle kapatir ve true doner. Yalniz tur girislerinde (handle_apci, poll)
 * cagrilir: tur t1 dolmadan basladiysa turdaki ACK ve gonderimler tamamlanir, kapanis sonraki turdadir.
 */
static bool close_if_t1_expired(iec104_session_t *session, uint32_t now_ms)
{
    iec104_session_close_reason_t reason;
    uint32_t idle_ms = (uint32_t)(now_ms - session->last_rx_ms);

    /* Halka dizinin basinda en eski onaysiz I cercevesinin gonderim zamani var. */
    if ((session->oldest_unacked_sequence != session->send_sequence) &&
        has_elapsed(now_ms, session->config.send_times_ms[session->oldest_send_time_index], session->config.t1_ms))
    {
        reason = IEC104_SESSION_CLOSE_ACK_TIMEOUT;
        IEC104_LOG_ERR("IEC104 Oturum: t1 doldu, I cercevesinin onayi gelmedi, ns=%u\r\n",
                       (unsigned int)session->oldest_unacked_sequence);
    }
    else if (session->is_waiting_testfr_con && has_elapsed(now_ms, session->testfr_sent_ms, session->config.t1_ms))
    {
        reason = IEC104_SESSION_CLOSE_TESTFR_TIMEOUT;
        IEC104_LOG_ERR("IEC104 Oturum: t1 doldu, TESTFR_CON gelmedi\r\n");
    }
    else if (has_pending_u_reply(session) &&
             has_elapsed(now_ms, session->u_reply_pending_since_ms, session->config.t1_ms))
    {
        reason = IEC104_SESSION_CLOSE_REPLY_TIMEOUT;
        IEC104_LOG_ERR("IEC104 Oturum: t1 doldu, U yaniti gonderilemedi\r\n");
    }
    else if ((session->reply_len != 0U) &&
             has_elapsed(now_ms, session->reply_pending_since_ms, session->config.t1_ms))
    {
        reason = IEC104_SESSION_CLOSE_REPLY_TIMEOUT;
        IEC104_LOG_ERR("IEC104 Oturum: t1 doldu, komut yaniti gonderilemedi\r\n");
    }
    else if ((session->unacked_rx_count > 0U) &&
             has_elapsed(now_ms, session->first_unacked_rx_ms, session->config.t1_ms))
    {
        reason = IEC104_SESSION_CLOSE_REPLY_TIMEOUT;
        IEC104_LOG_ERR("IEC104 Oturum: t1 doldu, alim onayi gonderime kabul edilmedi, nr=%u\r\n",
                       (unsigned int)session->receive_sequence);
    }
    else if ((session->config.t3_ms > 0U) && !session->is_waiting_testfr_con && (idle_ms >= session->config.t3_ms) &&
             ((idle_ms - session->config.t3_ms) >= session->config.t1_ms))
    {
        reason = IEC104_SESSION_CLOSE_TESTFR_TIMEOUT;
        IEC104_LOG_ERR("IEC104 Oturum: t1 doldu, TESTFR_ACT gonderime kabul edilmedi\r\n");
    }
    else
    {
        return false;
    }

    iec104_session_close(session, reason);

    return true;
}

/*
 * I/S cercevesinin N(S) ve N(R) alanlarini denetler, gecerliyse sayaclari ilerletir.
 * Veri aktarimi acik degilse veya alanlardan biri gecersizse oturumu kapatip false doner; sayaclar degismez.
 */
static bool update_sequence_numbers(iec104_session_t *session, const iec104_apci_result_t *apci, uint32_t now_ms)
{
    bool is_i_format  = apci->format == IEC104_APCI_I;
    bool is_stopping_ack = (session->state == IEC104_SESSION_STOPPING) && (apci->format == IEC104_APCI_S);
    if ((session->state != IEC104_SESSION_STARTED) && !is_stopping_ack)
    {
        IEC104_LOG_WARN("IEC104 Oturum: Veri aktarimi kapaliyken I/S cercevesi alindi\r\n");
        iec104_session_close(session, IEC104_SESSION_CLOSE_NOT_STARTED);

        return false;
    }

    if (is_i_format && (apci->send_sequence != session->receive_sequence))
    {
        IEC104_LOG_WARN("IEC104 Oturum: N(S) gecersiz, gelen=%u beklenen=%u\r\n",
                        (unsigned int)apci->send_sequence, (unsigned int)session->receive_sequence);
        iec104_session_close(session, IEC104_SESSION_CLOSE_SEQUENCE_ERROR);

        return false;
    }

    uint16_t unacked_tx_count = sequence_distance(session->oldest_unacked_sequence, session->send_sequence);
    uint16_t ack_count        = sequence_distance(session->oldest_unacked_sequence, apci->receive_sequence);
    if ((apci->receive_sequence > SEQUENCE_MASK) || (ack_count > unacked_tx_count))
    {
        IEC104_LOG_WARN("IEC104 Oturum: N(R) gecersiz, gelen=%u son_onay=%u sonraki_ns=%u\r\n",
                        (unsigned int)apci->receive_sequence, (unsigned int)session->oldest_unacked_sequence,
                        (unsigned int)session->send_sequence);
        iec104_session_close(session, IEC104_SESSION_CLOSE_INVALID_ACK);

        return false;
    }

    /* Kismi ACK yalniz halka dizinin basini ilerletir. Kalan I'larin zamani korunur. */
    if (ack_count > 0U)
    {
        /* Izlenen cerceve, onaylanan araligin icindeyse teslim edilmistir. Uzaklik onay ilerlemeden olculur. */
        if (session->is_tracking_ack &&
            (sequence_distance(session->oldest_unacked_sequence, session->tracked_sequence) <= ack_count))
        {
            session->is_tracking_ack         = false;
            session->is_tracked_ack_received = true;
        }

        session->oldest_send_time_index  = (session->oldest_send_time_index + ack_count) % session->config.k;
        session->oldest_unacked_sequence = apci->receive_sequence;
    }

    IEC104_LOG("IEC104 Oturum: N(R)=%u alindi, onaylanan=%u bekleyen=%u\r\n",
               (unsigned int)apci->receive_sequence, (unsigned int)ack_count,
               (unsigned int)(unacked_tx_count - ack_count));

    if (is_i_format)
    {
        if (session->unacked_rx_count == 0U) {
            session->first_unacked_rx_ms = now_ms;
        }

        if (session->unacked_rx_count < UINT16_MAX) {
            session->unacked_rx_count++;
        }

        session->receive_sequence = (uint16_t)(((uint32_t)session->receive_sequence + 1U) & SEQUENCE_MASK);
        IEC104_LOG("IEC104 Oturum: I cercevesi kabul edildi, ns=%u sonraki_nr=%u\r\n",
                   (unsigned int)apci->send_sequence, (unsigned int)session->receive_sequence);
    }

    return true;
}

/* U yanitlari I cercevelerinden once gider; aktarim baslamadan I gonderilmez. */
static bool can_send_i_frame(const iec104_session_t *session)
{
    return (session->state == IEC104_SESSION_STARTED) && !session->should_send_startdt_con &&
           !session->should_send_testfr_con;
}

static bool has_send_window(const iec104_session_t *session)
{
    return sequence_distance(session->oldest_unacked_sequence, session->send_sequence) < session->config.k;
}

/* ASDU'yu I cercevesi olarak TX'e verir. Cagiran aktarim durumunu ve gonderim penceresini denetlemistir. */
static bool send_i_frame(iec104_session_t *session, const uint8_t *asdu, size_t asdu_len)
{
    uint16_t unacked_tx_count = sequence_distance(session->oldest_unacked_sequence, session->send_sequence);

    /* Sira numaralari kontrol alanina bir bit sola kaydirilarak yazilir. */
    uint16_t send_control    = (uint16_t)((uint32_t)session->send_sequence << 1U);
    uint16_t receive_control = (uint16_t)((uint32_t)session->receive_sequence << 1U);
    uint8_t frame[IEC104_APDU_MAX_LEN];
    frame[0] = IEC104_FRAME_START_BYTE;
    frame[1] = (uint8_t)(asdu_len + IEC104_CONTROL_LEN);
    frame[2] = (uint8_t)send_control;
    frame[3] = (uint8_t)(send_control >> 8U);
    frame[4] = (uint8_t)receive_control;
    frame[5] = (uint8_t)(receive_control >> 8U);
    (void)memcpy(&frame[IEC104_APCI_LEN], asdu, asdu_len);

    if (!iec104_send_frame(frame, asdu_len + IEC104_APCI_LEN))
    {
        IEC104_LOG("IEC104 Oturum: TX I cercevesini kabul etmedi, ns=%u\r\n", (unsigned int)session->send_sequence);

        return false;
    }

    /* t1 suresi I cercevesi TX'e kabul edilince baslar. */
    size_t send_time_index = (session->oldest_send_time_index + unacked_tx_count) % session->config.k;
    session->config.send_times_ms[send_time_index] = iec104_get_uptime_ms();
    IEC104_LOG("IEC104 Oturum: I cercevesi gonderime kabul edildi, ns=%u nr=%u\r\n",
               (unsigned int)session->send_sequence, (unsigned int)session->receive_sequence);

    session->send_sequence    = (uint16_t)(((uint32_t)session->send_sequence + 1U) & SEQUENCE_MASK);
    session->unacked_rx_count = 0U;

    return true;
}

/*
 * Yuvadaki komut yanitini gonderir. ACT_CON gidince ayni kare ACT_TERM'e cevrilir ve suresi yeniden baslar.
 * Pencere dolu veya TX kabul etmezse yanit yuvada kalir; t1 karari tur girislerinde verilir.
 */
static void send_pending_reply(iec104_session_t *session)
{
    if ((session->reply_len == 0U) || !can_send_i_frame(session) || !has_send_window(session)) {
        return;
    }

    if (!send_i_frame(session, session->reply_asdu, session->reply_len)) {
        return;
    }

    if (session->should_send_act_term)
    {
        /* T biti korunur, P/N sifirlanir: ACT_TERM olumlu tamamlamadir.
         * Sure, I cercevesindeki t1 gibi ACT_CON TX'e kabul edildikten sonra okunan saatle baslar. */
        uint8_t test_bit = session->reply_asdu[IEC104_ASDU_COT_OFFSET] & (uint8_t)IEC104_COT_TEST_BIT;
        session->reply_asdu[IEC104_ASDU_COT_OFFSET] = (uint8_t)(test_bit | (uint8_t)IEC104_FRAME_COT_ACT_TERM);
        session->should_send_act_term               = false;
        session->reply_pending_since_ms             = iec104_get_uptime_ms();
        IEC104_LOG("IEC104 Oturum: ACT_CON gonderildi, ACT_TERM siraya alindi\r\n");

        if (!has_send_window(session) || !send_i_frame(session, session->reply_asdu, session->reply_len)) {
            return;
        }
    }

    session->reply_len = 0U;
}

bool iec104_session_open(iec104_session_t *session, const iec104_session_config_t *config)
{
    if (session == NULL) {
        return false;
    }

    if (config == NULL)
    {
        session->state = IEC104_SESSION_CLOSED;

        return false;
    }

    /* Pencere ve zaman dizisi burada bir kez denetlenir. Sonraki adimlar bu sinirlara guvenir. */
    if ((config->t1_ms == 0U) || (config->t2_ms == 0U) || (config->t2_ms >= config->t1_ms) ||
        (config->w == 0U) || (config->w > SEQUENCE_MASK) || (config->k == 0U) || (config->k > SEQUENCE_MASK) ||
        (config->send_times_ms == NULL) || (config->send_time_capacity < config->k))
    {
        IEC104_LOG_ERR("IEC104 Oturum: Yapilandirma gecersiz, k=%u w=%u t1=%lu ms t2=%lu ms yuva=%lu\r\n",
                       (unsigned int)config->k, (unsigned int)config->w, (unsigned long)config->t1_ms,
                       (unsigned long)config->t2_ms, (unsigned long)config->send_time_capacity);
        session->state = IEC104_SESSION_CLOSED;

        return false;
    }

    *session = (iec104_session_t){
        .config     = *config,
        .state      = IEC104_SESSION_STOPPED,
        .last_rx_ms = iec104_get_uptime_ms()
    };

    return true;
}

void iec104_session_close(iec104_session_t *session, iec104_session_close_reason_t reason)
{
    if ((session == NULL) || (session->state == IEC104_SESSION_CLOSED) || (reason == IEC104_SESSION_CLOSE_NONE)) {
        return;
    }

    /* TCP kapanana kadar ilk neden ve sayaclar cagiran kod icin okunabilir kalir. */
    session->close_reason = reason;
    session->state        = IEC104_SESSION_CLOSED;
}

iec104_session_result_t iec104_session_handle_apci(iec104_session_t *session, const iec104_apci_result_t *apci)
{
    if ((session == NULL) || (apci == NULL)) {
        return IEC104_SESSION_REJECTED;
    }

    /* Tur t1 dolduktan sonra basladiysa gelen ACK oturumu kurtaramaz. */
    uint32_t now_ms = iec104_get_uptime_ms();
    if ((session->state == IEC104_SESSION_CLOSED) || close_if_t1_expired(session, now_ms)) {
        return IEC104_SESSION_REJECTED;
    }

    if ((apci->status == IEC104_APCI_INVALID_LENGTH) || (apci->status == IEC104_APCI_INVALID_CONTROL))
    {
        iec104_session_close(session, IEC104_SESSION_CLOSE_INVALID_FRAME);

        return IEC104_SESSION_REJECTED;
    }

    if (apci->status != IEC104_APCI_OK) {
        return IEC104_SESSION_REJECTED;
    }

    if ((apci->format == IEC104_APCI_I) || (apci->format == IEC104_APCI_S))
    {
        if (!update_sequence_numbers(session, apci, now_ms)) {
            return IEC104_SESSION_REJECTED;
        }

        session->last_rx_ms = now_ms;

        return IEC104_SESSION_ACCEPTED;
    }

    if (apci->format != IEC104_APCI_U) {
        return IEC104_SESSION_REJECTED;
    }

    bool had_pending_u_reply = has_pending_u_reply(session);
    switch (apci->u_command)
    {
        case IEC104_U_STARTDT_ACT:
        {
            if (session->state == IEC104_SESSION_STOPPING)
            {
                IEC104_LOG_WARN("IEC104 Oturum: STOPDT tamamlanmadan STARTDT_ACT alindi\r\n");

                return IEC104_SESSION_REJECTED;
            }

            session->should_send_startdt_con = true;
            IEC104_LOG("IEC104 Oturum: STARTDT_ACT alindi, STARTDT_CON bekliyor\r\n");
        }
        break;

        case IEC104_U_STOPDT_ACT:
        {
            session->should_send_startdt_con = false;
            session->state                   = IEC104_SESSION_STOPPING;
            IEC104_LOG("IEC104 Oturum: STOPDT_ACT alindi, bekleyen onaylar tamamlaniyor\r\n");
        }
        break;

        case IEC104_U_TESTFR_ACT:
        {
            session->should_send_testfr_con = true;
            IEC104_LOG("IEC104 Oturum: TESTFR_ACT alindi, TESTFR_CON bekliyor\r\n");
        }
        break;

        case IEC104_U_TESTFR_CON:
        {
            if (!session->is_waiting_testfr_con) {
                return IEC104_SESSION_REJECTED;
            }

            /* Yalniz bu yanit, oturumun baslattigi baglanti testini tamamlar. */
            session->is_waiting_testfr_con = false;
            session->last_rx_ms            = now_ms;
            IEC104_LOG("IEC104 Oturum: TESTFR_CON alindi, baglanti testi tamamlandi\r\n");

            return IEC104_SESSION_ACCEPTED;
        }

        default:
            return IEC104_SESSION_REJECTED;
    }

    /* Yeni U istegi, bekleyen U yanitlarinin t1 suresini yeniden baslatmaz. */
    if (!had_pending_u_reply) {
        session->u_reply_pending_since_ms = now_ms;
    }

    session->last_rx_ms = now_ms;

    return IEC104_SESSION_ACCEPTED;
}

/* t3 boyunca APDU alinmadiysa baglanti testi icin TESTFR_ACT gonderir. */
static void send_testfr_act_if_idle(iec104_session_t *session, uint32_t now_ms)
{
    static const uint8_t testfr_act[] = {IEC104_FRAME_START_BYTE, IEC104_CONTROL_LEN, IEC104_U_TESTFR_ACT, 0U, 0U, 0U};

    if ((session->config.t3_ms == 0U) || session->is_waiting_testfr_con ||
        !has_elapsed(now_ms, session->last_rx_ms, session->config.t3_ms))
    {
        return;
    }

    if (iec104_send_frame(testfr_act, sizeof(testfr_act)))
    {
        session->is_waiting_testfr_con = true;
        session->testfr_sent_ms        = iec104_get_uptime_ms();
        IEC104_LOG("IEC104 Oturum: TESTFR_ACT gonderime kabul edildi, TESTFR_CON bekleniyor\r\n");
    }
    else
    {
        IEC104_LOG("IEC104 Oturum: TX TESTFR_ACT istegini kabul etmedi\r\n");
    }
}

void iec104_session_send_pending(iec104_session_t *session)
{
    static const uint8_t startdt_con[] = {
        IEC104_FRAME_START_BYTE, IEC104_CONTROL_LEN, IEC104_U_STARTDT_CON, 0U, 0U, 0U
    };
    static const uint8_t stopdt_con[] = {
        IEC104_FRAME_START_BYTE, IEC104_CONTROL_LEN, IEC104_U_STOPDT_CON, 0U, 0U, 0U
    };
    static const uint8_t testfr_con[] = {
        IEC104_FRAME_START_BYTE, IEC104_CONTROL_LEN, IEC104_U_TESTFR_CON, 0U, 0U, 0U
    };

    /* t1 karari burada verilmez; turun girisi (handle_apci veya poll) karar vermistir. */
    if ((session == NULL) || (session->state == IEC104_SESSION_CLOSED)) {
        return;
    }

    if (session->should_send_testfr_con)
    {
        if (iec104_send_frame(testfr_con, sizeof(testfr_con)))
        {
            session->should_send_testfr_con = false;
            IEC104_LOG("IEC104 Oturum: TESTFR_CON gonderime kabul edildi\r\n");
        }
        else
        {
            IEC104_LOG("IEC104 Oturum: TX TESTFR_CON yanitini kabul etmedi\r\n");
        }
    }

    if (session->should_send_startdt_con)
    {
        if (iec104_send_frame(startdt_con, sizeof(startdt_con)))
        {
            session->should_send_startdt_con = false;
            IEC104_LOG("IEC104 Oturum: STARTDT_CON gonderime kabul edildi\r\n");

            if (session->state == IEC104_SESSION_STOPPED)
            {
                session->state = IEC104_SESSION_STARTED;
                IEC104_LOG("IEC104 Oturum: Veri aktarimi basladi\r\n");
            }
        }
        else
        {
            IEC104_LOG("IEC104 Oturum: TX STARTDT_CON yanitini kabul etmedi\r\n");
        }
    }

    /* Komut yaniti, STARTDT_CON kabul edildikten sonra ve S onayindan once denenir; I cercevesi onayi da tasir. */
    send_pending_reply(session);

    /* STOPDT_CON oncesi alinan I'lar w veya t2 beklenmeden onaylanir. */
    bool is_stopping = (session->state == IEC104_SESSION_STOPPING);
    if ((session->unacked_rx_count > 0U) &&
        (is_stopping || (session->unacked_rx_count >= session->config.w) ||
         has_elapsed(iec104_get_uptime_ms(), session->first_unacked_rx_ms, session->config.t2_ms)))
    {
        uint16_t receive_control = (uint16_t)((uint32_t)session->receive_sequence << 1U);
        const uint8_t ack_frame[] = {IEC104_FRAME_START_BYTE, IEC104_CONTROL_LEN, IEC104_S_FORMAT_CODE, 0U,
                                     (uint8_t)receive_control, (uint8_t)(receive_control >> 8U)};

        if (iec104_send_frame(ack_frame, sizeof(ack_frame)))
        {
            session->unacked_rx_count = 0U;
            IEC104_LOG("IEC104 Oturum: S onayi gonderime kabul edildi, nr=%u\r\n",
                       (unsigned int)session->receive_sequence);
        }
        else
        {
            IEC104_LOG("IEC104 Oturum: TX S onayini kabul etmedi, nr=%u\r\n",
                       (unsigned int)session->receive_sequence);
        }
    }

    if (is_stopping && (session->unacked_rx_count == 0U) &&
        (session->oldest_unacked_sequence == session->send_sequence))
    {
        if (iec104_send_frame(stopdt_con, sizeof(stopdt_con)))
        {
            session->state = IEC104_SESSION_STOPPED;
            IEC104_LOG("IEC104 Oturum: STOPDT_CON gonderime kabul edildi, veri aktarimi durdu\r\n");
        }
        else
        {
            IEC104_LOG("IEC104 Oturum: TX STOPDT_CON yanitini kabul etmedi\r\n");
        }
    }
}

void iec104_session_poll(iec104_session_t *session)
{
    if (session == NULL) {
        return;
    }

    uint32_t now_ms = iec104_get_uptime_ms();
    if ((session->state == IEC104_SESSION_CLOSED) || close_if_t1_expired(session, now_ms)) {
        return;
    }

    iec104_session_send_pending(session);
    send_testfr_act_if_idle(session, now_ms);
}

void iec104_session_track_ack(iec104_session_t *session)
{
    if (session == NULL) {
        return;
    }

    session->tracked_sequence        = session->send_sequence;
    session->is_tracked_ack_received = (session->oldest_unacked_sequence == session->send_sequence);
    session->is_tracking_ack         = !session->is_tracked_ack_received;
}

bool iec104_session_is_tracked_ack_received(const iec104_session_t *session)
{
    return (session != NULL) && session->is_tracked_ack_received;
}

bool iec104_session_send_asdu(iec104_session_t *session, const uint8_t *asdu, size_t asdu_len)
{
    if ((session == NULL) || (asdu == NULL) || (asdu_len < IEC104_ASDU_HEADER_LEN) || (asdu_len > IEC104_ASDU_MAX_LEN))
    {
        return false;
    }

    /* t1 burada denetlenmez; kapali veya baslamamis oturum can_send_i_frame() ile reddedilir. */
    if (!can_send_i_frame(session)) {
        return false;
    }

    /* Bekleyen komut yaniti olaylardan once gider. */
    if (session->reply_len != 0U)
    {
        IEC104_LOG("IEC104 Oturum: Olay bekliyor, once komut yaniti gonderilecek\r\n");

        return false;
    }

    if (!has_send_window(session))
    {
        IEC104_LOG("IEC104 Oturum: I gonderimi bekliyor, pencere dolu (k=%u)\r\n", (unsigned int)session->config.k);

        return false;
    }

    return send_i_frame(session, asdu, asdu_len);
}

bool iec104_session_send_reply(iec104_session_t *session, const uint8_t *asdu, size_t asdu_len,
                               bool should_send_act_term)
{
    if ((session == NULL) || (asdu == NULL) || (asdu_len < IEC104_ASDU_HEADER_LEN) || (asdu_len > IEC104_ASDU_MAX_LEN))
    {
        return false;
    }

    /* ACT_TERM yalniz yurutulen komutun olumlu ACT_CON'unu tamamlar. */
    uint8_t cause_and_sign = asdu[IEC104_ASDU_COT_OFFSET] & (uint8_t)(IEC104_COT_CAUSE_MASK | IEC104_COT_NEGATIVE_BIT);
    if (should_send_act_term && (cause_and_sign != (uint8_t)IEC104_FRAME_COT_ACT_CON))
    {
        IEC104_LOG_WARN("IEC104 Oturum: ACT_TERM yalniz olumlu ACT_CON ile istenebilir\r\n");

        return false;
    }

    /* t1 burada denetlenmez; kapali oturum da STARTED olmadigi icin reddedilir. */
    if (session->state != IEC104_SESSION_STARTED)
    {
        IEC104_LOG_WARN("IEC104 Oturum: Veri aktarimi kapaliyken komut yaniti istendi\r\n");

        return false;
    }

    if (session->reply_len != 0U)
    {
        IEC104_LOG_ERR("IEC104 Oturum: Onceki komut yaniti gonderilmeden yeni yanit istendi\r\n");
        iec104_session_close(session, IEC104_SESSION_CLOSE_REPLY_OVERLOAD);

        return false;
    }

    /* Yanit once yuvaya alinir; cagiranin tamponu bu donusten sonra serbesttir. */
    (void)memcpy(session->reply_asdu, asdu, asdu_len);
    session->reply_len              = asdu_len;
    session->should_send_act_term   = should_send_act_term;
    session->reply_pending_since_ms = iec104_get_uptime_ms();
    send_pending_reply(session);

    return true;
}

/*** end of file ***/

