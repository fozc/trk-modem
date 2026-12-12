/*
 * iec104.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kontrollu istasyonun IEC 104 akisi: TCP baytlarindan APDU toplar, komutu denetler, yurutur ve yanitlar; sorguyu,
 * baslatma sonunu ve izleme verisi gonderimini yurutur.
 *
 * Akis haritasi (static islevler kullanimdan once tanimlandigi icin girisler dosyanin sonundadir; bolum numaralari
 * dosyadaki basliklardir):
 *
 *   iec104_receive()            [8] Uygulama TCP baytlarini verir. Her APDU icin:
 *     assemble_apdu()                   [1] Baytlardan tam APDU toplanir.
 *     process_apdu()                    [7] Bir APDU'nun yolu:
 *       iec104_frame_parse_apci()           Kontrol alani ve ASDU basligi cozulur.
 *       iec104_session_handle_apci()        Sira numaralari, onaylar, STARTDT/STOPDT/TESTFR.
 *       handle_command()                [3] Ortak denetimler, sonra Type ID'ye gore:
 *         handle_c_sc_na_1()                Tek komut: select kaydi veya role.
 *         handle_c_cs_na_1()                Saat ayari.
 *         handle_c_rp_na_1()                Reset istegi.
 *         handle_c_ic_na_1()                Sorgu kabulu.
 *         send_reply()                  [2] Yanit ASDU'su oturumun yanit yuvasina verilir.
 *     run_interrogation()               [6] Kabul edilen sorgu: ACT_CON, veri, ACT_TERM.
 *       iec104_get_interrogation_data()     Uygulama siradaki veri kumesini secer.
 *       send_data_set()                 [6] Kume, tipinin gonderim isleviyle gonderilir.
 *     handle_session_changes()          [4] Aktarim basladi (M_EI), reset onaylandi, oturum kapandi.
 *
 *   iec104_poll()                     [8] Uygulama her turda cagirir:
 *     iec104_session_poll()                 t1, t2, t3, bekleyen onaylar ve komut yaniti.
 *     send_end_of_initialization()      [4] M_EI gonderilene kadar yeniden denenir.
 *     run_interrogation()               [6] Pencere acildikca sorgu surer.
 *     handle_session_changes()          [4]
 *
 *   iec104_send_m_*()                   [9] Uygulama izleme verisi gonderir:
 *     iec104_can_send_data()                Kapi: aktarim acik, M_EI gitti, sorgu ve bekleyen yanit yok.
 *     send_m_sp_na_1() ve digerleri     [5] Dizi ASDU'lara bolunur, kodlanir, I cercevesi olarak gonderilir.
 *     iec104_track_ack()                    Istenirse: gonderilen son cercevenin SCADA onayi izlenir.
 *
 *   iec104_publish()                    [9] Uygulama cok kumeli bir yayini yurutur (kaldigi yer cagirandadir):
 *     iec104_can_send_data()                Ayni kapi.
 *     iec104_get_publish_data()             Uygulama siradaki veri kumesini secer.
 *     send_data_set()                   [6] Kume gonderilir; pencere dolarsa sonraki cagri kaldigi nesneden surer.
 */

#include "iec104.h"

#include "iec104_port.h"
#include "iec104_log.h"

#include <string.h>

/* APDU uzunluk alaninin sinirlari: yalniz kontrol alani ile en buyuk APDU arasi. */
#define LENGTH_FIELD_MIN        IEC104_CONTROL_LEN
#define LENGTH_FIELD_MAX        (IEC104_APDU_MAX_LEN - IEC104_APDU_PREFIX_LEN)

#define BROADCAST_ADDRESS       UINT16_C(0xFFFF)
#define NO_REJECT               0U

/* Komut govdelerinin boyu: IOA[3] ve tipe ozel alanlar. */
#define C_SC_NA_1_BODY_LEN      (IEC104_IOA_LEN + 1U)
#define C_IC_NA_1_BODY_LEN      (IEC104_IOA_LEN + 1U)
#define C_RP_NA_1_BODY_LEN      (IEC104_IOA_LEN + 1U)
#define C_CS_NA_1_BODY_LEN      (IEC104_IOA_LEN + IEC104_CP56TIME2A_LEN)
#define C_TS_TA_1_BODY_LEN      (IEC104_IOA_LEN + 2U + IEC104_CP56TIME2A_LEN)

/* SCO (tek komut) bitleri: bit0 deger, bit1 ayrilmis, bit2-6 QU, bit7 select. */
#define SCO_VALUE_BIT           0x01U
#define SCO_RESERVED_BIT        0x02U
#define SCO_QUALIFIER_MASK      0x1FU
#define SCO_QUALIFIER_SHIFT     2U
#define SCO_SELECT_BIT          0x80U

/* QU: yalniz darbesiz (0) ve kalici cikis (3) desteklenir; darbe komutlari desteklenmez. */
#define QU_NO_PULSE_DEFINED     0U
#define QU_PERSISTENT_OUTPUT    3U

/* C_RP_NA_1 QRP: yalniz genel reset (1) desteklenir; olay tamponu reseti (2) arsivi korumak icin reddedilir. */
#define QRP_GENERAL_RESET       1U

/* COI (IEC 60870-5-101 7.2.6.21): eski urun her zaman 0 (yerel acilis) gonderir. */
#define COI_LOCAL_POWER_ON      0U

/* Ayni anda bekleyebilecek SBO select sayisi; eski urunde iki role bagimsiz secilebiliyordu. */
#define SELECT_COUNT            2U

/* APDU alicisinin bekledigi alan. */
typedef enum
{
    FRAMESTART = 0,
    FRAMELENGTH,
    FRAMEBODY
} rx_state_t;

typedef enum
{
    APDU_INCOMPLETE = 0,
    APDU_COMPLETE,
    APDU_INVALID
} apdu_status_t;

/* Bayt birlestirme adiminin sonucu. apdu_len yalniz COMPLETE ile sifirdan buyuktur. */
typedef struct
{
    apdu_status_t   status;
    size_t          consumed;
    size_t          apdu_len;
} apdu_result_t;

/* C_SC_NA_1 select (S/E=1) ile kaydedilen, ayni IOA'ya gelecek execute'u (S/E=0) bekleyen kayit. */
typedef struct
{
    bool        is_selected;
    bool        value;
    uint8_t     originator_address;
    uint32_t    ioa;
    uint32_t    selected_at_ms;
} select_t;

typedef enum
{
    INTERROGATION_IDLE = 0,
    INTERROGATION_CONFIRM,      /* Olumlu ACT_CON TX'e kabul edilmeyi bekliyor. */
    INTERROGATION_DATA,         /* Veri ASDU'lari index sirasiyla gonderiliyor. */
    INTERROGATION_TERMINATE     /* ACT_TERM (olumlu veya olumsuz) TX'e kabul edilmeyi bekliyor. */
} interrogation_stage_t;

/* Kabul edilen sorgunun durumu. Yanitlar ve veri ASDU'lari bu degerlerle kurulur. */
typedef struct
{
    interrogation_stage_t   stage;
    uint8_t                 qoi;                /* 20..36; veri ASDU'larinin COT'u. */
    uint8_t                 originator_address; /* Sorgudan alinan OA. */
    bool                    is_test;            /* Sorgunun T biti; ACT_CON ve ACT_TERM'de korunur. */
    bool                    is_negative_term;   /* Veri portu ERROR dondurduyse ACT_TERM olumsuzdur. */
    size_t                  index;              /* Siradaki veri kumesi. */
    size_t                  offset;             /* Bu kumede gonderilmis veya atlanmis nesne sayisi. */
} interrogation_t;

/* Bir komut tipinin ortak ret sirasinda kullanilan kurallari. */
typedef struct
{
    size_t  body_len;           /* Tek nesnenin govde boyu. */
    bool    accepts_broadcast;  /* Genel adres (65535) kabul edilir. */
    bool    needs_zero_ioa;     /* IOA 0 olmalidir; degilse COT=47. */
} command_rule_t;

/* Tek TCP baglantisinin butun durumu. Yalniz uygulamanin IEC 104 surecinden erisilir; ISR erisimi yoktur. */
typedef struct
{
    iec104_protocol_config_t   config;
    bool                is_ready;               /* Ayarlar kabul edildi; degilse baglanti acilmaz. */
    iec104_session_t    session;
    uint32_t            send_times_ms[IEC104_MAX_K];
    rx_state_t          rx_state;
    uint8_t             rx_buffer[IEC104_APDU_MAX_LEN];
    size_t              rx_received_len;
    size_t              rx_expected_len;
    select_t            selects[SELECT_COUNT];
    interrogation_t     interrogation;
    uint32_t            opened_ms;              /* M_EI zaman asimi bu andan sayilir. */
    bool                was_link_active;        /* Onceki adimda oturum STARTED idi. */
    bool                has_link_started;       /* Bu TCP baglantisinda ilk STARTDT kabul edildi. */
    bool                is_end_of_init_pending; /* M_EI_NA_1 henuz TX'e kabul edilmedi. */
    bool                is_reset_pending;       /* C_RP_NA_1 olumlu ACT_CON'un gonderilmesini bekliyor. */
    bool                is_close_notified;      /* CLOSED olayi bu baglantida bildirildi. */
} context_t;

static context_t context;

/* ---- 1. Alim: TCP baytlarindan APDU ---- */

/*
 * TCP parcalari bir APDU tamamlanana kadar rx_buffer icinde birikir. Hatali baslangic veya uzunlukta consumed
 * hatali bayti da sayar. Ayni girdideki sonraki APDU'ya dokunulmaz; cagiran data + consumed ile devam eder.
 */
static apdu_result_t assemble_apdu(const uint8_t *data, size_t length)
{
    apdu_result_t  result     = { .status = APDU_INCOMPLETE };
    const uint8_t  *data_ptr  = data;
    size_t         bytes_left = length;

    while ((bytes_left > 0U) && (result.status == APDU_INCOMPLETE))
    {
        size_t bytes_read = 1U;

        switch (context.rx_state)
        {
            case FRAMESTART:
                if (*data_ptr == IEC104_FRAME_START_BYTE)
                {
                    context.rx_buffer[0]    = *data_ptr;
                    context.rx_received_len = 1U;
                    context.rx_state        = FRAMELENGTH;
                }
                else
                {
                    result.status = APDU_INVALID;
                    IEC104_LOG_WARN("IEC104 RX: Gecersiz APDU baslangici, gelen=0x%02X beklenen=0x68\r\n",
                                    (unsigned int)*data_ptr);
                }
            break;

            case FRAMELENGTH:
                /* Uzunluk bayti dort kontrol baytini ve varsa ASDU'yu sayar. */
                if ((*data_ptr < LENGTH_FIELD_MIN) || (*data_ptr > LENGTH_FIELD_MAX))
                {
                    result.status = APDU_INVALID;
                    IEC104_LOG_WARN("IEC104 RX: Gecersiz APDU uzunlugu, gelen=%u beklenen=%u..%u\r\n",
                                    (unsigned int)*data_ptr, LENGTH_FIELD_MIN, LENGTH_FIELD_MAX);
                }
                else
                {
                    context.rx_buffer[1]    = *data_ptr;
                    context.rx_received_len = IEC104_APDU_PREFIX_LEN;
                    context.rx_expected_len = (size_t)*data_ptr + IEC104_APDU_PREFIX_LEN;
                    context.rx_state        = FRAMEBODY;
                }
            break;

            case FRAMEBODY:
                bytes_read = context.rx_expected_len - context.rx_received_len;
                if (bytes_read > bytes_left) {
                    bytes_read = bytes_left;
                }

                (void)memcpy(&context.rx_buffer[context.rx_received_len], data_ptr, bytes_read);
                context.rx_received_len += bytes_read;
                if (context.rx_received_len == context.rx_expected_len)
                {
                    result.status   = APDU_COMPLETE;
                    result.apdu_len = context.rx_expected_len;
                }
            break;

            default:
                result.status = APDU_INVALID;
                IEC104_LOG_ERR("IEC104 RX: Gecersiz alici durumu\r\n");
            break;
        }

        data_ptr   += bytes_read;
        bytes_left -= bytes_read;
    }

    result.consumed = length - bytes_left;

    /* Tamamlanan veya hatali APDU'dan sonra alici yeni baslangic baytini bekler. */
    if (result.status != APDU_INCOMPLETE)
    {
        context.rx_state        = FRAMESTART;
        context.rx_received_len = 0U;
        context.rx_expected_len = 0U;
    }

    return result;
}

/* Kutuphanenin isledigi komut tipinin kurallarini verir; tipi islemiyorsa false doner. Yeni komut tipi buraya ve
 * handle_command() Adim 3'e eklenir. */
static bool get_command_rule(uint8_t type_id, command_rule_t *rule)
{
    bool is_handled = true;

    *rule = (command_rule_t){0};

    switch (type_id)
    {
        case IEC104_ASDU_TYPE_C_SC_NA_1:
            /* IOA'yi uygulama tanir (handle_c_sc_na_1). */
            rule->body_len = C_SC_NA_1_BODY_LEN;
        break;

        case IEC104_ASDU_TYPE_C_IC_NA_1:
            rule->body_len          = C_IC_NA_1_BODY_LEN;
            rule->accepts_broadcast = true;
            rule->needs_zero_ioa    = true;
        break;

        case IEC104_ASDU_TYPE_C_CS_NA_1:
            rule->body_len          = C_CS_NA_1_BODY_LEN;
            rule->accepts_broadcast = true;
            rule->needs_zero_ioa    = true;
        break;

        case IEC104_ASDU_TYPE_C_RP_NA_1:
            /* IOA kurali 47 ile degil, handle_c_rp_na_1 icinde olumsuz ACT_CON ile uygulanir. */
            rule->body_len          = C_RP_NA_1_BODY_LEN;
            rule->accepts_broadcast = true;
        break;

        case IEC104_ASDU_TYPE_C_TS_TA_1:
            /* Govde boyu oturumdan once denetlendi (is_command_header_valid). */
            rule->body_len       = C_TS_TA_1_BODY_LEN;
            rule->needs_zero_ioa = true;
        break;

        default:
            is_handled = false;
        break;
    }

    return is_handled;
}

/*
 * I cercevesinin yapisal ASDU kosullari, oturum alim sirasini ilerletmeden once denetlenir; hatali cerceve
 * baglantiyi INVALID_FRAME ile kapatir. Komut tipinde tek nesne olmalidir. C_TS_TA_1 icin ayrica SQ=0 ve 12 bayt
 * govde gerekir. Bilinmeyen tip burada reddedilmez; oturum kabulunden sonra COT=44 alir.
 */
static bool is_command_header_valid(const iec104_asdu_header_t *header)
{
    command_rule_t rule;

    if (header->status != IEC104_ASDU_HEADER_OK) {
        return false;
    }

    /* Tek nesne kurali kutuphanenin isledigi komutlara ve C_DC_NA_1'e uygulanir. C_DC_NA_1 islenmez (COT 44
     * alir), ama cok nesneli gelirse diger komutlar gibi oturumdan once reddedilir. Diger tipler buradan gecer. */
    if (!get_command_rule(header->type_id, &rule) && (header->type_id != IEC104_ASDU_TYPE_C_DC_NA_1)) {
        return true;
    }

    if (header->object_count != 1U)
    {
        IEC104_LOG_WARN("IEC104 RX: Komut tek nesne bekliyor, tip=%u nesne=%u\r\n", (unsigned int)header->type_id,
                        (unsigned int)header->object_count);

        return false;
    }

    if ((header->type_id == IEC104_ASDU_TYPE_C_TS_TA_1) &&
        (header->is_sequence || (header->payload_len != C_TS_TA_1_BODY_LEN)))
    {
        IEC104_LOG_WARN("IEC104 RX: C_TS_TA_1 icin SQ=0 ve 12 bayt govde gerekli\r\n");

        return false;
    }

    return true;
}

/* ---- 2. Komut yaniti ve SBO select kayitlari ---- */

/* Istek basligindan kopyalanan yanit, verilen COT ve P/N ile kodlanip oturumun yanit yuvasina verilir. Govde
 * istekteki gibi doner. */
static bool send_reply(iec104_asdu_header_t *reply, uint8_t cause, bool is_negative,
                       bool should_send_act_term)
{
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    size_t  asdu_len = 0U;

    reply->cause       = cause;
    reply->is_negative = is_negative;

    bool is_sent = iec104_frame_build_asdu(reply, asdu, sizeof(asdu), &asdu_len) &&
                   iec104_session_send_reply(&context.session, asdu, asdu_len, should_send_act_term);

    if (!is_sent) {
        IEC104_LOG_ERR("IEC104: Komut yaniti gonderilemedi, tip=%u\r\n", (unsigned int)reply->type_id);
    }

    return is_sent;
}

/* STOPDT_ACT ve SBO ayari degisikligi yalniz select kayitlarini temizler; suren sorgu korunur. */
static void clear_selects(void)
{
    (void)memset(context.selects, 0, sizeof(context.selects));
}

/* Suresi dolan select kayitlari her APDU'da silinir. Silinmeyen kayit 32 bit milisaniye sayaci bir tur attiginda
 * (yaklasik 49,7 gun) yeniden gecerli gorunurdu. */
static void clear_expired_selects(uint32_t now_ms)
{
    for (size_t i = 0U; i < SELECT_COUNT; i++)
    {
        select_t *select = &context.selects[i];

        if (select->is_selected &&
            ((uint32_t)(now_ms - select->selected_at_ms) >= context.config.select_timeout_ms))
        {
            select->is_selected = false;
            IEC104_LOG("IEC104: IOA=%lu select suresi doldu, silindi\r\n", (unsigned long)select->ioa);
        }
    }
}

/* Select: ayni IOA'nin kaydi guncellenir; yoksa bos yer kullanilir. Butun yerler baska IOA'larin kayitlariyla
 * doluysa select reddedilir ve mevcut kayitlar korunur. */
static bool save_select(uint32_t ioa, uint8_t originator_address, bool value, uint32_t now_ms)
{
    select_t *slot = NULL;

    for (size_t i = 0U; i < SELECT_COUNT; i++)
    {
        select_t *select = &context.selects[i];

        if (select->is_selected && (select->ioa == ioa))
        {
            slot = select;
            break;
        }

        if (!select->is_selected && (slot == NULL)) {
            slot = select;
        }
    }

    if (slot == NULL) {
        return false;
    }

    *slot = (select_t){
        .is_selected        = true,
        .value              = value,
        .originator_address = originator_address,
        .ioa                = ioa,
        .selected_at_ms     = now_ms
    };

    return true;
}

/* Execute: yalniz ayni IOA, deger ve OA ile kaydedilmis select kabul edilir. Eslesen kayit uygulama cagrisindan
 * once tuketilir; uyusmayan execute suresi dolmamis kaydi korur. */
static bool take_select(uint32_t ioa, uint8_t originator_address, bool value)
{
    for (size_t i = 0U; i < SELECT_COUNT; i++)
    {
        select_t *select = &context.selects[i];

        if (select->is_selected && (select->ioa == ioa))
        {
            bool is_matching = (select->value == value) && (select->originator_address == originator_address);

            if (is_matching) {
                select->is_selected = false;
            }

            return is_matching;
        }
    }

    return false;
}

/* ---- 3. Komut isleyicileri: ortak denetimlerden gecen komut, Type ID'sine gore ---- */

/* C_SC_NA_1 (tek komut, select veya execute). Govde: IOA[3], SCO[1]. Sira: IOA (port tanimiyorsa COT=47), QU,
 * SBO, uygulama cagrisi. Yalniz uygulamanin kabul ettigi execute ACT_CON sonrasinda ACT_TERM ile tamamlanir. */
static void handle_c_sc_na_1(iec104_asdu_header_t *reply, uint32_t now_ms)
{
    const uint32_t ioa             = iec104_frame_read_ioa(reply->payload);
    const uint8_t  sco             = reply->payload[IEC104_IOA_LEN];
    const uint8_t  qualifier       = (sco >> SCO_QUALIFIER_SHIFT) & SCO_QUALIFIER_MASK;
    const uint8_t  originator      = reply->originator_address;
    const bool     value           = (sco & SCO_VALUE_BIT) != 0U;
    const bool     is_select       = (sco & SCO_SELECT_BIT) != 0U;
    const bool     is_reserved_set = (sco & SCO_RESERVED_BIT) != 0U;
    const char     *outcome        = "kabul";
    bool           is_accepted     = false;

    if (!iec104_is_c_sc_na_1_supported(ioa))
    {
        IEC104_LOG_WARN("IEC104 C_SC_NA_1: IOA=%lu tanimli degil, COT=47\r\n", (unsigned long)ioa);
        (void)send_reply(reply, IEC104_FRAME_COT_UNKNOWN_IOA, true, false);

        return;
    }

    if (is_reserved_set || ((qualifier != QU_NO_PULSE_DEFINED) && (qualifier != QU_PERSISTENT_OUTPUT)))
    {
        outcome = "QU veya ayrilmis bit desteklenmiyor";
    }
    else if (is_select && !context.config.is_sbo_active)
    {
        outcome = "SBO kapali";
    }
    else if (is_select)
    {
        is_accepted = save_select(ioa, originator, value, now_ms);
        outcome     = is_accepted ? "secildi" : "select tablosu dolu";
    }
    else if (context.config.is_sbo_active && !take_select(ioa, originator, value))
    {
        outcome = "eslesen select yok";
    }
    else
    {
        is_accepted = iec104_execute_c_sc_na_1(ioa, value);
        outcome     = is_accepted ? "uygulandi" : "uygulama reddetti";
    }

    IEC104_LOG("IEC104 C_SC_NA_1: IOA=%lu deger=%u select=%u OA=%u: %s\r\n", (unsigned long)ioa, (unsigned int)value,
               (unsigned int)is_select, (unsigned int)originator, outcome);
    (void)outcome;      /* Yalniz logda kullanilir; log kapaliyken makro kalkar. */
    (void)send_reply(reply, IEC104_FRAME_COT_ACT_CON, !is_accepted, is_accepted && !is_select);
}

/* C_CS_NA_1 (saat senkronu). Govde: IOA[3], CP56Time2a[7]. IV=1 veya hatali takvim alaninda saat portu cagrilmaz;
 * yalniz P/N sonucu gosterir. ACT_TERM yoktur. */
static void handle_c_cs_na_1(iec104_asdu_header_t *reply)
{
    const iec104_cp56time2a_t time         = iec104_frame_parse_cp56time2a(&reply->payload[IEC104_IOA_LEN]);
    bool                      is_clock_set = (time.status == IEC104_CP56TIME2A_VALID) && iec104_set_clock(&time);

    IEC104_LOG("IEC104 C_CS_NA_1: %02u.%02u.%02u %02u:%02u:%02u zaman durumu=%u, saat %s\r\n", (unsigned int)time.day,
               (unsigned int)time.month, (unsigned int)time.year, (unsigned int)time.hour, (unsigned int)time.minute,
               (unsigned int)(time.milliseconds / 1000U), (unsigned int)time.status,
               is_clock_set ? "ayarlandi" : "ayarlanmadi");
    (void)send_reply(reply, IEC104_FRAME_COT_ACT_CON, !is_clock_set, false);
}

/* C_RP_NA_1 (reset). Govde: IOA[3], QRP[1]. Eski urunle ayni: IOA 0 veya yapilandirilmis reset IOA'si olmali,
 * aksi halde 47 degil olumsuz ACT_CON. Yalniz QRP=1 kabul edilir. Reset, olumlu ACT_CON yanit yuvasindan
 * ciktiktan sonra uygulamaya bildirilir (notify_reset_when_confirmed). */
static void handle_c_rp_na_1(iec104_asdu_header_t *reply)
{
    const uint32_t ioa         = iec104_frame_read_ioa(reply->payload);
    const uint8_t  qrp         = reply->payload[IEC104_IOA_LEN];
    bool           is_accepted = (qrp == QRP_GENERAL_RESET) && iec104_is_c_rp_na_1_supported(ioa);

    IEC104_LOG("IEC104 C_RP_NA_1: IOA=%lu QRP=%u: %s\r\n", (unsigned long)ioa, (unsigned int)qrp,
               is_accepted ? "kabul" : "ret");
    if (send_reply(reply, IEC104_FRAME_COT_ACT_CON, !is_accepted, false) && is_accepted) {
        context.is_reset_pending = true;
    }
}

/* C_IC_NA_1 (genel veya grup sorgusu). Govde: IOA[3], QOI[1]. Desteklenmeyen QOI veya ikinci sorgu yanit
 * yuvasindan olumsuz ACT_CON alir. Kabul edilen sorgu burada cerceve gondermez; ACT_CON, veri ve ACT_TERM
 * run_interrogation() icinden, M_EI gonderildikten sonra cikar. */
static void handle_c_ic_na_1(iec104_asdu_header_t *reply)
{
    const uint8_t qoi          = reply->payload[IEC104_IOA_LEN];
    bool          is_supported = (qoi >= (uint8_t)IEC104_FRAME_QOI_STATION) &&
                                 (qoi <= (uint8_t)IEC104_FRAME_QOI_GROUP_16) &&
                                 iec104_is_interrogation_supported(qoi);
    bool          is_busy      = (context.interrogation.stage != INTERROGATION_IDLE);

    if (!is_supported || is_busy)
    {
        IEC104_LOG_WARN("IEC104 C_IC_NA_1: QOI=%u reddedildi, suren sorgu=%u\r\n", (unsigned int)qoi,
                        (unsigned int)is_busy);
        (void)send_reply(reply, IEC104_FRAME_COT_ACT_CON, true, false);

        return;
    }

    context.interrogation = (interrogation_t){
        .stage              = INTERROGATION_CONFIRM,
        .qoi                = qoi,
        .originator_address = reply->originator_address,
        .is_test            = reply->is_test
    };
    IEC104_LOG("IEC104 C_IC_NA_1: QOI=%u OA=%u kabul edildi\r\n", (unsigned int)qoi,
               (unsigned int)reply->originator_address);
}

/*
 * Oturumun kabul ettigi I cercevesindeki ASDU: ortak ret sirasi, sonra tipe gore isleyici. Yeni komut tipi
 * get_command_rule() icine kuralini ve buradaki Adim 3'e isleyicisini ekler.
 */
static void handle_command(const iec104_asdu_header_t *request, uint32_t now_ms)
{
    iec104_asdu_header_t reply             = *request;
    command_rule_t       rule              = {0};
    bool                 is_type_supported = false;
    uint8_t              reject_cause      = NO_REJECT;

    /* Adim 1: Tipin kurallari. Kutuphanenin isledigi tipi urunun kullanip kullanmadigini uygulama soyler. */
    is_type_supported = get_command_rule(request->type_id, &rule) && iec104_is_type_supported(request->type_id);

    /* Adim 2: Eski urunle ayni ret sirasi: tip (44), CA (46), govde boyu (44), COT (45), T veya P/N (olumsuz
     * ACT_CON), IOA (47). Kabul edilen komutun yanitinda istasyon adresi kullanilir; ret yaniti istekteki CA'yi
     * (genel adres dahil) aynen tasir. */
    bool is_common_address_valid = (request->common_address == context.config.common_address) ||
                                   (rule.accepts_broadcast && (request->common_address == BROADCAST_ADDRESS));

    if (!is_type_supported) {
        reject_cause = IEC104_FRAME_COT_UNKNOWN_TYPE;
    } else if (!is_common_address_valid) {
        reject_cause = IEC104_FRAME_COT_UNKNOWN_CA;
    } else if (request->payload_len != rule.body_len) {
        reject_cause = IEC104_FRAME_COT_UNKNOWN_TYPE;
    } else if (request->cause != IEC104_FRAME_COT_ACT) {
        reject_cause = IEC104_FRAME_COT_UNKNOWN_CAUSE;
    } else if (request->is_test || request->is_negative) {
        reject_cause = IEC104_FRAME_COT_ACT_CON;
    } else if (rule.needs_zero_ioa && (iec104_frame_read_ioa(request->payload) != 0U)) {
        reject_cause = IEC104_FRAME_COT_UNKNOWN_IOA;
    } else {
        reply.common_address = context.config.common_address;
    }

    if (reject_cause != NO_REJECT)
    {
        IEC104_LOG_WARN("IEC104: tip=%u reddedildi, COT=%u\r\n", (unsigned int)request->type_id,
                        (unsigned int)reject_cause);
        (void)send_reply(&reply, reject_cause, true, false);

        return;
    }

    /* Adim 3: Komut tipine gore islenir. */
    switch (request->type_id)
    {
        case IEC104_ASDU_TYPE_C_SC_NA_1:
            handle_c_sc_na_1(&reply, now_ms);
        break;

        case IEC104_ASDU_TYPE_C_IC_NA_1:
            handle_c_ic_na_1(&reply);
        break;

        case IEC104_ASDU_TYPE_C_CS_NA_1:
            handle_c_cs_na_1(&reply);
        break;

        case IEC104_ASDU_TYPE_C_RP_NA_1:
            handle_c_rp_na_1(&reply);
        break;

        case IEC104_ASDU_TYPE_C_TS_TA_1:
            /* Yanit istegin kopyasidir: IOA, TSC ve CP56Time2a aynen doner. ACT_TERM yoktur, saat ayarlanmaz. */
            IEC104_LOG("IEC104 C_TS_TA_1: Test komutu yanitlaniyor\r\n");
            (void)send_reply(&reply, IEC104_FRAME_COT_ACT_CON, false, false);
        break;

        default:
            /* Desteklenmeyen tip Adim 2'de reddedildi. */
        break;
    }
}

/* ---- 4. Oturum degisiklikleri: reset onayi, baslatma sonu, kapanis ---- */

/* M_EI_NA_1 (tip 70): COT=4, IOA=0, COI=0. TX kabul etmezse bayrak kalir ve sonraki turda yeniden denenir. */
static void send_end_of_initialization(void)
{
    const uint8_t body[IEC104_IOA_LEN + 1U] = {0U, 0U, 0U, COI_LOCAL_POWER_ON};
    const iec104_asdu_header_t header = {
        .type_id            = IEC104_ASDU_TYPE_M_EI_NA_1,
        .object_count       = 1U,
        .cause              = IEC104_FRAME_COT_INITIALIZED,
        .originator_address = context.config.originator_address,
        .common_address     = context.config.common_address,
        .payload            = body,
        .payload_len        = sizeof(body)
    };
    uint8_t asdu[IEC104_ASDU_HEADER_LEN + sizeof(body)];
    size_t  asdu_len = 0U;

    if (iec104_frame_build_asdu(&header, asdu, sizeof(asdu), &asdu_len) &&
        iec104_session_send_asdu(&context.session, asdu, asdu_len))
    {
        context.is_end_of_init_pending = false;
        IEC104_LOG("IEC104: Baslatma sonu (M_EI_NA_1) gonderildi\r\n");
    }
}

/* Reset istegi, olumlu ACT_CON gonderilip yanit yuvasi bosalinca uygulamaya bir kez bildirilir. Baglanti once
 * kapanirsa istek silinir. */
static void notify_reset_when_confirmed(void)
{
    if (!context.is_reset_pending) {
        return;
    }

    if (context.session.state == IEC104_SESSION_CLOSED)
    {
        context.is_reset_pending = false;
        IEC104_LOG_WARN("IEC104: Reset onayi gonderilmeden baglanti kapandi, istek silindi\r\n");
    }
    else if (context.session.reply_len == 0U)
    {
        context.is_reset_pending = false;
        IEC104_LOG("IEC104: Reset onayi gonderildi\r\n");
        iec104_handle_event(IEC104_PORT_EVENT_RESET_CONFIRMED);
    }
    else
    {
        /* Onay hala yuvada; sonraki adimda tekrar bakilir. */
    }
}

/*
 * Her APDU'dan ve her periyodik turdan sonra oturumdaki degisiklikler bu sirayla ele alinir: reset onayi,
 * aktarimin baslamasi (M_EI ve LINK_STARTED), oturumun kapanmasi.
 */
static void handle_session_changes(void)
{
    /* Adim 1: Reset onayi. */
    notify_reset_when_confirmed();

    /* Adim 2: STARTED'a gecis. TCP baglantisinin ilk STARTDT'sinde M_EI baslatilir ve bir kez denenir; olay M_EI
     * gonderilemese de bildirilir (eski urunle ayni). */
    bool is_link_active = (context.session.state == IEC104_SESSION_STARTED);

    if (is_link_active && !context.was_link_active)
    {
        if (!context.has_link_started)
        {
            context.has_link_started       = true;
            context.is_end_of_init_pending = true;
        }

        if (context.is_end_of_init_pending) {
            send_end_of_initialization();
        }

        IEC104_LOG("IEC104: Veri aktarimi basladi\r\n");
        iec104_handle_event(IEC104_PORT_EVENT_LINK_STARTED);
    }

    context.was_link_active = is_link_active;

    /* Adim 3: Kapanis bir kez bildirilir; TCP baglantisini uygulama kapatir. */
    if ((context.session.state == IEC104_SESSION_CLOSED) &&
        (context.session.close_reason != IEC104_SESSION_CLOSE_NONE) && !context.is_close_notified)
    {
        context.is_close_notified = true;
        IEC104_LOG_WARN("IEC104: Oturum kapandi, neden=%u\r\n", (unsigned int)context.session.close_reason);
        iec104_handle_event(IEC104_PORT_EVENT_CLOSED);
    }
}

/* ---- 5. Veri ASDU'lari: her tip icin dizi ASDU'lara bolunur, kodlanir ve I cercevesi olarak gonderilir ---- */

/*
 * Asagidaki dort islev ayni uc adimi izler ve islenen (gonderilen veya atlanan) nesne sayisini dondurur:
 *   Adim 1: Tek ASDU'ya sigan kadar nesne kodlanir. Kodlanamiyorsa icindeki bir nesne bozuktur; hangisi oldugu
 *           parca tek nesneye indirilerek bulunur.
 *   Adim 2: Kodlanamayan nesnede gonderim durur (INVALID). sent o nesnenin indeksidir; atlama karari cagirandadir:
 *           sorgu ve yayin atlayip surdurur (send_data_set), uygulama kendi karar verir.
 *   Adim 3: ASDU I cercevesi olarak gonderilir. Pencere doluysa veya tasima reddederse dongu durur (BUSY); cagiran
 *           kalan nesneleri sonraki turda yeniden verir.
 * sent yalniz TX'e kabul edilen nesneleri sayar.
 */

static void log_skipped_object(uint8_t type_id, size_t object_index)
{
    /* Log kapaliyken makro kalkar; parametreler kullanilmis sayilir. */
    (void)type_id;
    (void)object_index;
    IEC104_LOG_ERR("IEC104: Nesne kodlanamadi, atlandi, tip=%u indeks=%u\r\n", (unsigned int)type_id,
                   (unsigned int)object_index);
}

/* Tek nokta (M_SP_NA_1). */
static iec104_send_result_t send_m_sp_na_1(const iec104_asdu_header_t *header, const iec104_m_sp_na_1_t *points,
                                           size_t point_count)
{
    iec104_send_result_t result = { .status = IEC104_SEND_OK };
    size_t               done_count = 0U;

    while (done_count < point_count)
    {
        uint8_t asdu[IEC104_ASDU_MAX_LEN];
        size_t  chunk_count = point_count - done_count;

        if (chunk_count > IEC104_M_SP_NA_1_MAX_POINTS) {
            chunk_count = IEC104_M_SP_NA_1_MAX_POINTS;
        }

        /* Adim 1 */
        size_t asdu_len = iec104_asdu_build_m_sp_na_1(header, &points[done_count], chunk_count, asdu, sizeof(asdu));

        if ((asdu_len == 0U) && (chunk_count > 1U))
        {
            chunk_count = 1U;
            asdu_len    = iec104_asdu_build_m_sp_na_1(header, &points[done_count], chunk_count, asdu, sizeof(asdu));
        }

        /* Adim 2 */
        if (asdu_len == 0U)
        {
            result.status = IEC104_SEND_INVALID;
            break;
        }

        /* Adim 3 */
        if (!iec104_session_send_asdu(&context.session, asdu, asdu_len))
        {
            result.status = IEC104_SEND_BUSY;
            break;
        }

        done_count += chunk_count;
    }

    result.sent = done_count;

    return result;
}

/* Zaman etiketli tek nokta (M_SP_TB_1). */
static iec104_send_result_t send_m_sp_tb_1(const iec104_asdu_header_t *header, const iec104_m_sp_tb_1_t *points,
                                           size_t point_count)
{
    iec104_send_result_t result = { .status = IEC104_SEND_OK };
    size_t               done_count = 0U;

    while (done_count < point_count)
    {
        uint8_t asdu[IEC104_ASDU_MAX_LEN];
        size_t  chunk_count = point_count - done_count;

        if (chunk_count > IEC104_M_SP_TB_1_MAX_POINTS) {
            chunk_count = IEC104_M_SP_TB_1_MAX_POINTS;
        }

        /* Adim 1 */
        size_t asdu_len = iec104_asdu_build_m_sp_tb_1(header, &points[done_count], chunk_count, asdu, sizeof(asdu));

        if ((asdu_len == 0U) && (chunk_count > 1U))
        {
            chunk_count = 1U;
            asdu_len    = iec104_asdu_build_m_sp_tb_1(header, &points[done_count], chunk_count, asdu, sizeof(asdu));
        }

        /* Adim 2 */
        if (asdu_len == 0U)
        {
            result.status = IEC104_SEND_INVALID;
            break;
        }

        /* Adim 3 */
        if (!iec104_session_send_asdu(&context.session, asdu, asdu_len))
        {
            result.status = IEC104_SEND_BUSY;
            break;
        }

        done_count += chunk_count;
    }

    result.sent = done_count;

    return result;
}

/* Kisa kayan noktali olcum (M_ME_NC_1). */
static iec104_send_result_t send_m_me_nc_1(const iec104_asdu_header_t *header, const iec104_m_me_nc_1_t *values,
                                           size_t value_count)
{
    iec104_send_result_t result = { .status = IEC104_SEND_OK };
    size_t               done_count = 0U;

    while (done_count < value_count)
    {
        uint8_t asdu[IEC104_ASDU_MAX_LEN];
        size_t  chunk_count = value_count - done_count;

        if (chunk_count > IEC104_M_ME_NC_1_MAX_VALUES) {
            chunk_count = IEC104_M_ME_NC_1_MAX_VALUES;
        }

        /* Adim 1 */
        size_t asdu_len = iec104_asdu_build_m_me_nc_1(header, &values[done_count], chunk_count, asdu, sizeof(asdu));

        if ((asdu_len == 0U) && (chunk_count > 1U))
        {
            chunk_count = 1U;
            asdu_len    = iec104_asdu_build_m_me_nc_1(header, &values[done_count], chunk_count, asdu, sizeof(asdu));
        }

        /* Adim 2 */
        if (asdu_len == 0U)
        {
            result.status = IEC104_SEND_INVALID;
            break;
        }

        /* Adim 3 */
        if (!iec104_session_send_asdu(&context.session, asdu, asdu_len))
        {
            result.status = IEC104_SEND_BUSY;
            break;
        }

        done_count += chunk_count;
    }

    result.sent = done_count;

    return result;
}

/* Zaman etiketli kisa kayan noktali olcum (M_ME_TF_1). */
static iec104_send_result_t send_m_me_tf_1(const iec104_asdu_header_t *header, const iec104_m_me_tf_1_t *values,
                                           size_t value_count)
{
    iec104_send_result_t result = { .status = IEC104_SEND_OK };
    size_t               done_count = 0U;

    while (done_count < value_count)
    {
        uint8_t asdu[IEC104_ASDU_MAX_LEN];
        size_t  chunk_count = value_count - done_count;

        if (chunk_count > IEC104_M_ME_TF_1_MAX_VALUES) {
            chunk_count = IEC104_M_ME_TF_1_MAX_VALUES;
        }

        /* Adim 1 */
        size_t asdu_len = iec104_asdu_build_m_me_tf_1(header, &values[done_count], chunk_count, asdu, sizeof(asdu));

        if ((asdu_len == 0U) && (chunk_count > 1U))
        {
            chunk_count = 1U;
            asdu_len    = iec104_asdu_build_m_me_tf_1(header, &values[done_count], chunk_count, asdu, sizeof(asdu));
        }

        /* Adim 2 */
        if (asdu_len == 0U)
        {
            result.status = IEC104_SEND_INVALID;
            break;
        }

        /* Adim 3 */
        if (!iec104_session_send_asdu(&context.session, asdu, asdu_len))
        {
            result.status = IEC104_SEND_BUSY;
            break;
        }

        done_count += chunk_count;
    }

    result.sent = done_count;

    return result;
}

/* ---- 6. Sorgu: ACT_CON, veri ASDU'lari, ACT_TERM ---- */

/* Sorgunun ACT_CON veya ACT_TERM'unu (IOA=0, QOI) kurar ve I cercevesi olarak gonderir; yanit yuvasini kullanmaz. */
static bool send_interrogation_frame(uint8_t cause, bool is_negative)
{
    const uint8_t body[IEC104_IOA_LEN + 1U] = {0U, 0U, 0U, context.interrogation.qoi};
    const iec104_asdu_header_t header = {
        .type_id            = IEC104_ASDU_TYPE_C_IC_NA_1,
        .object_count       = 1U,
        .cause              = cause,
        .is_test            = context.interrogation.is_test,
        .is_negative        = is_negative,
        .originator_address = context.interrogation.originator_address,
        .common_address     = context.config.common_address,
        .payload            = body,
        .payload_len        = sizeof(body)
    };
    uint8_t asdu[IEC104_ASDU_HEADER_LEN + sizeof(body)];
    size_t  asdu_len = 0U;

    return iec104_frame_build_asdu(&header, asdu, sizeof(asdu), &asdu_len) &&
           iec104_session_send_asdu(&context.session, asdu, asdu_len);
}

/*
 * Uygulamanin sectigi veri kumesini, offset'ten itibaren tipinin gonderim isleviyle gonderir. *sent_count islenen
 * nesne sayisidir; pencere dolarsa kalan nesne sayisindan kucuk olur. Gonderilecek nesne kalmadiysa (bos kume
 * dahil) hicbir sey gondermeden true doner. Nesne bildirip dizi vermeyen kumede ve kutuphanenin gondermedigi tipte
 * false doner.
 */
static bool send_data_set(const iec104_asdu_header_t *header, const iec104_data_set_t *data, size_t offset,
                          size_t *sent_count)
{
    *sent_count = 0U;
    if (offset >= data->object_count) {
        return true;
    }

    if (data->objects == NULL) {
        return false;
    }

    size_t               done_count = offset;
    iec104_send_result_t result     = { .status = IEC104_SEND_INVALID };

    /* Sorgu ve yayin kodlanamayan nesnede takilmaz: nesne loglanir, atlanir ve islenmis sayilir, arkadakiler gider. */
    while ((result.status == IEC104_SEND_INVALID) && (done_count < data->object_count))
    {
        const size_t count = data->object_count - done_count;

        switch (data->type_id)
        {
            case IEC104_ASDU_TYPE_M_SP_NA_1:
            {
                const iec104_m_sp_na_1_t *points = data->objects;

                result = send_m_sp_na_1(header, &points[done_count], count);
            }
            break;

            case IEC104_ASDU_TYPE_M_SP_TB_1:
            {
                const iec104_m_sp_tb_1_t *points = data->objects;

                result = send_m_sp_tb_1(header, &points[done_count], count);
            }
            break;

            case IEC104_ASDU_TYPE_M_ME_NC_1:
            {
                const iec104_m_me_nc_1_t *values = data->objects;

                result = send_m_me_nc_1(header, &values[done_count], count);
            }
            break;

            case IEC104_ASDU_TYPE_M_ME_TF_1:
            {
                const iec104_m_me_tf_1_t *values = data->objects;

                result = send_m_me_tf_1(header, &values[done_count], count);
            }
            break;

            default:
                return false;
        }

        done_count += result.sent;

        if (result.status == IEC104_SEND_INVALID)
        {
            log_skipped_object(data->type_id, done_count);
            done_count++;
        }
    }

    *sent_count = done_count - offset;

    return true;
}

/*
 * Kabul edilen sorguyu ilerletir. TX bir adimi kabul etmezse ayni adim sonraki cagrida yeniden denenir. Veri
 * kumelerini uygulama portu (iec104_get_interrogation_data) secer; basligi, kodlamayi ve bolmeyi kutuphane yapar.
 * index ve offset yalniz nesneler gonderime kabul edilince veya atlaninca ilerler.
 */
static void run_interrogation(void)
{
    interrogation_t *interrogation = &context.interrogation;

    if (interrogation->stage == INTERROGATION_IDLE) {
        return;
    }

    if (context.session.state == IEC104_SESSION_CLOSED)
    {
        IEC104_LOG_WARN("IEC104: Oturum kapandi, QOI=%u sorgusu silindi\r\n", (unsigned int)interrogation->qoi);
        *interrogation = (interrogation_t){ .stage = INTERROGATION_IDLE };

        return;
    }

    /* STOPDT sirasinda asama ve index korunur, veri portu cagrilmaz. Yuva doluysa once komut yaniti gider. */
    if ((context.session.state != IEC104_SESSION_STARTED) || (context.session.reply_len != 0U)) {
        return;
    }

    /* Adim 1: Olumlu ACT_CON. */
    if (interrogation->stage == INTERROGATION_CONFIRM)
    {
        if (!send_interrogation_frame(IEC104_FRAME_COT_ACT_CON, false)) {
            return;
        }

        interrogation->stage = INTERROGATION_DATA;
    }

    /* Adim 2: Veri. Her tur en fazla k penceresi kadar ASDU gider; pencere dolunca gonderim erken doner. */
    while (interrogation->stage == INTERROGATION_DATA)
    {
        /* Sorgu yanitinin COT'u QOI ile ayni sayidir (20 istasyon, 21..36 grup 1..16); OA sorgudan alinir. */
        const iec104_asdu_header_t header = {
            .cause              = interrogation->qoi,
            .originator_address = interrogation->originator_address,
            .common_address     = context.config.common_address
        };
        iec104_data_set_t        data        = {0};
        size_t                             sent_count  = 0U;
        iec104_data_status_t data_status =
            iec104_get_interrogation_data(interrogation->qoi, interrogation->index, &data);

        /* Kumenin kalan nesneleri gonderilir. Bos kume (object_count 0) atlanir; nesne bildirip dizi vermeyen
         * veya gonderilmeyen tip hatadir. Kume sirasi sinirinda hala END donmeyen port da hatadir; bu sinir
         * surekli bos kume veren portun turu kilitlemesini onler. */
        if ((data_status == IEC104_DATA_OK) &&
            ((interrogation->index >= IEC104_MAX_DATA_SET_COUNT) ||
             !send_data_set(&header, &data, interrogation->offset, &sent_count)))
        {
            data_status = IEC104_DATA_ERROR;
        }

        if (data_status != IEC104_DATA_OK)
        {
            interrogation->stage            = INTERROGATION_TERMINATE;
            interrogation->is_negative_term = (data_status != IEC104_DATA_END);
        }
        else
        {
            interrogation->offset += sent_count;

            /* Pencere doldu; kalan nesneler sonraki turda ayni kumeden surer. */
            if (interrogation->offset < data.object_count) {
                return;
            }

            interrogation->index++;
            interrogation->offset = 0U;
        }
    }

    /* Adim 3: ACT_TERM; veri portu hata verdiyse olumsuz. */
    if (!send_interrogation_frame(IEC104_FRAME_COT_ACT_TERM, interrogation->is_negative_term)) {
        return;
    }

    IEC104_LOG("IEC104 C_IC_NA_1: Sorgu bitti, QOI=%u P/N=%u kume=%u\r\n", (unsigned int)interrogation->qoi,
               (unsigned int)interrogation->is_negative_term, (unsigned int)interrogation->index);
    *interrogation = (interrogation_t){ .stage = INTERROGATION_IDLE };
}

/* ---- 7. Bir APDU'nun yolu ---- */

/*
 * rx_buffer icindeki tam APDU'yu isler: cerceve cozumu, oturum (sira numaralari, U istekleri), SBO temizligi ve
 * komut. I cercevesi disindaki APDU'lar Adim 4'te biter.
 */
static void process_apdu(size_t apdu_len)
{
    /* Adim 1: Kontrol alani ve I cercevesinde ASDU basligi cozulur. Komut basligi, oturum alim sirasini
     * ilerletmeden once dogrulanir. */
    const iec104_apci_result_t apci       = iec104_frame_parse_apci(context.rx_buffer, apdu_len);
    const bool                 is_i_frame = (apci.status == IEC104_APCI_OK) && (apci.format == IEC104_APCI_I);
    iec104_asdu_header_t       header     = { .status = IEC104_ASDU_HEADER_INVALID_ARGUMENT };

    if (is_i_frame)
    {
        header = iec104_frame_parse_asdu_header(&context.rx_buffer[IEC104_APCI_LEN], apdu_len - IEC104_APCI_LEN);
        if (!is_command_header_valid(&header))
        {
            iec104_session_close(&context.session, IEC104_SESSION_CLOSE_INVALID_FRAME);

            return;
        }
    }

    /* Adim 2: Oturum turun t1 kararini verir, sira numaralarini ve U isteklerini (STARTDT, STOPDT, TESTFR) isler;
     * bekleyen onaylar ve yuvadaki komut yaniti ikinci t1 karari verilmeden gonderilir. */
    const iec104_session_result_t session_result = iec104_session_handle_apci(&context.session, &apci);

    if (context.session.state != IEC104_SESSION_CLOSED) {
        iec104_session_send_pending(&context.session);
    }

    /* Adim 3: Suresi dolan select kayitlari silinir. Kabul edilen STOPDT_ACT, STOPDT_CON beklenmeden butun
     * kayitlari siler; suren sorgu duraklar. */
    const uint32_t now_ms = iec104_get_uptime_ms();

    clear_expired_selects(now_ms);
    if ((session_result == IEC104_SESSION_ACCEPTED) && (apci.status == IEC104_APCI_OK) &&
        (apci.format == IEC104_APCI_U) && (apci.u_command == IEC104_U_STOPDT_ACT))
    {
        clear_selects();
    }

    /* Adim 4: Yalniz oturumun kabul ettigi I cercevesi komut tasir. */
    if ((context.session.state == IEC104_SESSION_CLOSED) || (session_result != IEC104_SESSION_ACCEPTED) ||
        !is_i_frame)
    {
        return;
    }

    /* Adim 5: Onceki komutun yaniti hala yuvadaysa yeni komut islenmez. */
    if (context.session.reply_len != 0U)
    {
        IEC104_LOG_ERR("IEC104: Onceki komut yaniti gonderilemedi, yeni I cercevesi islenmiyor\r\n");
        iec104_session_close(&context.session, IEC104_SESSION_CLOSE_REPLY_OVERLOAD);

        return;
    }

    /* Adim 6: Reset karari yeni komut yuvayi doldurmadan once verilir; sonra komut denetlenir, yurutulur ve
     * yanitlanir. Bu satirdan sonraki ASDU hatalari kabul edilmis I cercevesinin sirasini degistirmez. */
    notify_reset_when_confirmed();
    handle_command(&header, now_ms);
}

/* ---- 8. Uygulamanin cagirdigi islevler ---- */

static iec104_session_config_t make_session_config(const iec104_protocol_config_t *config)
{
    return (iec104_session_config_t){
        .k                  = config->k,
        .w                  = config->w,
        .t1_ms              = config->t1_ms,
        .t2_ms              = config->t2_ms,
        .t3_ms              = config->t3_ms,
        .send_times_ms      = context.send_times_ms,
        .send_time_capacity = IEC104_MAX_K
    };
}

bool iec104_init(const iec104_protocol_config_t *config)
{
    context = (context_t){0};
    if (config == NULL) {
        return false;
    }

    /* Oturum ayarlari deneme acilisiyla denetlenir; kurallar tek yerde (iec104_session_open) kalir. */
    const iec104_session_config_t session_config = make_session_config(config);
    bool is_session_valid = iec104_session_open(&context.session, &session_config);
    bool is_command_valid = (config->common_address != 0U) && (config->common_address != BROADCAST_ADDRESS) &&
                            (!config->is_sbo_active || (config->select_timeout_ms != 0U));

    context.session  = (iec104_session_t){0};
    context.config   = *config;
    context.is_ready = is_session_valid && is_command_valid;
    if (context.is_ready)
    {
        IEC104_LOG("IEC104: CA=%u SBO=%u select suresi=%lu ms\r\n", (unsigned int)config->common_address,
                   (unsigned int)config->is_sbo_active, (unsigned long)config->select_timeout_ms);
    }
    else
    {
        IEC104_LOG_ERR("IEC104: Ayarlar gecersiz, baglanti kabul edilmeyecek\r\n");
    }

    return context.is_ready;
}

bool iec104_set_sbo(bool is_sbo_active, uint32_t select_timeout_ms)
{
    if (!context.is_ready) {
        return false;
    }

    if (is_sbo_active && (select_timeout_ms == 0U))
    {
        IEC104_LOG_ERR("IEC104: SBO acik ve sure 0 olamaz, onceki ayar korunuyor\r\n");

        return false;
    }

    /* Onceki moddan kalan select yeni moddaki execute ile eslesmemeli; ayni degerlerle cagri kayitlari korur. */
    if ((context.config.is_sbo_active != is_sbo_active) || (context.config.select_timeout_ms != select_timeout_ms))
    {
        context.config.is_sbo_active     = is_sbo_active;
        context.config.select_timeout_ms = select_timeout_ms;
        clear_selects();
        IEC104_LOG("IEC104: SBO=%u select suresi=%lu ms, select kayitlari silindi\r\n", (unsigned int)is_sbo_active,
                   (unsigned long)select_timeout_ms);
    }

    return true;
}

void iec104_close(void)
{
    context.session                = (iec104_session_t){0};
    context.rx_state               = FRAMESTART;
    context.rx_received_len        = 0U;
    context.rx_expected_len        = 0U;
    context.interrogation          = (interrogation_t){ .stage = INTERROGATION_IDLE };
    context.opened_ms              = 0U;
    context.was_link_active        = false;
    context.has_link_started       = false;
    context.is_end_of_init_pending = false;
    context.is_reset_pending       = false;
    context.is_close_notified      = false;
    clear_selects();
}

bool iec104_open(void)
{
    iec104_close();
    if (!context.is_ready) {
        return false;
    }

    const iec104_session_config_t session_config = make_session_config(&context.config);

    if (!iec104_session_open(&context.session, &session_config)) {
        return false;
    }

    context.opened_ms = iec104_get_uptime_ms();
    IEC104_LOG("IEC104: Oturum acildi\r\n");

    return true;
}

void iec104_receive(const uint8_t *data, size_t length)
{
    size_t offset = 0U;

    if (data == NULL) {
        return;
    }

    while ((offset < length) && (context.session.state != IEC104_SESSION_CLOSED))
    {
        /* Adim 1: Baytlardan bir APDU toplanir. Yarim APDU sonraki TCP parcasiyla tamamlanir. */
        const apdu_result_t apdu = assemble_apdu(&data[offset], length - offset);

        offset += apdu.consumed;

        /* Adim 2: Tam APDU islenir (oturum, komut, yanit); hatali baslangic veya uzunluk baglantiyi kapatir. */
        if (apdu.status == APDU_COMPLETE) {
            process_apdu(apdu.apdu_len);
        } else if (apdu.status == APDU_INVALID) {
            iec104_session_close(&context.session, IEC104_SESSION_CLOSE_INVALID_FRAME);
        } else {
            /* APDU yarim; kalan adimlar islenecek bir sey bulmaz. */
        }

        /* Adim 3: Kabul edilen sorgu ilerletilir. M_EI gonderilmeden sorgu cercevesi gitmez; komut yanitlari
         * beklemez. */
        if (!context.is_end_of_init_pending) {
            run_interrogation();
        }

        /* Adim 4: Oturumdaki degisiklikler ele alinir. Ayni TCP parcasindaki sonraki APDU bundan sonra islendigi
         * icin STARTDT'nin M_EI'si komut yanitlarindan once gider. */
        handle_session_changes();
    }
}

void iec104_poll(void)
{
    if (context.session.state == IEC104_SESSION_CLOSED) {
        return;
    }

    /* Adim 1: t1 karari, bekleyen U yanitlari, komut yaniti, S onayi ve t3 baglanti testi. */
    iec104_session_poll(&context.session);

    /* Adim 2: Baslatma sonu. Once zaman asimi, sonra yalniz aktarim surerken yeniden deneme (eski urunle ayni).
     * Oturum Adim 1'de kapandiysa ilk neden o olur. */
    if (context.is_end_of_init_pending && (context.session.state != IEC104_SESSION_CLOSED))
    {
        if ((uint32_t)(iec104_get_uptime_ms() - context.opened_ms) >= context.config.t1_ms) {
            iec104_session_close(&context.session, IEC104_SESSION_CLOSE_INIT_TIMEOUT);
        } else if (context.session.state == IEC104_SESSION_STARTED) {
            send_end_of_initialization();
        } else {
            /* STOPDT surerken bekler. */
        }
    }

    /* Adim 3: Suren sorgu. Oturum kapandiysa sorgu burada silinir. */
    if (!context.is_end_of_init_pending) {
        run_interrogation();
    }

    /* Adim 4: Oturumdaki degisiklikler ele alinir. */
    handle_session_changes();
}

bool iec104_is_link_active(void)
{
    return context.session.state == IEC104_SESSION_STARTED;
}

iec104_session_close_reason_t iec104_get_close_reason(void)
{
    return context.session.close_reason;
}

/* ---- 9. Izleme verisi gonderimi ---- */

void iec104_track_ack(void)
{
    iec104_session_track_ack(&context.session);
}

bool iec104_is_tracked_ack_received(void)
{
    return iec104_session_is_tracked_ack_received(&context.session);
}

/* Yanit ve sorgu her zaman once gider; STOPDT sirasinda ve M_EI'den once veri gonderilmez. */
bool iec104_can_send_data(void)
{
    return (context.session.state == IEC104_SESSION_STARTED) && !context.is_end_of_init_pending &&
           (context.session.reply_len == 0U) && (context.interrogation.stage == INTERROGATION_IDLE);
}

/* Veri ASDU'larinin ortak basligi; tipi ve nesne sayisini kodlayici yazar. */
static iec104_asdu_header_t make_data_header(uint8_t cause)
{
    return (iec104_asdu_header_t){
        .cause              = cause,
        .originator_address = context.config.originator_address,
        .common_address     = context.config.common_address
    };
}

iec104_send_result_t iec104_send_m_sp_na_1(uint8_t cause, const iec104_m_sp_na_1_t *points, size_t point_count)
{
    if ((points == NULL) && (point_count != 0U)) {
        return (iec104_send_result_t){ .status = IEC104_SEND_INVALID };
    }

    /* Gonderilecek nesne yoksa baglanti durumuna bakilmaz. */
    if (point_count == 0U) {
        return (iec104_send_result_t){ .status = IEC104_SEND_OK };
    }

    if (!iec104_can_send_data()) {
        return (iec104_send_result_t){ .status = IEC104_SEND_BUSY };
    }

    const iec104_asdu_header_t header = make_data_header(cause);

    return send_m_sp_na_1(&header, points, point_count);
}

iec104_send_result_t iec104_send_m_sp_tb_1(uint8_t cause, const iec104_m_sp_tb_1_t *points, size_t point_count)
{
    if ((points == NULL) && (point_count != 0U)) {
        return (iec104_send_result_t){ .status = IEC104_SEND_INVALID };
    }

    /* Gonderilecek nesne yoksa baglanti durumuna bakilmaz. */
    if (point_count == 0U) {
        return (iec104_send_result_t){ .status = IEC104_SEND_OK };
    }

    if (!iec104_can_send_data()) {
        return (iec104_send_result_t){ .status = IEC104_SEND_BUSY };
    }

    const iec104_asdu_header_t header = make_data_header(cause);

    return send_m_sp_tb_1(&header, points, point_count);
}

iec104_send_result_t iec104_send_m_me_nc_1(uint8_t cause, const iec104_m_me_nc_1_t *values, size_t value_count)
{
    if ((values == NULL) && (value_count != 0U)) {
        return (iec104_send_result_t){ .status = IEC104_SEND_INVALID };
    }

    /* Gonderilecek nesne yoksa baglanti durumuna bakilmaz. */
    if (value_count == 0U) {
        return (iec104_send_result_t){ .status = IEC104_SEND_OK };
    }

    if (!iec104_can_send_data()) {
        return (iec104_send_result_t){ .status = IEC104_SEND_BUSY };
    }

    const iec104_asdu_header_t header = make_data_header(cause);

    return send_m_me_nc_1(&header, values, value_count);
}

iec104_send_result_t iec104_send_m_me_tf_1(uint8_t cause, const iec104_m_me_tf_1_t *values, size_t value_count)
{
    if ((values == NULL) && (value_count != 0U)) {
        return (iec104_send_result_t){ .status = IEC104_SEND_INVALID };
    }

    /* Gonderilecek nesne yoksa baglanti durumuna bakilmaz. */
    if (value_count == 0U) {
        return (iec104_send_result_t){ .status = IEC104_SEND_OK };
    }

    if (!iec104_can_send_data()) {
        return (iec104_send_result_t){ .status = IEC104_SEND_BUSY };
    }

    const iec104_asdu_header_t header = make_data_header(cause);

    return send_m_me_tf_1(&header, values, value_count);
}

/*
 * Yayin: veri kumeleri porttan sirayla alinir ve gonderilir. Kaldigi yer cagiranin yapisinda durur; kutuphane yayin
 * durumu tutmaz. Kume gonderimi sorgu ile ayni yardimciyi (send_data_set) kullanir.
 */
iec104_publish_result_t iec104_publish(iec104_publish_t *publish, uint8_t publish_id)
{
    if (publish == NULL) {
        return IEC104_PUBLISH_ERROR;
    }

    /* Adim 1: Kapi kapaliyken urun verisi okunmaz; yayin kaldigi yerde bekler. */
    if (!iec104_can_send_data()) {
        return IEC104_PUBLISH_PENDING;
    }

    const iec104_asdu_header_t header = make_data_header(IEC104_FRAME_COT_SPONTANEOUS);
    iec104_publish_result_t    result = IEC104_PUBLISH_PENDING;

    /* Adim 2: Kumeler sirayla gonderilir. Her tur en fazla k penceresi kadar ASDU gider. */
    while (result == IEC104_PUBLISH_PENDING)
    {
        iec104_data_set_t          data        = {0};
        size_t                     sent_count  = 0U;
        const iec104_data_status_t data_status = iec104_get_publish_data(publish_id, publish->data_index, &data);

        if (data_status == IEC104_DATA_END)
        {
            result = IEC104_PUBLISH_DONE;
        }
        else if ((data_status != IEC104_DATA_OK) || (publish->data_index >= IEC104_MAX_DATA_SET_COUNT) ||
                 !send_data_set(&header, &data, publish->offset, &sent_count))
        {
            /* Port hatasi, END donmeyen port, dizi vermeyen kume veya gonderilmeyen tip. */
            result = IEC104_PUBLISH_ERROR;
        }
        else
        {
            publish->offset += sent_count;

            /* Pencere doldu; kalan nesneler sonraki cagrida ayni kumeden surer. */
            if (publish->offset < data.object_count) {
                return IEC104_PUBLISH_PENDING;
            }

            publish->data_index++;
            publish->offset = 0U;
        }
    }

    /* Adim 3: Yayin bitti veya birakildi; yapi yeni yayin icin sifirlanir. */
    if (result == IEC104_PUBLISH_ERROR) {
        IEC104_LOG_ERR("IEC104: Yayin birakildi, kimlik=%u kume=%u\r\n", (unsigned int)publish_id,
                       (unsigned int)publish->data_index);
    }

    *publish = (iec104_publish_t){0};

    return result;
}

/*** end of file ***/
