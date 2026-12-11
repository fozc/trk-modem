/*
 * iec104_adapter.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Eski libiec104 API'sini yeni iec104 kutuphanesi uzerinde gercekler ve kutuphane portlarini urun
 * servislerine (io callback'leri, RTC, tick) baglar.
 */

#define CSLOG_MODULE LOG_MOD_IEC104

#include "iec104_adapter.h"

#include "iec104_control.h"
#include "iec104_frame.h"
#include "iec104_port.h"
#include "iec104_rx.h"
#include "iec104_session.h"
#include "breaker.h"
#include "cp56time2a.h"
#include "iec104_config.h"
#include "iec104_util.h"
#include "console_logger_config.h"

#include "bsp.h"
#include "rtc.h"

#include <string.h>

/* Eski motorla ayni TCP giris tamponu boyutu; tasarsa baglanti RX_OVERFLOW ile kapanir. */
#define RX_BUFFER_SIZE       1280U

/* Eski k_max uint8_t oldugu icin en fazla 255 onaysiz I cercevesinin zamani tutulur. */
#define SEND_TIME_SLOTS      UINT8_MAX

#define MS_PER_SECOND        1000U

/* COI (IEC 60870-5-101 7.2.6.21): eski urun her zaman 0 (yerel acilis) gonderir. */
#define COI_LOCAL_POWER_ON   0U

/* Genel adres (65535) istasyon adresi olamaz; 0 kullanilmaz. */
#define BROADCAST_ADDRESS    UINT16_C(0xFFFF)

/* Eski motorun yapilandirma verilmediginde kullandigi zamanlayici ve pencere degerleri. */
#define DEFAULT_T1_SECONDS   45U
#define DEFAULT_T2_SECONDS   30U
#define DEFAULT_K            64U
#define DEFAULT_W            32U

/*
 * Eski API baglam parametresi tasimadigi icin adaptorun durumu dosya kapsamli tek nesnededir. Eski motorla ayni
 * cagri yollarindan (GSM verisi ve IEC 104 sureci) erisilir; ISR erisimi yoktur, erisim sozlesmesi degismez.
 */
typedef struct
{
    iec104_io_t                 io;
    iec104_config_t             config;
    iec104_local_io_config_t    local_io;
    iec104_session_t            session;
    iec104_rx_t                 rx;
    iec104_control_t            control;
    uint32_t                    send_times_ms[SEND_TIME_SLOTS];
    uint8_t                     rx_buffer[RX_BUFFER_SIZE];
    size_t                      rx_buffer_len;
    bool                        is_config_ready;        /* Saklanan ayar gecerli; degilse baglanti kabul edilmez. */
    bool                        has_session;            /* Bu soket icin oturum acildi; soket reseti temizler. */
    bool                        was_link_active;        /* Onceki turda oturum STARTED idi. */
    bool                        has_link_started;       /* Bu TCP oturumunda ilk STARTDT kabul edildi. */
    bool                        is_end_of_init_pending; /* M_EI_NA_1 henuz TX'e kabul edilmedi. */
    uint32_t                    session_opened_ms;      /* INIT_TIMEOUT suresi bu andan sayilir. */
    bool                        is_close_requested;     /* REQUEST_SOCKET_CLOSE bu baglantida bildirildi. */
    bool                        is_reset_pending;       /* C_RP_NA_1 olumlu ACT_CON'un gonderilmesini bekliyor. */
    iec104_close_reason_t       close_reason;           /* Ilk kapanis nedeni; soket reseti temizler. */
} adapter_t;

static adapter_t adapter;

static void notify_event(iec104_event_t event)
{
    if (adapter.io.on_event != NULL) {
        adapter.io.on_event(event);
    }
}

/* Anlamlar karsilikli, sayisal degerler farkli; dogrudan cast yanlis elog nedeni uretir. */
static iec104_close_reason_t to_close_reason(iec104_session_close_reason_t reason)
{
    iec104_close_reason_t close_reason = IEC104_CLOSE_NONE;

    switch (reason)
    {
        case IEC104_SESSION_CLOSE_ACK_TIMEOUT:
            close_reason = IEC104_CLOSE_ACK_TIMEOUT;
        break;

        case IEC104_SESSION_CLOSE_TESTFR_TIMEOUT:
            close_reason = IEC104_CLOSE_TESTFR_TIMEOUT;
        break;

        case IEC104_SESSION_CLOSE_REPLY_TIMEOUT:
            close_reason = IEC104_CLOSE_REPLY_TIMEOUT;
        break;

        case IEC104_SESSION_CLOSE_INVALID_ACK:
            close_reason = IEC104_CLOSE_INVALID_ACK;
        break;

        case IEC104_SESSION_CLOSE_SEQUENCE_ERROR:
            close_reason = IEC104_CLOSE_SEQUENCE_ERROR;
        break;

        case IEC104_SESSION_CLOSE_INVALID_FRAME:
            close_reason = IEC104_CLOSE_INVALID_FRAME;
        break;

        case IEC104_SESSION_CLOSE_NOT_STARTED:
            close_reason = IEC104_CLOSE_NOT_STARTED;
        break;

        case IEC104_SESSION_CLOSE_REPLY_OVERLOAD:
            close_reason = IEC104_CLOSE_REPLY_OVERLOAD;
        break;

        default:
            /* NONE: oturum kapanmadi. */
        break;
    }

    return close_reason;
}

/* Ilk kapanis nedeni soket kapanana kadar korunur; sonraki hatalar onu ezmez. Kapatma istegi bir kez gider. */
static void close_connection(iec104_close_reason_t reason)
{
    if (adapter.close_reason == IEC104_CLOSE_NONE) {
        adapter.close_reason = reason;
    }

    if (!adapter.is_close_requested)
    {
        adapter.is_close_requested = true;
        adapter.is_reset_pending   = false;
        CSLOG_WARN("IEC104 Adaptor: Baglanti kapatiliyor, neden=%u\r\n", (unsigned int)adapter.close_reason);
        notify_event(IEC104_EVT_REQUEST_SOCKET_CLOSE);
    }
}

/* t3 iec104_init/iec104_apply_config icinde sinirlanir; oturum ve iec104_get_t3_timeout() ayni degeri gorur. */
static iec104_session_config_t make_session_config(const iec104_config_t *config)
{
    return (iec104_session_config_t){
        .k                  = config->k_max,
        .w                  = config->w_max,
        .t1_ms              = (uint32_t)config->t1_max * MS_PER_SECOND,
        .t2_ms              = (uint32_t)config->t2_max * MS_PER_SECOND,
        .t3_ms              = (uint32_t)config->t3_max * MS_PER_SECOND,
        .send_times_ms      = adapter.send_times_ms,
        .send_time_capacity = SEND_TIME_SLOTS
    };
}

/* Yeni oturum ve kontrolun kabul ettigi ayarlar: t2 < t1, sifir olmayan pencereler ve gecerli istasyon adresi.
 * Eski motor bunlari denetlemiyordu; gecersiz ayar kopyalanmadan once reddedilir. */
static bool is_config_valid(const iec104_config_t *config)
{
    return (config->k_max != 0U) && (config->w_max != 0U) && (config->t2_max != 0U) &&
           (config->t2_max < config->t1_max) && (config->common_address != 0U) &&
           (config->common_address != BROADCAST_ADDRESS);
}

/* Eski motorla ayni: SBO suresi saniyedir, 0 ise SBO_SELECT_TIMEOUT kullanilir. Reset IOA'si modem reset IOA'sidir. */
static bool init_control(void)
{
    uint32_t select_timeout_s = (adapter.config.sbo_execute_timeout != 0U) ? adapter.config.sbo_execute_timeout
                                                                            : (uint32_t)SBO_SELECT_TIMEOUT;
    const iec104_control_config_t control_config = {
        .station_address   = adapter.config.common_address,
        .is_sbo_active     = (adapter.config.is_sbo_active != 0U),
        .select_timeout_ms = select_timeout_s * MS_PER_SECOND,
        .reset_ioa         = iec104_ioa_3byte_to_uint32(adapter.config.ioa_modem_reset)
    };

    bool is_ready = iec104_control_init(&adapter.control, &control_config);

    if (!is_ready)
    {
        CSLOG_ERR("IEC104 Adaptor: Kontrol yapilandirmasi gecersiz, CA=%u; komutlar islenmeyecek\r\n",
                  (unsigned int)adapter.config.common_address);
    }

    return is_ready;
}

/* Reset istegi olumlu ACT_CON gonderilip yuva bosalinca bir kez tuketilir; baglanti once kapanirsa silinir. */
static void update_reset_request(void)
{
    if (!adapter.is_reset_pending) {
        return;
    }

    if ((adapter.session.state == IEC104_SESSION_CLOSED) || adapter.is_close_requested)
    {
        adapter.is_reset_pending = false;
        CSLOG_WARN("IEC104 Adaptor: Reset onayi gonderilmeden baglanti kapandi, istek silindi\r\n");
    }
    else if (adapter.session.reply_len == 0U)
    {
        adapter.is_reset_pending = false;
        CSLOG("IEC104 Adaptor: Reset onayi gonderildi, yeniden baslatma isteniyor\r\n");
        notify_event(IEC104_EVT_REBOOT_REQUESTED);
    }
    else
    {
        /* Onay hala yuvada; sonraki turda tekrar bakilir. */
    }
}

/* M_EI_NA_1 (tip 70): COT=4, IOA=0, COI=0. Eski iec104_send_end_of_initialization() ile ayni ASDU. */
static void send_end_of_initialization(void)
{
    const uint8_t body[IEC104_IOA_LEN + 1U] = {0U, 0U, 0U, COI_LOCAL_POWER_ON};
    const iec104_asdu_header_result_t header = {
        .type_id            = IEC104_ASDU_TYPE_M_EI_NA_1,
        .object_count       = 1U,
        .cause              = IEC104_FRAME_COT_INITIALIZED,
        .originator_address = adapter.config.originator_address,
        .common_address     = adapter.config.common_address,
        .payload            = body,
        .payload_len        = sizeof(body)
    };
    uint8_t asdu[IEC104_ASDU_HEADER_LEN + sizeof(body)];
    size_t  asdu_len = 0U;

    if (iec104_frame_build_asdu(&header, asdu, sizeof(asdu), &asdu_len) &&
        iec104_session_send_asdu(&adapter.session, asdu, asdu_len))
    {
        adapter.is_end_of_init_pending = false;
        CSLOG("IEC104 Adaptor: Baslatma sonu (M_EI_NA_1) gonderildi\r\n");
    }
}

/* Eski motordaki sira: once zaman asimi, sonra yalniz aktarim surerken yeniden deneme. */
static void update_end_of_initialization(void)
{
    if (!adapter.is_end_of_init_pending) {
        return;
    }

    if ((iec104_get_uptime_ms() - adapter.session_opened_ms) >= ((uint32_t)adapter.config.t1_max * MS_PER_SECOND))
    {
        close_connection(IEC104_CLOSE_INIT_TIMEOUT);
    }
    else if (adapter.session.state == IEC104_SESSION_STARTED)
    {
        send_end_of_initialization();
    }
    else
    {
        /* STOPDT surerken bekler. */
    }
}

/* Her STARTED gecisi: TCP oturumunun ilk STARTDT'sinde M_EI baslatilir ve bir kez denenir, sonra LINK_ACTIVATED
 * bildirilir. Eski motor olayi M_EI gonderilemese de bildirir; M_EI sonraki turlarda yeniden denenir. */
static void update_link_state(void)
{
    bool is_link_active = (adapter.session.state == IEC104_SESSION_STARTED);

    if (is_link_active && !adapter.was_link_active)
    {
        if (!adapter.has_link_started)
        {
            adapter.has_link_started       = true;
            adapter.is_end_of_init_pending = true;
        }

        if (adapter.is_end_of_init_pending) {
            send_end_of_initialization();
        }

        CSLOG("IEC104 Adaptor: Veri aktarimi basladi\r\n");
        notify_event(IEC104_EVT_LINK_ACTIVATED);
    }

    adapter.was_link_active = is_link_active;
}

/* Her APDU ve zamanlayici turundan sonra: reset istegi, baglanti durumu ve kapanis bildirimi bu sirayla. Ayni TCP
 * parcasindaki sonraki APDU bundan sonra islendigi icin STARTDT'nin M_EI'si komut yanitlarindan once gider. */
static void finish_turn(void)
{
    update_reset_request();
    update_link_state();

    if (adapter.session.state == IEC104_SESSION_CLOSED) {
        close_connection(to_close_reason(adapter.session.close_reason));
    }
}

/* Tampondaki TCP baytlari APDU APDU alim, kontrol ve sorgu adimlarindan gecirilir. */
static void process_rx_buffer(void)
{
    size_t offset = 0U;

    while ((offset < adapter.rx_buffer_len) && (adapter.session.state != IEC104_SESSION_CLOSED))
    {
        iec104_rx_result_t received = iec104_rx_process(&adapter.rx, &adapter.session, &adapter.rx_buffer[offset],
                                                        adapter.rx_buffer_len - offset);
        if (received.consumed == 0U) {
            break;
        }

        offset += received.consumed;

        /* Reset karari, yeni komut yanit yuvasini doldurmadan once verilir. */
        update_reset_request();

        iec104_control_result_t result = iec104_control_process(&adapter.control, &adapter.session, &received);
        if (result.status == IEC104_CONTROL_RESET_REQUEST) {
            adapter.is_reset_pending = true;
        }

        /* M_EI gonderilmeden sorgu verisi gitmez (eski motordaki kapi); komut yanitlari beklemez. */
        if (!adapter.is_end_of_init_pending) {
            iec104_control_poll(&adapter.control, &adapter.session);
        }

        finish_turn();
    }

    /* Kalan yarim APDU rx icinde tutulur; kapali oturumda kalan baytlar eski motordaki gibi atilir. */
    adapter.rx_buffer_len = 0U;
}

void iec104_init(const iec104_io_t *io_cfg, const iec104_config_t *iec104_config)
{
    adapter.io       = (io_cfg != NULL) ? *io_cfg : (iec104_io_t){0};
    adapter.local_io = (iec104_local_io_config_t)IEC104_LOCAL_IO_DEFAULTS;
    adapter.config   = (iec104_config_t){
        .t1_max              = DEFAULT_T1_SECONDS,
        .t2_max              = DEFAULT_T2_SECONDS,
        .t3_max              = IEC104_T3_DEFAULT_SECONDS,
        .k_max               = DEFAULT_K,
        .w_max               = DEFAULT_W,
        .sbo_execute_timeout = SBO_SELECT_TIMEOUT,
        .originator_address  = 1U,
        .common_address      = 1U
    };

    /* Eski motorla ayni: verilen ayar oldugu gibi saklanir; port, SBO ve adresler korunur. */
    if (iec104_config == NULL) {
        CSLOG_WARN("IEC104 Adaptor: Yapilandirma yok, varsayilanlar kullaniliyor\r\n");
    } else {
        adapter.config = *iec104_config;
    }

    /* Eski motorla ayni: aralik disindaki t3 saklanan ayara varsayilan olarak yazilir. */
    if ((adapter.config.t3_max < IEC104_T3_MIN_SECONDS) || (adapter.config.t3_max > IEC104_T3_MAX_SECONDS)) {
        adapter.config.t3_max = IEC104_T3_DEFAULT_SECONDS;
    }

    /* Gecersiz kurulum varsayilanlarla degistirilmez, reddedilir: baglanti kabul edilmez, role surulmez. Web'den
     * duzeltilen ayar soket kapanisinda iec104_apply_config() ile gelir. */
    adapter.is_config_ready = is_config_valid(&adapter.config);
    if (!adapter.is_config_ready)
    {
        CSLOG_ERR("IEC104 Adaptor: Zamanlayici, pencere veya CA gecersiz (CA=%u); baglanti kabul edilmeyecek\r\n",
                  (unsigned int)adapter.config.common_address);
    }

    iec104_reset();
}

bool iec104_apply_config(const iec104_config_t *new_config)
{
    if (adapter.has_session || (new_config == NULL) || !is_config_valid(new_config) ||
        (new_config->t3_max < IEC104_T3_MIN_SECONDS) || (new_config->t3_max > IEC104_T3_MAX_SECONDS))
    {
        return false;
    }

    adapter.config          = *new_config;
    adapter.is_config_ready = true;
    (void)init_control();

    return true;
}

bool iec104_apply_local_io(const iec104_local_io_config_t *settings)
{
    if (adapter.has_session || (settings == NULL)) {
        return false;
    }

    adapter.local_io = *settings;

    return true;
}

void iec104_data_received(const uint8_t *data, uint16_t length)
{
    if ((data == NULL) || (length == 0U))
    {
        CSLOG_WARN("IEC104 Adaptor: Gecersiz alim\r\n");

        return;
    }

    /* Kapanis istendikten sonra gelen baytlar soket kapanana kadar islenmez. */
    if (adapter.is_close_requested) {
        return;
    }

    if ((adapter.rx_buffer_len + length) > sizeof(adapter.rx_buffer))
    {
        close_connection(IEC104_CLOSE_RX_OVERFLOW);

        return;
    }

    (void)memcpy(&adapter.rx_buffer[adapter.rx_buffer_len], data, length);
    adapter.rx_buffer_len += length;
}

void libiec104_poll(void)
{
    /* Adim 1: Bu soketin ilk verisiyle oturum acilir. Protokol kapanisindan sonra soket reseti gelmeden yeniden
     * acilmaz. Oturum bos baglantida acilmadigi icin TCP yokken t3 islemez. */
    if (!adapter.is_config_ready && (adapter.rx_buffer_len != 0U))
    {
        /* Gecersiz kurulumda gelen veri islenmez; kapanis nedeni eski listede olmadigi icin NONE kalir. */
        adapter.rx_buffer_len = 0U;
        close_connection(IEC104_CLOSE_NONE);

        return;
    }

    if (!adapter.has_session && !adapter.is_close_requested && (adapter.rx_buffer_len != 0U))
    {
        const iec104_session_config_t session_config = make_session_config(&adapter.config);

        adapter.has_session = true;
        if (!iec104_session_open(&adapter.session, &session_config))
        {
            close_connection(IEC104_CLOSE_INVALID_FRAME);

            return;
        }

        adapter.session_opened_ms = iec104_get_uptime_ms();
        CSLOG("IEC104 Adaptor: Oturum acildi\r\n");
    }

    if (!adapter.has_session || adapter.is_close_requested) {
        return;
    }

    /* Adim 2: GSM'den gelen baytlar eski motordaki gibi burada, IEC 104 surecinde islenir. */
    process_rx_buffer();

    /* Adim 3: Zamanlayicilar, bekleyen onaylar, baslatma sonu ve suren sorgu. */
    if (adapter.session.state != IEC104_SESSION_CLOSED)
    {
        iec104_session_poll(&adapter.session);

        /* Oturum bu turda kapandiysa (ornegin ACK_TIMEOUT) ilk neden o olur; eski motorda da onay zaman asimi
         * baslatma zaman asimindan once denetlenir. */
        if (adapter.session.state != IEC104_SESSION_CLOSED) {
            update_end_of_initialization();
        }

        if (!adapter.is_end_of_init_pending && !adapter.is_close_requested) {
            iec104_control_poll(&adapter.control, &adapter.session);
        }
    }

    finish_turn();
}

void iec104_tick(void)
{
    /* Yeni kutuphane sureleri iec104_get_uptime_ms() ile milisaniye olarak olcer; urun sureci degismesin diye
     * eski 1 s tick girisi korunur. */
}

void iec104_reset(void)
{
    adapter.session                = (iec104_session_t){ .state = IEC104_SESSION_CLOSED };
    adapter.rx                     = (iec104_rx_t){0};
    adapter.rx_buffer_len          = 0U;
    adapter.has_session            = false;
    adapter.was_link_active        = false;
    adapter.has_link_started       = false;
    adapter.is_end_of_init_pending = false;
    adapter.session_opened_ms      = 0U;
    adapter.is_close_requested     = false;
    adapter.is_reset_pending       = false;
    adapter.close_reason           = IEC104_CLOSE_NONE;
    (void)init_control();
}

iec104_close_reason_t iec104_get_close_reason(void)
{
    return adapter.close_reason;
}

bool iec104_is_link_active(void)
{
    return adapter.has_session && !adapter.is_close_requested && (adapter.session.state == IEC104_SESSION_STARTED);
}

uint16_t iec104_get_t3_timeout(void)
{
    return adapter.config.t3_max;
}

uint16_t iec104_get_listen_port(void)
{
    return adapter.config.scada_port;
}

/* ---- iec104_port.h gerceklemesi ---- */

bool iec104_send_frame(void *tx_context, const uint8_t *frame, size_t frame_len)
{
    (void)tx_context;

    /* Eski io.send sozlesmesi: 0 basari, -1 ret. APDU en fazla 255 bayt oldugu icin uint16_t'ye sigar. */
    if ((adapter.io.send == NULL) || (frame == NULL) || (frame_len == 0U) || (frame_len > IEC104_APDU_MAX_LEN)) {
        return false;
    }

    return adapter.io.send(frame, (uint16_t)frame_len) == 0;
}

uint32_t iec104_get_uptime_ms(void)
{
    return bsp_get_tick();
}

static bool ioa_in_range(uint32_t ioa, uint32_t first, uint32_t length)
{
    return (ioa >= first) && ((ioa - first) < length);
}

/* Eski motordaki kural: aralik bir role veya DIN IOA'sini kapsiyor mu. Ilk adres 0 ise aralik kullanilmaz. */
static bool covers_local_io(uint32_t first, uint32_t length)
{
    if (first == 0U) {
        return false;
    }

    for (size_t relay = 0U; relay < IEC104_RELAY_COUNT; relay++)
    {
        if (ioa_in_range(adapter.local_io.relay[relay], first, length)) {
            return true;
        }
    }

    for (size_t din = 0U; din < IEC104_DIN_COUNT; din++)
    {
        if (ioa_in_range(adapter.local_io.din[din], first, length)) {
            return true;
        }
    }

    return false;
}

/* Eski configured_ioa_overlaps(): batarya, modem reset, kullanilan hatlarin nokta IOA'lari ve ariza araliklari
 * role/DIN IOA'lariyla cakisirsa iki role de reddedilir. */
static bool has_local_io_overlap(void)
{
    if (covers_local_io(iec104_ioa_3byte_to_uint32(adapter.config.ioa_aku_uyarisi), 1U) ||
        covers_local_io(iec104_ioa_3byte_to_uint32(adapter.config.ioa_modem_reset), 1U))
    {
        return true;
    }

    const uint32_t span = TEMPORARY_FAULT_COUNT * TEMPORARY_FAULT_FIELDS_PER_RECORD * (uint32_t)PHASE_MAX;

    for (uint32_t line_index = 0U; line_index < MAX_POWER_LINE_COUNT; line_index++)
    {
        const power_line_t *line = breaker_get_power_line_by_idx(line_index);
        if ((line == NULL) || (line->iec104.in_use == 0U)) {
            continue;
        }

        const ioa_3byte_t *points[] = {
            line->iec104.anlik_akim, line->iec104.trip_failed, line->iec104.enerji_varyok,
            line->iec104.yuk_akimi_varyok, line->iec104.rf_haberlesme_varyok
        };

        for (size_t field = 0U; field < (sizeof(points) / sizeof(points[0])); field++)
        {
            for (size_t phase = 0U; phase < (size_t)PHASE_MAX; phase++)
            {
                if (covers_local_io(iec104_ioa_3byte_to_uint32(points[field][phase]), 1U)) {
                    return true;
                }
            }
        }

        const uint32_t temporary = iec104_ioa_3byte_to_uint32(line->iec104.temporary_fault);
        const uint32_t permanent = iec104_ioa_3byte_to_uint32(line->iec104.permanent_fault);

        if (covers_local_io(temporary + (line_index * span), span) ||
            covers_local_io(permanent + (line_index * span), span))
        {
            return true;
        }
    }

    return false;
}

bool iec104_is_single_command_supported(uint32_t ioa)
{
    bool is_relay = (ioa == adapter.local_io.relay[0]) || (ioa == adapter.local_io.relay[1]);

    if (!is_relay || (adapter.io.set_relay == NULL)) {
        return false;
    }

    if (has_local_io_overlap())
    {
        CSLOG_ERR("IEC104 Adaptor: Role/DIN IOA araligi yapilandirilmis noktalarla cakisiyor, IOA=%lu\r\n",
                  (unsigned long)ioa);

        return false;
    }

    return true;
}

bool iec104_execute_single_command(uint32_t ioa, bool value)
{
    /* iec104_is_single_command_supported() IOA'nin iki roleden biri oldugunu dogruladi. */
    uint8_t channel = 1U;

    if (ioa == adapter.local_io.relay[0]) {
        channel = 0U;
    }

    return (adapter.io.set_relay != NULL) && adapter.io.set_relay(channel, value);
}

/* Eski cp56time2a_t kablodaki 7 baytlik duzenle aynidir (eski motor _Static_assert ile denetler). */
iec104_cp56time2a_t iec104_get_clock(void)
{
    const cp56time2a_t now = cp56time2a_now();
    uint8_t bytes[IEC104_CP56TIME2A_LEN];

    _Static_assert(sizeof(now) == IEC104_CP56TIME2A_LEN, "cp56time2a_t kablo duzeninde 7 bayt olmali");
    (void)memcpy(bytes, &now, sizeof(bytes));

    return iec104_frame_parse_cp56time2a(bytes);
}

/* Eski apply_clock_time() ile ayni yol: dogrulanan zaman RTC'ye RTC_SOURCE_IEC104 kaynagiyla yazilir. */
bool iec104_set_clock(const iec104_cp56time2a_t *time)
{
    uint8_t      bytes[IEC104_CP56TIME2A_LEN];
    cp56time2a_t timestamp;

    if (time == NULL) {
        return false;
    }

    iec104_frame_write_cp56time2a(time, bytes);
    (void)memcpy(&timestamp, bytes, sizeof(timestamp));

    if (!cp56time2a_is_valid(&timestamp)) {
        return false;
    }

    const bsp_rtc_t decoded  = cp56time2a_to_rtc(&timestamp);
    const rtc_t     new_time = {
        .millisec = decoded.millisec,
        .second   = decoded.second,
        .minute   = decoded.minute,
        .hour     = decoded.hour,
        .day      = decoded.day,
        .month    = decoded.month,
        .year     = decoded.year
    };

    return rtc_sync_with_source(&new_time, RTC_SOURCE_IEC104);
}

/* GI verisi urune baglanana kadar sorgu desteklenmez; SCADA olumsuz ACT_CON alir. */
bool iec104_is_interrogation_supported(uint8_t qoi)
{
    (void)qoi;

    return false;
}

iec104_interrogation_data_status_t iec104_build_interrogation_asdu(const iec104_asdu_header_result_t *header,
                                                                   size_t index, uint8_t *asdu, size_t asdu_size,
                                                                   size_t *asdu_len)
{
    (void)header;
    (void)index;
    (void)asdu;
    (void)asdu_size;
    (void)asdu_len;

    return IEC104_INTERROGATION_DATA_END;
}

/*** end of file ***/
