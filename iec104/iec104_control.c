/*
 * iec104_control.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kabul edilen komut ASDU'larinda ret sirasini uygular, tek komutu yurutur ve yanitini gonderir.
 */

#define CSLOG_MODULE LOG_MOD_IEC104

#include "iec104_control.h"

#include "iec104_asdu_command.h"
#include "iec104_frame.h"
#include "iec104_port.h"
#include "console_logger_config.h"

#include <string.h>

#define BROADCAST_ADDRESS    UINT16_C(0xFFFF)
#define NO_REJECT            0U

/* C_RP_NA_1 QRP: yalniz genel reset (1) desteklenir; olay tamponu reseti (2) arsivi korumak icin reddedilir. */
#define QRP_GENERAL_RESET    1U

/* SCO QU alani: yalniz darbesiz (0) ve kalici cikis (3) desteklenir; darbe komutlari desteklenmez. */
#define QU_NO_PULSE_DEFINED    0U
#define QU_PERSISTENT_OUTPUT   3U

/* Alim sonucundaki ASDU'nun tipine gore cozulen govdesi; yalniz asdu_type'a ait uye gecerlidir. */
typedef union
{
    iec104_asdu_single_command_result_t single_command;
    iec104_asdu_interrogation_result_t  interrogation;
    iec104_asdu_test_command_result_t   test_command;
    iec104_asdu_clock_sync_result_t     clock_sync;
    iec104_asdu_reset_process_result_t  reset_process;
} command_body_t;

/* Istek basligindan kopyalanan yanit, verilen COT ve P/N ile kodlanip oturuma verilir. */
static bool send_reply(iec104_session_t *session, iec104_asdu_header_result_t *reply, uint8_t cause,
                       bool is_negative, bool should_send_act_term)
{
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    size_t  asdu_len = 0U;

    reply->cause       = cause;
    reply->is_negative = is_negative;
    if (!iec104_frame_build_asdu(reply, asdu, sizeof(asdu), &asdu_len)) {
        return false;
    }

    return iec104_session_send_reply(session, asdu, asdu_len, should_send_act_term);
}

/* Suresi dolan secimler, sureyi olcen her alim sonucunda temizlenir. Temizlenmeyen kayit 32 bit milisaniye
 * sayaci bir tur attiginda (yaklasik 49,7 gun) yeniden gecerli gorunurdu. */
static void expire_selections(iec104_control_t *control, uint32_t now_ms)
{
    for (size_t i = 0U; i < IEC104_CONTROL_SELECTION_COUNT; i++)
    {
        iec104_control_selection_t *selection = &control->selection[i];

        if (selection->is_selected &&
            ((uint32_t)(now_ms - selection->selected_at_ms) >= control->config.select_timeout_ms))
        {
            selection->is_selected = false;
            CSLOG("IEC104 Kontrol: IOA=%lu secimi suresi doldugu icin silindi\r\n", (unsigned long)selection->ioa);
        }
    }
}

/* C_SC_NA_1 select (SCO S/E=1), SBO acikken: ayni IOA'nin secimi guncellenir; yoksa bos yer kullanilir.
 * Butun yerler baska IOA'larin etkin secimleriyle doluysa select reddedilir ve mevcut secimler korunur. */
static bool select_command(iec104_control_t *control, uint32_t ioa, uint8_t originator_address, bool value,
                           uint32_t now_ms)
{
    iec104_control_selection_t *free_slot = NULL;

    for (size_t i = 0U; i < IEC104_CONTROL_SELECTION_COUNT; i++)
    {
        iec104_control_selection_t *selection = &control->selection[i];

        if (selection->is_selected && (selection->ioa == ioa))
        {
            free_slot = selection;
            break;
        }

        if (!selection->is_selected && (free_slot == NULL)) {
            free_slot = selection;
        }
    }

    if (free_slot == NULL) {
        return false;
    }

    *free_slot = (iec104_control_selection_t){
        .is_selected        = true,
        .value              = value,
        .originator_address = originator_address,
        .ioa                = ioa,
        .selected_at_ms     = now_ms
    };

    return true;
}

/* C_SC_NA_1 execute (SCO S/E=0), SBO acikken: yalniz ayni IOA, deger ve OA ile secilmis komut kabul edilir.
 * Eslesen secim uygulama cagrisindan once tuketilir; uyusmayan execute suresi dolmamis secimi korur.
 * Suresi dolan secimler bu cagridan once expire_selections() ile silinmistir. */
static bool consume_selection(iec104_control_t *control, uint32_t ioa, uint8_t originator_address, bool value)
{
    for (size_t i = 0U; i < IEC104_CONTROL_SELECTION_COUNT; i++)
    {
        iec104_control_selection_t *selection = &control->selection[i];

        if (!selection->is_selected || (selection->ioa != ioa)) {
            continue;
        }

        bool is_matching = (selection->value == value) && (selection->originator_address == originator_address);
        if (is_matching) {
            selection->is_selected = false;
        }

        return is_matching;
    }

    return false;
}

/* Ortak denetimlerden gecen C_SC_NA_1 (select veya execute): IOA, QU, SBO ve uygulama cagrisi bu sirayla islenir.
 * IOA ret sirasinin son adimidir (47); port sorgusu onceki adimlar gecildikten sonra yapilir. */
static iec104_control_result_t handle_single_command(iec104_control_t *control, iec104_session_t *session,
                                                     iec104_asdu_header_result_t *reply,
                                                     const iec104_asdu_single_command_result_t *command,
                                                     uint32_t now_ms)
{
    iec104_control_result_t result      = { .status = IEC104_CONTROL_REPLIED };
    bool                    is_accepted = false;

    if (!iec104_is_c_sc_na_1_supported(command->ioa))
    {
        CSLOG_WARN("IEC104 Kontrol: tip=%u reddedildi, COT=%u\r\n", (unsigned int)reply->type_id,
                   (unsigned int)IEC104_FRAME_COT_UNKNOWN_IOA);
        result.status = send_reply(session, reply, IEC104_FRAME_COT_UNKNOWN_IOA, true, false)
                            ? IEC104_CONTROL_REPLIED
                            : IEC104_CONTROL_REPLY_FAILED;

        return result;
    }

    bool is_qualifier_supported = !command->is_reserved_set &&
                                  ((command->qualifier == QU_NO_PULSE_DEFINED) ||
                                   (command->qualifier == QU_PERSISTENT_OUTPUT));

    if (!is_qualifier_supported)
    {
        CSLOG_WARN("IEC104 Kontrol: IOA=%lu icin QU=%u veya ayrilmis bit desteklenmiyor\r\n",
                   (unsigned long)command->ioa, (unsigned int)command->qualifier);
    }
    else if (command->is_select && !control->config.is_sbo_active)
    {
        CSLOG_WARN("IEC104 Kontrol: SBO kapali, IOA=%lu select reddedildi\r\n", (unsigned long)command->ioa);
    }
    else if (command->is_select)
    {
        is_accepted = select_command(control, command->ioa, reply->originator_address, command->value, now_ms);
        CSLOG("IEC104 Kontrol: IOA=%lu select, deger=%u OA=%u, %s\r\n", (unsigned long)command->ioa,
              (unsigned int)command->value, (unsigned int)reply->originator_address,
              is_accepted ? "secildi" : "secim tablosu dolu");
    }
    else if (control->config.is_sbo_active &&
             !consume_selection(control, command->ioa, reply->originator_address, command->value))
    {
        CSLOG_WARN("IEC104 Kontrol: IOA=%lu icin eslesen ve suresi dolmamis select yok\r\n",
                   (unsigned long)command->ioa);
    }
    else
    {
        result.is_command_executed = iec104_execute_c_sc_na_1(command->ioa, command->value);
        is_accepted                = result.is_command_executed;
        CSLOG("IEC104 Kontrol: IOA=%lu execute, deger=%u, uygulama %s\r\n", (unsigned long)command->ioa,
              (unsigned int)command->value, is_accepted ? "kabul etti" : "reddetti");
    }

    /* Yalniz uygulamanin kabul ettigi execute ACT_CON sonrasinda ACT_TERM ile tamamlanir. */
    bool should_send_act_term = is_accepted && !command->is_select;

    if (!send_reply(session, reply, IEC104_FRAME_COT_ACT_CON, !is_accepted, should_send_act_term))
    {
        result.status = IEC104_CONTROL_REPLY_FAILED;
        CSLOG_ERR("IEC104 Kontrol: IOA=%lu komut yaniti gonderilemedi\r\n", (unsigned long)command->ioa);
    }

    return result;
}

/* C_CS_NA_1: IV=1 veya hatali takvim alaninda saat portu cagrilmaz. Iki durumda da govde istekteki gibi doner,
 * yalniz P/N sonucu gosterir. ACT_TERM yoktur. */
static iec104_control_result_t handle_clock_sync(iec104_session_t *session, iec104_asdu_header_result_t *reply,
                                                 const iec104_asdu_clock_sync_result_t *clock_sync)
{
    iec104_control_result_t    result       = { .status = IEC104_CONTROL_REPLIED };
    const iec104_cp56time2a_t *time         = &clock_sync->time;
    bool                       is_clock_set = (time->status == IEC104_CP56TIME2A_VALID) && iec104_set_clock(time);

    if (!is_clock_set) {
        CSLOG_WARN("IEC104 Kontrol: C_CS_NA_1 saat ayarlanmadi, zaman durumu=%u\r\n", (unsigned int)time->status);
    }

    if (!send_reply(session, reply, IEC104_FRAME_COT_ACT_CON, !is_clock_set, false)) {
        result.status = IEC104_CONTROL_REPLY_FAILED;
    }

    return result;
}

/* C_RP_NA_1: eski urunle ayni; IOA 0 veya yapilandirilmis reset IOA'si olmali, aksi halde 47 degil olumsuz
 * ACT_CON. Yalniz QRP=1 kabul edilir. Govde istekteki gibi doner, ACT_TERM yoktur. */
static iec104_control_result_t handle_reset_process(const iec104_control_t *control, iec104_session_t *session,
                                                    iec104_asdu_header_result_t *reply,
                                                    const iec104_asdu_reset_process_result_t *reset)
{
    iec104_control_result_t result       = { .status = IEC104_CONTROL_REPLIED };
    bool                    is_ioa_valid = (reset->ioa == 0U) || (reset->ioa == control->config.reset_ioa);
    bool                    is_accepted  = is_ioa_valid && (reset->qrp == QRP_GENERAL_RESET);

    if (!is_accepted)
    {
        CSLOG_WARN("IEC104 Kontrol: C_RP_NA_1 reddedildi, IOA=0x%06lX QRP=%u\r\n", (unsigned long)reset->ioa,
                   (unsigned int)reset->qrp);
    }

    if (!send_reply(session, reply, IEC104_FRAME_COT_ACT_CON, !is_accepted, false)) {
        result.status = IEC104_CONTROL_REPLY_FAILED;
    } else if (is_accepted) {
        result.status = IEC104_CONTROL_RESET_REQUEST;
    } else {
        result.status = IEC104_CONTROL_REPLIED;
    }

    return result;
}

/* STOPDT_ACT ve SBO ayari degisikligi yalniz secimleri temizler; suren sorgu korunur. */
static void clear_selections(iec104_control_t *control)
{
    (void)memset(control->selection, 0, sizeof(control->selection));
}

/* Sorgunun ACT_CON veya ACT_TERM'unu (IOA=0, QOI) kurar ve I cercevesi olarak gonderir; yanit yuvasini kullanmaz. */
static bool send_interrogation_frame(const iec104_control_t *control, iec104_session_t *session, uint8_t cause,
                                     bool is_negative)
{
    const uint8_t body[IEC104_IOA_LEN + 1U] = {0U, 0U, 0U, control->interrogation.qoi};
    const iec104_asdu_header_result_t header = {
        .type_id            = IEC104_ASDU_TYPE_C_IC_NA_1,
        .object_count       = 1U,
        .cause              = cause,
        .is_test            = control->interrogation.is_test,
        .is_negative        = is_negative,
        .originator_address = control->interrogation.originator_address,
        .common_address     = control->config.station_address,
        .payload            = body,
        .payload_len        = sizeof(body)
    };
    uint8_t asdu[IEC104_ASDU_HEADER_LEN + sizeof(body)];
    size_t  asdu_len = 0U;

    return iec104_frame_build_asdu(&header, asdu, sizeof(asdu), &asdu_len) &&
           iec104_session_send_asdu(session, asdu, asdu_len);
}

/* Ortak denetimlerden gecen C_IC_NA_1: desteklenmeyen QOI veya ikinci sorgu yuvadan olumsuz ACT_CON alir.
 * Standart sorgu araligi disindaki QOI uygulamaya sorulmaz. */
static iec104_control_result_t start_interrogation(iec104_control_t *control, iec104_session_t *session,
                                                   iec104_asdu_header_result_t *reply, uint8_t qoi)
{
    iec104_control_result_t result = { .status = IEC104_CONTROL_IGNORED };
    bool is_qoi_supported = (qoi >= (uint8_t)IEC104_FRAME_QOI_STATION) &&
                            (qoi <= (uint8_t)IEC104_FRAME_QOI_GROUP_16) && iec104_is_interrogation_supported(qoi);

    if (!is_qoi_supported || (control->interrogation.stage != IEC104_INTERROGATION_IDLE))
    {
        CSLOG_WARN("IEC104 Kontrol: Sorgu reddedildi, QOI=%u suren sorgu=%u\r\n", (unsigned int)qoi,
                   (unsigned int)(control->interrogation.stage != IEC104_INTERROGATION_IDLE));
        result.status = send_reply(session, reply, IEC104_FRAME_COT_ACT_CON, true, false)
                            ? IEC104_CONTROL_REPLIED
                            : IEC104_CONTROL_REPLY_FAILED;

        return result;
    }

    control->interrogation = (iec104_control_interrogation_t){
        .stage              = IEC104_INTERROGATION_CONFIRM,
        .qoi                = qoi,
        .originator_address = reply->originator_address,
        .is_test            = reply->is_test
    };
    result.status = IEC104_CONTROL_INTERROGATION_STARTED;
    CSLOG("IEC104 Kontrol: Sorgu kabul edildi, QOI=%u OA=%u\r\n", (unsigned int)qoi,
          (unsigned int)reply->originator_address);
    iec104_control_poll(control, session);

    return result;
}

bool iec104_control_init(iec104_control_t *control, const iec104_control_config_t *config)
{
    if (control == NULL) {
        return false;
    }

    *control = (iec104_control_t){ 0 };
    if (config == NULL) {
        return false;
    }

    bool is_valid = (config->station_address != 0U) && (config->station_address != BROADCAST_ADDRESS) &&
                    (!config->is_sbo_active || (config->select_timeout_ms != 0U)) &&
                    (config->reset_ioa <= IEC104_IOA_MAX);

    if (!is_valid)
    {
        CSLOG_ERR("IEC104 Kontrol: Ayarlar gecersiz, komutlar islenmeyecek\r\n");

        return false;
    }

    control->config = *config;
    CSLOG("IEC104 Kontrol: CA=%u SBO=%u sure=%lu ms\r\n", (unsigned int)config->station_address,
          (unsigned int)config->is_sbo_active, (unsigned long)config->select_timeout_ms);

    return true;
}

bool iec104_control_set_sbo(iec104_control_t *control, bool is_sbo_active, uint32_t select_timeout_ms)
{
    if ((control == NULL) || (control->config.station_address == 0U)) {
        return false;
    }

    if (is_sbo_active && (select_timeout_ms == 0U))
    {
        CSLOG_ERR("IEC104 Kontrol: SBO acik ve sure 0 olamaz, onceki ayar korunuyor\r\n");

        return false;
    }

    bool is_changed = (control->config.is_sbo_active != is_sbo_active) ||
                      (control->config.select_timeout_ms != select_timeout_ms);

    if (is_changed)
    {
        control->config.is_sbo_active     = is_sbo_active;
        control->config.select_timeout_ms = select_timeout_ms;
        clear_selections(control);
        CSLOG("IEC104 Kontrol: SBO=%u sure=%lu ms, secimler temizlendi\r\n", (unsigned int)is_sbo_active,
              (unsigned long)select_timeout_ms);
    }

    return true;
}

void iec104_control_reset(iec104_control_t *control)
{
    if (control != NULL)
    {
        clear_selections(control);
        control->interrogation = (iec104_control_interrogation_t){ .stage = IEC104_INTERROGATION_IDLE };
    }
}

void iec104_control_poll(iec104_control_t *control, iec104_session_t *session)
{
    if ((control == NULL) || (session == NULL) || (control->interrogation.stage == IEC104_INTERROGATION_IDLE)) {
        return;
    }

    iec104_control_interrogation_t *interrogation = &control->interrogation;

    if (session->state == IEC104_SESSION_CLOSED)
    {
        CSLOG_WARN("IEC104 Kontrol: Oturum kapandi, QOI=%u sorgusu temizlendi\r\n", (unsigned int)interrogation->qoi);
        *interrogation = (iec104_control_interrogation_t){ .stage = IEC104_INTERROGATION_IDLE };

        return;
    }

    /* STOPDT sirasinda asama ve index korunur, veri portu cagrilmaz. Yuva doluysa once komut yaniti gider. */
    if ((session->state != IEC104_SESSION_STARTED) || (session->reply_len != 0U)) {
        return;
    }

    if (interrogation->stage == IEC104_INTERROGATION_CONFIRM)
    {
        if (!send_interrogation_frame(control, session, IEC104_FRAME_COT_ACT_CON, false)) {
            return;
        }

        interrogation->stage = IEC104_INTERROGATION_DATA;
        CSLOG("IEC104 Kontrol: Sorgu ACT_CON gonderildi, QOI=%u\r\n", (unsigned int)interrogation->qoi);
    }

    /* Her tur en fazla k penceresi kadar ASDU gonderir; pencere dolunca send_asdu false doner. */
    while (interrogation->stage == IEC104_INTERROGATION_DATA)
    {
        /* Sorgu yanitinin COT'u QOI ile ayni sayidir (20 istasyon, 21..36 grup 1..16). */
        const iec104_interrogation_request_t request = {
            .qoi             = interrogation->qoi,
            .asdu_index      = interrogation->index,
            .response_header = {
                .cause              = interrogation->qoi,
                .originator_address = interrogation->originator_address,
                .common_address     = control->config.station_address
            }
        };
        uint8_t asdu[IEC104_ASDU_MAX_LEN];
        size_t  asdu_len = 0U;
        iec104_interrogation_data_status_t data_status =
            iec104_build_interrogation_asdu(&request, asdu, sizeof(asdu), &asdu_len);

        if ((data_status == IEC104_INTERROGATION_DATA_OK) &&
            ((asdu_len < IEC104_ASDU_HEADER_LEN) || (asdu_len > sizeof(asdu))))
        {
            data_status = IEC104_INTERROGATION_DATA_ERROR;
        }

        if (data_status == IEC104_INTERROGATION_DATA_OK)
        {
            if (!iec104_session_send_asdu(session, asdu, asdu_len)) {
                return;
            }

            if (interrogation->index == SIZE_MAX)
            {
                /* Sayac sifira donup ayni veriyi yeniden gondermesin; sorgu olumsuz sonlanir. */
                interrogation->stage            = IEC104_INTERROGATION_TERMINATE;
                interrogation->is_negative_term = true;
                CSLOG_ERR("IEC104 Kontrol: Sorgu index siniri asildi, QOI=%u\r\n", (unsigned int)interrogation->qoi);
            }
            else
            {
                interrogation->index++;
            }
        }
        else if (data_status == IEC104_INTERROGATION_DATA_END)
        {
            interrogation->stage            = IEC104_INTERROGATION_TERMINATE;
            interrogation->is_negative_term = false;
        }
        else
        {
            interrogation->stage            = IEC104_INTERROGATION_TERMINATE;
            interrogation->is_negative_term = true;
            CSLOG_ERR("IEC104 Kontrol: Sorgu verisi kurulamadi, QOI=%u index=%u\r\n",
                      (unsigned int)interrogation->qoi, (unsigned int)interrogation->index);
        }
    }

    if (!send_interrogation_frame(control, session, IEC104_FRAME_COT_ACT_TERM, interrogation->is_negative_term)) {
        return;
    }

    CSLOG("IEC104 Kontrol: Sorgu ACT_TERM gonderildi, QOI=%u P/N=%u ASDU=%u\r\n", (unsigned int)interrogation->qoi,
          (unsigned int)interrogation->is_negative_term, (unsigned int)interrogation->index);
    *interrogation = (iec104_control_interrogation_t){ .stage = IEC104_INTERROGATION_IDLE };
}

bool iec104_control_is_interrogation_active(const iec104_control_t *control)
{
    return (control != NULL) && (control->interrogation.stage != IEC104_INTERROGATION_IDLE);
}

iec104_control_result_t iec104_control_process(iec104_control_t *control, iec104_session_t *session,
                                               const iec104_rx_result_t *received)
{
    iec104_control_result_t result = { .status = IEC104_CONTROL_IGNORED };

    if ((control == NULL) || (session == NULL) || (received == NULL) || (control->config.station_address == 0U)) {
        return result;
    }

    /* Adim 0: Komut tasimayan APDU'lar dahil her alim sonucunda suresi dolan SBO secimleri silinir. */
    uint32_t now_ms = iec104_get_uptime_ms();
    expire_selections(control, now_ms);

    /* Adim 1: Kabul edilen STOPDT_ACT, STOPDT_CON beklenmeden SBO secimlerini temizler. */
    if ((received->session_result == IEC104_SESSION_ACCEPTED) && (received->apci.status == IEC104_APCI_OK) &&
        (received->apci.format == IEC104_APCI_U) && (received->apci.u_command == IEC104_U_STOPDT_ACT))
    {
        clear_selections(control);
        CSLOG("IEC104 Kontrol: STOPDT_ACT, SBO secimleri temizlendi, sorgu duraklar\r\n");

        return result;
    }

    /* Adim 2: Yalniz rx_process'in uygulamaya verdigi ASDU islenir. Dolu yuva yolu NONE dondurur. */
    if (received->asdu_type == IEC104_ASDU_TYPE_NONE) {
        return result;
    }

    /* Oturum alim ile kontrol arasinda kapandiysa komut islenmez ve yanit denenmez. */
    if (session->state == IEC104_SESSION_CLOSED)
    {
        CSLOG_WARN("IEC104 Kontrol: Oturum kapali, ASDU islenmedi, tip=%u\r\n", (unsigned int)received->asdu_type);

        return result;
    }

    /* Adim 3: Govde tipine gore cozulur; her tip ortak ret sirasinin kullandigi alanlari doldurur. Yeni komut
     * tipi bu switch'e ve Adim 5'e birer case ekler. */
    const iec104_asdu_header_result_t *request          = &received->asdu_header;
    iec104_asdu_header_result_t       reply             = *request;
    command_body_t                    body              = {0};
    iec104_asdu_command_status_t      body_status       = IEC104_ASDU_COMMAND_OK;
    bool                              is_type_supported = true;
    bool                              accepts_broadcast = false;
    uint8_t                           reject_cause      = NO_REJECT;

    switch (received->asdu_type)
    {
        case IEC104_ASDU_TYPE_C_IC_NA_1:
            /* C_IC_NA_1: genel adres (65535) kabul edilir, IOA 0 olmalidir. */
            body.interrogation = iec104_asdu_parse_interrogation(request);
            body_status        = body.interrogation.status;
            accepts_broadcast  = true;
        break;

        case IEC104_ASDU_TYPE_C_SC_NA_1:
            /* C_SC_NA_1: yalniz istasyon adresi; IOA'yi port tanimalidir (handle_single_command). */
            body.single_command = iec104_asdu_parse_single_command(request);
            body_status         = body.single_command.status;
        break;

        case IEC104_ASDU_TYPE_C_TS_TA_1:
            /* C_TS_TA_1: yalniz istasyon adresi, IOA 0 olmalidir. */
            body.test_command = iec104_asdu_parse_test_command(request);
            body_status       = body.test_command.status;
        break;

        case IEC104_ASDU_TYPE_C_CS_NA_1:
            /* C_CS_NA_1: genel adres (65535) kabul edilir, IOA 0 olmalidir. */
            body.clock_sync   = iec104_asdu_parse_clock_sync(request);
            body_status       = body.clock_sync.status;
            accepts_broadcast = true;
        break;

        case IEC104_ASDU_TYPE_C_RP_NA_1:
            /* C_RP_NA_1: genel adres kabul edilir. IOA kurali 47 ile degil handle_reset_process'te olumsuz ACT_CON
             * ile uygulanir. */
            body.reset_process = iec104_asdu_parse_reset_process(request);
            body_status        = body.reset_process.status;
            accepts_broadcast  = true;
        break;

        default:
            is_type_supported = false;
        break;
    }

    /* Adim 4: Eski urunle ayni ret sirasi: tip, CA, govde boyu, COT, T/PN, IOA. Tek komutun port IOA sorgusu
     * zincirin son adimi oldugu icin handle_single_command'in ilk adimidir. Yanitta istasyon adresi kullanilir. */
    bool is_common_address_valid = (request->common_address == control->config.station_address) ||
                                   (accepts_broadcast && (request->common_address == BROADCAST_ADDRESS));

    if (!is_type_supported) {
        reject_cause = IEC104_FRAME_COT_UNKNOWN_TYPE;
    } else if (!is_common_address_valid) {
        reject_cause = IEC104_FRAME_COT_UNKNOWN_CA;
    } else if (body_status == IEC104_ASDU_COMMAND_INVALID_LENGTH) {
        reject_cause = IEC104_FRAME_COT_UNKNOWN_TYPE;
    } else if (request->cause != IEC104_FRAME_COT_ACT) {
        reject_cause = IEC104_FRAME_COT_UNKNOWN_CAUSE;
    } else if (request->is_test || request->is_negative) {
        reject_cause = IEC104_FRAME_COT_ACT_CON;
    } else if (body_status == IEC104_ASDU_COMMAND_INVALID_IOA) {
        reject_cause = IEC104_FRAME_COT_UNKNOWN_IOA;
    } else {
        reply.common_address = control->config.station_address;
    }

    if (reject_cause != NO_REJECT)
    {
        CSLOG_WARN("IEC104 Kontrol: tip=%u reddedildi, COT=%u\r\n", (unsigned int)request->type_id,
                   (unsigned int)reject_cause);
        result.status = send_reply(session, &reply, reject_cause, true, false) ? IEC104_CONTROL_REPLIED
                                                                               : IEC104_CONTROL_REPLY_FAILED;

        return result;
    }

    /* Adim 5: Ortak denetimlerden gecen komut tipine gore islenir. */
    switch (received->asdu_type)
    {
        case IEC104_ASDU_TYPE_C_IC_NA_1:
            /* QOI ve ikinci sorgu denetlenir; kabul edilen sorguyu iec104_control_poll() yurutur. */
            result = start_interrogation(control, session, &reply, body.interrogation.qoi);
        break;

        case IEC104_ASDU_TYPE_C_SC_NA_1:
            result = handle_single_command(control, session, &reply, &body.single_command, now_ms);
        break;

        case IEC104_ASDU_TYPE_C_TS_TA_1:
            /* Yanit istegin kopyasidir: IOA, TSC ve CP56Time2a aynen doner. ACT_TERM yoktur, saat ayarlanmaz. */
            result.status = send_reply(session, &reply, IEC104_FRAME_COT_ACT_CON, false, false)
                                ? IEC104_CONTROL_REPLIED
                                : IEC104_CONTROL_REPLY_FAILED;
        break;

        case IEC104_ASDU_TYPE_C_CS_NA_1:
            result = handle_clock_sync(session, &reply, &body.clock_sync);
        break;

        case IEC104_ASDU_TYPE_C_RP_NA_1:
            result = handle_reset_process(control, session, &reply, &body.reset_process);
        break;

        default:
            /* Desteklenmeyen tip Adim 4'te reddedildi. */
        break;
    }

    return result;
}

/*** end of file ***/
