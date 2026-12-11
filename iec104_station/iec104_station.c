/*
 * iec104_station.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kontrollu istasyonun (RTU) urun tarafi: eski libiec104 API'sini yeni iec104 kutuphanesine baglar ve kutuphane
 * portlarini urun servisleriyle (io callback'leri, RTC, tick, IOA haritasi) gercekler. Protokol akisi
 * kutuphanededir (iec104_1.c).
 */

#define CSLOG_MODULE LOG_MOD_IEC104

#include "iec104_station.h"

#include "iec104_1.h"
#include "iec104_frame.h"
#include "iec104_port.h"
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

/* Batarya uyarisi SIQ'su: bit 0 deger (SPI), bitler 4-7 kalite (BL, SB, NT, IV). Bitler 1-3 ayrilmistir. */
#define SIQ_VALUE_BIT        0x01U
#define SIQ_QUALITY_MASK     0xF0U

#define MS_PER_SECOND        1000U

/* Genel adres (65535) istasyon adresi olamaz; 0 kullanilmaz. */
#define BROADCAST_ADDRESS    UINT16_C(0xFFFF)

/* Eski motorun yapilandirma verilmediginde kullandigi zamanlayici ve pencere degerleri. */
#define DEFAULT_T1_SECONDS   45U
#define DEFAULT_T2_SECONDS   30U
#define DEFAULT_K            64U
#define DEFAULT_W            32U

/*
 * Eski API baglam parametresi tasimadigi icin istasyon modulunun durumu dosya kapsamli tek nesnededir. Eski
 * motorla ayni cagri yollarindan (GSM verisi ve IEC 104 sureci) erisilir; ISR erisimi yoktur, erisim sozlesmesi
 * degismez.
 */
typedef struct
{
    iec104_io_t                 io;
    iec104_config_t             config;
    iec104_local_io_config_t    local_io;
    uint8_t                     rx_buffer[RX_BUFFER_SIZE];
    size_t                      rx_buffer_len;
    bool                        is_config_ready;    /* Saklanan ayar gecerli; degilse baglanti kabul edilmez. */
    bool                        has_session;        /* Bu soket icin oturum acildi; soket reseti temizler. */
    bool                        is_close_requested; /* REQUEST_SOCKET_CLOSE bu baglantida bildirildi. */
    iec104_close_reason_t       close_reason;       /* Ilk kapanis nedeni; soket reseti temizler. */
    bool                        has_battery_sent;   /* Bu baglantida batarya uyarisi TX'e kabul edildi. */
    uint8_t                     last_battery_siq;   /* Son kabul edilen batarya SIQ'su (hattaki bayt). */
} station_t;

static station_t station;

static void notify_event(iec104_event_t event)
{
    if (station.io.on_event != NULL) {
        station.io.on_event(event);
    }
}

/* Anlamlar karsilikli, sayisal degerler farkli; dogrudan cast yanlis elog nedeni uretir. */
static iec104_close_reason_t map_close_reason(iec104_session_close_reason_t reason)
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

        case IEC104_SESSION_CLOSE_INIT_TIMEOUT:
            close_reason = IEC104_CLOSE_INIT_TIMEOUT;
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
    if (station.close_reason == IEC104_CLOSE_NONE) {
        station.close_reason = reason;
    }

    if (!station.is_close_requested)
    {
        station.is_close_requested = true;
        CSLOG_WARN("IEC104 Istasyon: Baglanti kapatiliyor, neden=%u\r\n", (unsigned int)station.close_reason);
        notify_event(IEC104_EVT_REQUEST_SOCKET_CLOSE);
    }
}

/* Eski ayarlari kutuphane ayarlarina cevirir: sureler saniyeden milisaniyeye; SBO suresi 0 ise SBO_SELECT_TIMEOUT
 * kullanilir (eski motorla ayni). Reset IOA'si modem reset IOA'sidir. */
static iec104_config_1_t make_library_config(const iec104_config_t *config)
{
    uint32_t select_timeout_s = (config->sbo_execute_timeout != 0U) ? config->sbo_execute_timeout
                                                                     : (uint32_t)SBO_SELECT_TIMEOUT;

    return (iec104_config_1_t){
        .common_address     = config->common_address,
        .originator_address = config->originator_address,
        .k                  = config->k_max,
        .w                  = config->w_max,
        .t1_ms              = (uint32_t)config->t1_max * MS_PER_SECOND,
        .t2_ms              = (uint32_t)config->t2_max * MS_PER_SECOND,
        .t3_ms              = (uint32_t)config->t3_max * MS_PER_SECOND,
        .is_sbo_active      = (config->is_sbo_active != 0U),
        .select_timeout_ms  = select_timeout_s * MS_PER_SECOND,
        .reset_ioa          = iec104_ioa_3byte_to_uint32(config->ioa_modem_reset)
    };
}

/* Kutuphanenin kabul ettigi ayarlar: t2 < t1, sifir olmayan pencereler ve gecerli istasyon adresi. Eski motor
 * bunlari denetlemiyordu; gecersiz ayar saklanan ayarin uzerine yazilmadan once reddedilir. */
static bool is_config_valid(const iec104_config_t *config)
{
    return (config->k_max != 0U) && (config->w_max != 0U) && (config->t2_max != 0U) &&
           (config->t2_max < config->t1_max) && (config->common_address != 0U) &&
           (config->common_address != BROADCAST_ADDRESS);
}

/* Saklanan ayari kutuphaneye verir. Gecersiz ayarda baglanti kabul edilmez, role surulmez. */
static void apply_config(void)
{
    const iec104_config_1_t library_config = make_library_config(&station.config);

    station.is_config_ready = is_config_valid(&station.config) && iec104_init_1(&library_config);
    if (!station.is_config_ready)
    {
        CSLOG_ERR("IEC104 Istasyon: Zamanlayici, pencere veya CA gecersiz (CA=%u); baglanti kabul edilmeyecek\r\n",
                  (unsigned int)station.config.common_address);
    }
}

void iec104_init(const iec104_io_t *io_cfg, const iec104_config_t *iec104_config)
{
    station.io       = (io_cfg != NULL) ? *io_cfg : (iec104_io_t){0};
    station.local_io = (iec104_local_io_config_t)IEC104_LOCAL_IO_DEFAULTS;
    station.config   = (iec104_config_t){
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
        CSLOG_WARN("IEC104 Istasyon: Yapilandirma yok, varsayilanlar kullaniliyor\r\n");
    } else {
        station.config = *iec104_config;
    }

    /* Eski motorla ayni: aralik disindaki t3 saklanan ayara varsayilan olarak yazilir. */
    if ((station.config.t3_max < IEC104_T3_MIN_SECONDS) || (station.config.t3_max > IEC104_T3_MAX_SECONDS)) {
        station.config.t3_max = IEC104_T3_DEFAULT_SECONDS;
    }

    /* Gecersiz kurulum varsayilanlarla degistirilmez, reddedilir. Web'den duzeltilen ayar soket kapanisinda
     * iec104_set_config() ile gelir. */
    apply_config();
    iec104_reset();
}

bool iec104_set_config(const iec104_config_t *new_config)
{
    if (station.has_session || (new_config == NULL) || !is_config_valid(new_config) ||
        (new_config->t3_max < IEC104_T3_MIN_SECONDS) || (new_config->t3_max > IEC104_T3_MAX_SECONDS))
    {
        return false;
    }

    station.config = *new_config;
    apply_config();

    return station.is_config_ready;
}

bool iec104_set_io_map(const iec104_local_io_config_t *settings)
{
    if (station.has_session || (settings == NULL)) {
        return false;
    }

    station.local_io = *settings;

    return true;
}

void iec104_data_received(const uint8_t *data, uint16_t length)
{
    if ((data == NULL) || (length == 0U))
    {
        CSLOG_WARN("IEC104 Istasyon: Gecersiz alim\r\n");

        return;
    }

    /* Kapanis istendikten sonra gelen baytlar soket kapanana kadar islenmez. */
    if (station.is_close_requested) {
        return;
    }

    if ((station.rx_buffer_len + length) > sizeof(station.rx_buffer))
    {
        close_connection(IEC104_CLOSE_RX_OVERFLOW);

        return;
    }

    (void)memcpy(&station.rx_buffer[station.rx_buffer_len], data, length);
    station.rx_buffer_len += length;
}

/* Eski SIQ bit alanini hattaki bayta cevirir; ayrilmis bitler 1-3 temizlenir. */
static uint8_t siq_to_byte(const siq_t *siq)
{
    uint8_t siq_byte = 0U;

    (void)memcpy(&siq_byte, siq, sizeof(siq_byte));

    return (uint8_t)(siq_byte & (SIQ_VALUE_BIT | SIQ_QUALITY_MASK));
}

/*
 * Batarya uyarisi (M_SP_NA_1, COT 3). Baglantida bir kez, sonra yalniz hattaki SIQ degisince gonderilir; son deger
 * TX kabul edince guncellenir, reddedilirse sonraki turda yeniden denenir. Eski motor: send_battery_warning().
 */
static void send_battery_warning(void)
{
    const uint32_t ioa = iec104_ioa_3byte_to_uint32(station.config.ioa_aku_uyarisi);

    if ((station.io.get_battery_warning == NULL) || (ioa == 0U)) {
        return;
    }

    /* Callback alani doldurmazsa SCADA'ya gecersiz (IV=1) gider. */
    siq_t siq = { .invalid = 1U };
    (void)station.io.get_battery_warning(&siq);

    const uint8_t siq_byte = siq_to_byte(&siq);
    if (station.has_battery_sent && (siq_byte == station.last_battery_siq)) {
        return;
    }

    const iec104_single_point_t point = {
        .ioa     = ioa,
        .value   = (siq_byte & SIQ_VALUE_BIT) != 0U,
        .quality = (uint8_t)(siq_byte & SIQ_QUALITY_MASK)
    };

    if (iec104_send_m_sp_na_1(IEC104_FRAME_COT_SPONTANEOUS, &point, 1U) == 1U)
    {
        station.has_battery_sent = true;
        station.last_battery_siq = siq_byte;
        CSLOG("IEC104 Istasyon: Batarya uyarisi gonderildi, SIQ=0x%02X\r\n", (unsigned int)siq_byte);
    }
}

void libiec104_poll(void)
{
    /* Adim 1: Gecersiz kurulumda gelen veri islenmez; kapanis nedeni eski listede olmadigi icin NONE kalir. */
    if (!station.is_config_ready && (station.rx_buffer_len != 0U))
    {
        station.rx_buffer_len = 0U;
        close_connection(IEC104_CLOSE_NONE);

        return;
    }

    /* Adim 2: Bu soketin ilk verisiyle oturum acilir. Protokol kapanisindan sonra soket reseti gelmeden yeniden
     * acilmaz. Oturum bos baglantida acilmadigi icin TCP yokken t3 islemez. */
    if (!station.has_session && !station.is_close_requested && (station.rx_buffer_len != 0U))
    {
        station.has_session = true;
        if (!iec104_open())
        {
            close_connection(IEC104_CLOSE_INVALID_FRAME);

            return;
        }
    }

    if (!station.has_session || station.is_close_requested) {
        return;
    }

    /* Adim 3: GSM'den gelen baytlar eski motordaki gibi burada, IEC 104 surecinde islenir. Yarim APDU kutuphanede
     * tutulur. */
    iec104_data_received_1(station.rx_buffer, station.rx_buffer_len);
    station.rx_buffer_len = 0U;

    /* Adim 4: Zamanlayicilar, bekleyen onaylar, baslatma sonu ve suren sorgu. */
    iec104_poll_1();

    /* Adim 5: Kendiliginden gonderimler. Kapi kapaliyken urun verisi okunmaz. */
    if (!station.is_close_requested && iec104_can_send_data()) {
        send_battery_warning();
    }
}

void iec104_tick(void)
{
    /* Yeni kutuphane sureleri iec104_get_uptime_ms() ile milisaniye olarak olcer; urun sureci degismesin diye
     * eski 1 s tick girisi korunur. */
}

void iec104_reset(void)
{
    station.rx_buffer_len      = 0U;
    station.has_session        = false;
    station.is_close_requested = false;
    station.close_reason       = IEC104_CLOSE_NONE;
    station.has_battery_sent   = false;
    station.last_battery_siq   = 0U;
    iec104_close();
}

iec104_close_reason_t iec104_get_close_reason(void)
{
    return station.close_reason;
}

bool iec104_is_link_active(void)
{
    return station.has_session && !station.is_close_requested && iec104_is_link_active_1();
}

uint16_t iec104_get_t3_timeout(void)
{
    return station.config.t3_max;
}

uint16_t iec104_get_listen_port(void)
{
    return station.config.scada_port;
}

/* ---- iec104_port.h gerceklemesi ---- */

/* Kutuphane olaylari eski io.on_event olaylarina cevrilir. */
void iec104_handle_event(iec104_port_event_t event)
{
    switch (event)
    {
        case IEC104_PORT_EVENT_LINK_STARTED:
            notify_event(IEC104_EVT_LINK_ACTIVATED);
        break;

        case IEC104_PORT_EVENT_RESET_CONFIRMED:
            CSLOG("IEC104 Istasyon: Reset onayi gonderildi, yeniden baslatma isteniyor\r\n");
            notify_event(IEC104_EVT_REBOOT_REQUESTED);
        break;

        case IEC104_PORT_EVENT_CLOSED:
            close_connection(map_close_reason(iec104_get_close_reason_1()));
        break;

        default:
            /* Bilinmeyen olay yok sayilir. */
        break;
    }
}

bool iec104_send_frame(void *tx_context, const uint8_t *frame, size_t frame_len)
{
    (void)tx_context;

    /* Eski io.send sozlesmesi: 0 basari, -1 ret. APDU en fazla 255 bayt oldugu icin uint16_t'ye sigar. */
    if ((station.io.send == NULL) || (frame == NULL) || (frame_len == 0U) || (frame_len > IEC104_APDU_MAX_LEN)) {
        return false;
    }

    return station.io.send(frame, (uint16_t)frame_len) == 0;
}

uint32_t iec104_get_uptime_ms(void)
{
    return bsp_get_tick();
}

static bool ioa_in_range(uint32_t ioa, uint32_t first, uint32_t length)
{
    return (ioa >= first) && ((ioa - first) < length);
}

/*
 * IOA batarya, modem reset, kullanilan hatlarin nokta IOA'lari veya ariza bloklarinda kullaniliyor mu. 0 degerli
 * alanlar kullanilmiyor sayilir. Ariza kayitlari tabandan baslayan ardisik bir blok kapladigi icin yalniz onlarda
 * aralik denetlenir; diger alanlar tek IOA'dir.
 */
static bool is_ioa_used(uint32_t ioa)
{
    if ((ioa == iec104_ioa_3byte_to_uint32(station.config.ioa_aku_uyarisi)) ||
        (ioa == iec104_ioa_3byte_to_uint32(station.config.ioa_modem_reset)))
    {
        return true;
    }

    const uint32_t temporary_len = TEMPORARY_FAULT_COUNT * TEMPORARY_FAULT_FIELDS_PER_RECORD * (uint32_t)PHASE_MAX;
    const uint32_t permanent_len = PERMANENT_FAULT_COUNT * PERMANENT_FAULT_FIELDS_PER_RECORD * (uint32_t)PHASE_MAX;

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
                if (ioa == iec104_ioa_3byte_to_uint32(points[field][phase])) {
                    return true;
                }
            }
        }

        /* Eski getter gibi her hattin blogu taban + hat * blok boyundan baslar; web dogrulamasi da ayni kuraldir. */
        const uint32_t temporary = iec104_ioa_3byte_to_uint32(line->iec104.temporary_fault);
        const uint32_t permanent = iec104_ioa_3byte_to_uint32(line->iec104.permanent_fault);

        if (((temporary != 0U) && ioa_in_range(ioa, temporary + (line_index * temporary_len), temporary_len)) ||
            ((permanent != 0U) && ioa_in_range(ioa, permanent + (line_index * permanent_len), permanent_len)))
        {
            return true;
        }
    }

    return false;
}

/*
 * Role veya DIN IOA'larindan biri baska bir alanda da kullaniliyorsa iki role de reddedilir ve DIN gonderilmez
 * (eski configured_ioa_overlaps()). Web kaydi butun IOA'lari birlikte dogrular, ancak hat IOA'lari kayitta hemen,
 * role/DIN/batarya IOA'lari soket kapaninca devreye girer; acik baglantida gecici cakisma olabilecegi icin
 * denetim calisma aninda yapilir.
 */
static bool is_relay_or_din_ioa_used(void)
{
    for (size_t relay = 0U; relay < IEC104_RELAY_COUNT; relay++)
    {
        const uint32_t ioa = station.local_io.relay[relay];
        if ((ioa != 0U) && is_ioa_used(ioa)) {
            return true;
        }
    }

    for (size_t din = 0U; din < IEC104_DIN_COUNT; din++)
    {
        const uint32_t ioa = station.local_io.din[din];
        if ((ioa != 0U) && is_ioa_used(ioa)) {
            return true;
        }
    }

    return false;
}

bool iec104_is_c_sc_na_1_supported(uint32_t ioa)
{
    /* IOA 0 "kullanilmiyor" demektir; IOA'si 0 birakilmis role IOA=0 komutuyla surulmez. */
    bool is_relay = (ioa != 0U) && ((ioa == station.local_io.relay[0]) || (ioa == station.local_io.relay[1]));

    if (!is_relay || (station.io.set_relay == NULL)) {
        return false;
    }

    if (is_relay_or_din_ioa_used())
    {
        CSLOG_ERR("IEC104 Istasyon: Role/DIN IOA araligi yapilandirilmis noktalarla cakisiyor, IOA=%lu\r\n",
                  (unsigned long)ioa);

        return false;
    }

    return true;
}

bool iec104_execute_c_sc_na_1(uint32_t ioa, bool value)
{
    /* iec104_is_c_sc_na_1_supported() IOA'nin iki roleden biri oldugunu dogruladi. */
    uint8_t channel = 1U;

    if (ioa == station.local_io.relay[0]) {
        channel = 0U;
    }

    return (station.io.set_relay != NULL) && station.io.set_relay(channel, value);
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

iec104_interrogation_data_status_t iec104_build_interrogation_asdu(const iec104_interrogation_request_t *request,
                                                                   uint8_t *asdu, size_t asdu_size,
                                                                   size_t *asdu_len)
{
    (void)request;
    (void)asdu;
    (void)asdu_size;
    (void)asdu_len;

    return IEC104_INTERROGATION_DATA_END;
}

/*** end of file ***/
