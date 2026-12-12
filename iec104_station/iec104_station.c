/*
 * iec104_station.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kontrollu istasyonun (RTU) IEC 104 uygulamasi: urun surecine iec104_station.h arayuzunu verir ve kutuphane
 * portlarini urun servisleriyle (RF, guc karti, role, dijital giris, RTC, tick, IOA haritasi) gercekler. Urun
 * verisi servislerden dogrudan okunur. Protokol akisi kutuphanededir (iec104.c).
 *
 * Akis haritasi (urun sureci bu uc girisi cagirir):
 *
 *   iec104_station_receive()   GSM baytlari rx_buffer'a eklenir; islenmez.
 *   iec104_station_tick()            1 s: periyodik yayin araligini sayar.
 *   iec104_station_poll()         Her turda:
 *     1. iec104_open()                  Soketin ilk verisinde oturum acilir.
 *     2. iec104_receive()       Baytlar kutuphaneye verilir: komut, yanit, sorgu.
 *     3. iec104_poll()                Zamanlayicilar, M_EI, suren sorgu.
 *     4. poll_tracked_record()          Onay beklenen kalici kayit: kalan ASDU, sonra on_done.
 *     5. send_battery_warning()         Kapi aciksa: batarya uyarisi degistiyse gonderilir.
 *     6. send_periodic_update()         Kapi aciksa: aralik dolduysa akim, enerji, yuk, RF.
 *
 *   iec104_station_send_event_record()  Replay sureci kalici bir kaydi (ariza, alarm, alarm onayi, DIN) verir:
 *     build_record_objects()            Kaydin nesneleri kurulur; gecersiz kayit atlanir.
 *     iec104_send_m_me_tf_1(), _m_sp_tb_1()   ASDU'lar gonderilir.
 *     iec104_track_ack()                Son cercevenin SCADA onayi izlenir; on_done poll_tracked_record()'dan gelir.
 *
 * Kutuphanenin istasyon modulunu cagirdigi yerler (iec104_port.h):
 *
 *   iec104_send_frame()                 Hazir APDU GSM'e yazilir.
 *   iec104_handle_event()               Aktarim basladi, reset onaylandi, oturum kapandi.
 *   iec104_is_type_supported()          Urunun destekledigi komut tipleri (tek switch).
 *   iec104_is_c_sc_na_1_supported()     Komut IOA'si bir roleye ait mi?
 *   iec104_is_c_rp_na_1_supported()     Reset istegi bu IOA ile kabul edilir mi?
 *   iec104_execute_c_sc_na_1()          Role surulur: relay_set().
 *   iec104_get_clock(), _set_clock()    RTC.
 *   iec104_get_interrogation_data()     Sorgunun siradaki veri kumesi. QOI 20, 21, 22: fill_currents(),
 *                                       fill_states(), fill_din_states(), read_battery_point(). QOI 23, 24:
 *                                       get_fault_data() ariza gunlugunden okur.
 */

#define CSLOG_MODULE LOG_MOD_IEC104

#include "iec104_station.h"

#include "iec104.h"
#include "iec104_frame.h"
#include "iec104_port.h"
#include "breaker.h"
#include "cp56time2a.h"
#include "iec104_config.h"
#include "iec104_util.h"
#include "console_logger_config.h"

#include "bsp.h"
#include "digital_input.h"
#include "power_board_scp.h"
#include "relay.h"
#include "rf.h"
#include "rtc.h"

#include <string.h>

/* Eski motorla ayni TCP giris tamponu boyutu; tasarsa baglanti RX_OVERFLOW ile kapanir. */
#define RX_BUFFER_SIZE       1280U

/* Batarya uyarisi SIQ'su: bit 0 deger (SPI), bitler 4-7 kalite (BL, SB, NT, IV). Bitler 1-3 ayrilmistir. */
#define SIQ_VALUE_BIT        0x01U

/* RF canli verisindeki durum bitleri (rf_scp_live_t.flags). */
#define RF_FLAG_ENERGY       UINT8_C(0x01)
#define RF_FLAG_LOAD         UINT8_C(0x02)

/* Batarya uyarisini olusturan guc karti alarm bitleri. Modbus 50000 ile ayni kume; diger guc alarmlari haric. */
#define BATTERY_ALARM_MASK   ((UINT32_C(1) << 0U) | (UINT32_C(1) << 2U) | (UINT32_C(1) << 3U) |  \
                              (UINT32_C(1) << 4U) | (UINT32_C(1) << 5U) | (UINT32_C(1) << 7U) |  \
                              (UINT32_C(1) << 8U) | (UINT32_C(1) << 18U) | (UINT32_C(1) << 20U))

#define MS_PER_SECOND        1000U

/* Genel adres (65535) istasyon adresi olamaz; 0 kullanilmaz. */
#define BROADCAST_ADDRESS    UINT16_C(0xFFFF)

/* Eski motorun yapilandirma verilmediginde kullandigi zamanlayici ve pencere degerleri. */
#define DEFAULT_T1_SECONDS   45U
#define DEFAULT_T2_SECONDS   30U
#define DEFAULT_K            64U
#define DEFAULT_W            32U

/* Sorgu veri kumeleri, gonderim sirasiyla. */
typedef enum
{
    DATA_SET_CURRENT = 0,   /* Anlik akim; kullanilan her hat icin uc faz. */
    DATA_SET_ENERGY,        /* Enerji var/yok. */
    DATA_SET_LOAD,          /* Yuk akimi var/yok. */
    DATA_SET_RF,            /* RF haberlesme var/yok. */
    DATA_SET_TRIP_FAILED,   /* Acma basarisiz alarmi. */
    DATA_SET_BATTERY,       /* Batarya uyarisi, tek nokta. */
    DATA_SET_DIN,           /* Dijital girisler. */
    DATA_SET_COUNT
} data_set_t;

/* Bir veri kumesindeki en fazla nesne: butun hatlarin uc fazi. */
#define DATA_SET_MAX_OBJECTS    ((size_t)MAX_POWER_LINE_COUNT * (size_t)PHASE_MAX)

_Static_assert(DATA_SET_MAX_OBJECTS >= IEC104_DIN_COUNT, "DIN noktalari veri kumesi tamponuna sigmali");

/* Ariza sorgusunda bir kaydin alanlari; eski motorun gonderim sirasi. */
typedef enum
{
    FAULT_FIELD_CURRENT = 0,    /* Ariza akimi, M_ME_TF_1. */
    FAULT_FIELD_DURATION,       /* Ariza suresi, M_ME_TF_1. */
    FAULT_FIELD_LOAD,           /* Yuk akimi var/yok, M_SP_TB_1. */
    FAULT_FIELD_ENERGY,         /* Enerji var/yok, M_SP_TB_1. */
    FAULT_FIELD_COUNT
} fault_field_t;

/* Ariza sorgusunun veri kumesi sayisi: her hattin her fazi icin dort alan. */
#define FAULT_DATA_SET_COUNT    ((size_t)MAX_POWER_LINE_COUNT * (size_t)PHASE_MAX * (size_t)FAULT_FIELD_COUNT)

_Static_assert(DATA_SET_MAX_OBJECTS >= TEMPORARY_FAULT_COUNT, "Gecici ariza kayitlari veri kumesi tamponuna sigmali");
_Static_assert(DATA_SET_MAX_OBJECTS >= PERMANENT_FAULT_COUNT, "Kalici ariza kayitlari veri kumesi tamponuna sigmali");

_Static_assert(FAULT_DATA_SET_COUNT <= IEC104_MAX_DATA_SET_COUNT, "Ariza sorgusu kumeleri kutuphane sinirina sigmali");

/* iec104_publish() ile yurutulen yayinlar; veri kumelerini iec104_get_publish_data() verir. */
typedef enum
{
    PUBLISH_PERIODIC = 0,   /* Periyodik yayin: akim, enerji, yuk akimi, RF haberlesme. */
    PUBLISH_RF_STATES       /* Replay sonu: RF haberlesme ve acma basarisiz. */
} publish_id_t;

/* Bir ariza kaydinin tasidigi nesneler: akim ve sure (M_ME_TF_1), enerji ve yuk akimi (M_SP_TB_1). */
#define RECORD_OBJECT_COUNT     2U

/* Bir kalici kaydin hatta nasil karsilanacagi. */
typedef enum
{
    RECORD_SEND = 0,    /* Nesneler kuruldu; gonderilecek. */
    RECORD_SKIP,        /* Kayit yapisal olarak gecersiz; gonderilmeden tamamlanmis sayilir. */
    RECORD_WAIT         /* Simdi gonderilemez (IOA tanimsiz veya cakisiyor); replay yeniden dener. */
} record_action_t;

/* Kalici kayittan kurulan nesneler. Ariza kaydi iki olcum ve iki nokta, diger kayitlar tek nokta tasir. */
typedef struct
{
    iec104_m_me_tf_1_t  values[RECORD_OBJECT_COUNT];
    size_t              value_count;
    iec104_m_sp_tb_1_t  points[RECORD_OBJECT_COUNT];
    size_t              point_count;
} record_objects_t;

/* SCADA onayi beklenen kalici kayit. Ayni anda tek kayit izlenir (eski motorla ayni). */
typedef struct
{
    bool                    is_pending;     /* on_done henuz cagrilmadi. */
    uint16_t                record_id;
    iec104_station_record_done_handler_t   on_done;
    iec104_m_sp_tb_1_t      rest_points[RECORD_OBJECT_COUNT]; /* Ilk ASDU gitti; pencereye sigmayan noktalar. */
    size_t                  rest_point_count;
} tracked_record_t;

/* Sorgu portunun kutuphaneye verdigi dizi. Ayni anda tek kume kullanildigi icin tipler ayni bellegi paylasir. */
typedef union
{
    iec104_m_me_nc_1_t  m_me_nc_1[DATA_SET_MAX_OBJECTS];
    iec104_m_me_tf_1_t  m_me_tf_1[DATA_SET_MAX_OBJECTS];
    iec104_m_sp_na_1_t  m_sp_na_1[DATA_SET_MAX_OBJECTS];
    iec104_m_sp_tb_1_t  m_sp_tb_1[DATA_SET_MAX_OBJECTS];
} data_objects_t;

/*
 * Istasyon arayuzu baglam parametresi tasimadigi icin modulun durumu dosya kapsamli tek nesnededir. Yalniz
 * kooperatif surec baglamindan (GSM verisi ve IEC 104 sureci) erisilir; ISR erisimi yoktur.
 */
typedef struct
{
    int                       (*send)(const uint8_t *data, uint16_t length);   /* 0 basari. */
    void                      (*on_event)(iec104_station_event_t evt);
    iec104_config_t             config;
    iec104_local_io_config_t    local_io;
    uint8_t                     rx_buffer[RX_BUFFER_SIZE];
    size_t                      rx_buffer_len;
    bool                        is_config_ready;    /* Saklanan ayar gecerli; degilse baglanti kabul edilmez. */
    bool                        has_session;        /* Bu soket icin oturum acildi; soket reseti temizler. */
    bool                        is_close_requested; /* REQUEST_SOCKET_CLOSE bu baglantida bildirildi. */
    iec104_station_close_reason_t       close_reason;       /* Ilk kapanis nedeni; soket reseti temizler. */
    bool                        has_battery_sent;   /* Bu baglantida batarya uyarisi TX'e kabul edildi. */
    uint8_t                     last_battery_siq;   /* Son kabul edilen batarya SIQ'su (hattaki bayt). */
    data_objects_t              data_objects;       /* Son okunan veri kumesi (sorgu, periyodik, kendiliginden). */
    bool                        is_transfer_started; /* Bu baglantida ilk STARTDT alindi; soket reseti temizler. */
    uint32_t                    periodic_elapsed_s; /* Son periyodik yayindan beri gecen saniye; aralikta durur. */
    iec104_publish_t            periodic;           /* Suren periyodik yayinin kaldigi yer; kutuphane yonetir. */
    iec104_publish_t            rf_states;          /* Suren RF durumu yayininin kaldigi yer; kutuphane yonetir. */
    tracked_record_t            tracked_record;     /* SCADA onayi beklenen kalici kayit. */
} station_t;

static station_t station;

static void notify_event(iec104_station_event_t event)
{
    if (station.on_event != NULL) {
        station.on_event(event);
    }
}

/* Anlamlar karsilikli, sayisal degerler farkli; dogrudan cast yanlis elog nedeni uretir. */
static iec104_station_close_reason_t map_close_reason(iec104_session_close_reason_t reason)
{
    iec104_station_close_reason_t close_reason = IEC104_STATION_CLOSE_NONE;

    switch (reason)
    {
        case IEC104_SESSION_CLOSE_ACK_TIMEOUT:
            close_reason = IEC104_STATION_CLOSE_ACK_TIMEOUT;
        break;

        case IEC104_SESSION_CLOSE_TESTFR_TIMEOUT:
            close_reason = IEC104_STATION_CLOSE_TESTFR_TIMEOUT;
        break;

        case IEC104_SESSION_CLOSE_REPLY_TIMEOUT:
            close_reason = IEC104_STATION_CLOSE_REPLY_TIMEOUT;
        break;

        case IEC104_SESSION_CLOSE_INVALID_ACK:
            close_reason = IEC104_STATION_CLOSE_INVALID_ACK;
        break;

        case IEC104_SESSION_CLOSE_SEQUENCE_ERROR:
            close_reason = IEC104_STATION_CLOSE_SEQUENCE_ERROR;
        break;

        case IEC104_SESSION_CLOSE_INVALID_FRAME:
            close_reason = IEC104_STATION_CLOSE_INVALID_FRAME;
        break;

        case IEC104_SESSION_CLOSE_NOT_STARTED:
            close_reason = IEC104_STATION_CLOSE_NOT_STARTED;
        break;

        case IEC104_SESSION_CLOSE_REPLY_OVERLOAD:
            close_reason = IEC104_STATION_CLOSE_REPLY_OVERLOAD;
        break;

        case IEC104_SESSION_CLOSE_INIT_TIMEOUT:
            close_reason = IEC104_STATION_CLOSE_INIT_TIMEOUT;
        break;

        default:
            /* NONE: oturum kapanmadi. */
        break;
    }

    return close_reason;
}

/* Ilk kapanis nedeni soket kapanana kadar korunur; sonraki hatalar onu ezmez. Kapatma istegi bir kez gider. */
static void close_connection(iec104_station_close_reason_t reason)
{
    if (station.close_reason == IEC104_STATION_CLOSE_NONE) {
        station.close_reason = reason;
    }

    if (!station.is_close_requested)
    {
        station.is_close_requested = true;
        CSLOG_WARN("IEC104 Istasyon: Baglanti kapatiliyor, neden=%u\r\n", (unsigned int)station.close_reason);
        notify_event(IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE);
    }
}

/* Ayardaki select suresi saniyedir; 0 ise IEC104_STATION_SBO_SELECT_TIMEOUT_S kullanilir. */
static uint32_t select_timeout_to_ms(uint16_t select_timeout_s)
{
    const uint32_t timeout_s = (select_timeout_s != 0U) ? select_timeout_s
                                                        : (uint32_t)IEC104_STATION_SBO_SELECT_TIMEOUT_S;

    return timeout_s * MS_PER_SECOND;
}

/* Kalici ayarlari kutuphane ayarlarina cevirir: sureler saniyeden milisaniyeye. */
static iec104_protocol_config_t make_library_config(const iec104_config_t *config)
{
    return (iec104_protocol_config_t){
        .common_address     = config->common_address,
        .originator_address = config->originator_address,
        .k                  = config->k_max,
        .w                  = config->w_max,
        .t1_ms              = (uint32_t)config->t1_max * MS_PER_SECOND,
        .t2_ms              = (uint32_t)config->t2_max * MS_PER_SECOND,
        .t3_ms              = (uint32_t)config->t3_max * MS_PER_SECOND,
        .is_sbo_active      = (config->is_sbo_active != 0U),
        .select_timeout_ms  = select_timeout_to_ms(config->sbo_execute_timeout)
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
    const iec104_protocol_config_t library_config = make_library_config(&station.config);

    station.is_config_ready = is_config_valid(&station.config) && iec104_init(&library_config);
    if (!station.is_config_ready)
    {
        CSLOG_ERR("IEC104 Istasyon: Zamanlayici, pencere veya CA gecersiz (CA=%u); baglanti kabul edilmeyecek\r\n",
                  (unsigned int)station.config.common_address);
    }
}

void iec104_station_init(const iec104_station_io_t *io, const iec104_config_t *config)
{
    station.send     = (io != NULL) ? io->send : NULL;
    station.on_event = (io != NULL) ? io->on_event : NULL;
    /* Role ve DIN haritasi bos baslar (IOA 0: tanimsiz). Adresleri uygulama iec104_station_set_io_map() ile verir;
     * gecerli harita verilene kadar role komutu kabul edilmez ve DIN noktasi gonderilmez. */
    station.local_io = (iec104_local_io_config_t){0};
    station.config   = (iec104_config_t){
        .t1_max              = DEFAULT_T1_SECONDS,
        .t2_max              = DEFAULT_T2_SECONDS,
        .t3_max              = IEC104_T3_DEFAULT_SECONDS,
        .k_max               = DEFAULT_K,
        .w_max               = DEFAULT_W,
        .sbo_execute_timeout = IEC104_STATION_SBO_SELECT_TIMEOUT_S,
        .originator_address  = 1U,
        .common_address      = 1U
    };

    /* Eski motorla ayni: verilen ayar oldugu gibi saklanir; port, SBO ve adresler korunur. */
    if (config == NULL) {
        CSLOG_WARN("IEC104 Istasyon: Yapilandirma yok, varsayilanlar kullaniliyor\r\n");
    } else {
        station.config = *config;
    }

    /* Eski motorla ayni: aralik disindaki t3 saklanan ayara varsayilan olarak yazilir. */
    if ((station.config.t3_max < IEC104_T3_MIN_SECONDS) || (station.config.t3_max > IEC104_T3_MAX_SECONDS)) {
        station.config.t3_max = IEC104_T3_DEFAULT_SECONDS;
    }

    /* Gecersiz kurulum varsayilanlarla degistirilmez, reddedilir. Web'den duzeltilen ayar soket kapanisinda
     * iec104_station_set_config() ile gelir. */
    apply_config();
    iec104_station_reset();
}

bool iec104_station_set_config(const iec104_config_t *config)
{
    if (station.has_session || (config == NULL) || !is_config_valid(config) ||
        (config->t3_max < IEC104_T3_MIN_SECONDS) || (config->t3_max > IEC104_T3_MAX_SECONDS))
    {
        return false;
    }

    station.config             = *config;
    station.periodic_elapsed_s = 0U;
    station.periodic           = (iec104_publish_t){0};
    apply_config();

    return station.is_config_ready;
}

bool iec104_station_set_sbo(bool is_sbo_active, uint16_t select_timeout_s)
{
    if (!iec104_set_sbo(is_sbo_active, select_timeout_to_ms(select_timeout_s))) {
        return false;
    }

    station.config.is_sbo_active       = is_sbo_active ? 1U : 0U;
    station.config.sbo_execute_timeout = select_timeout_s;

    return true;
}

bool iec104_station_set_io_map(const iec104_local_io_config_t *settings)
{
    if (station.has_session || (settings == NULL)) {
        return false;
    }

    /* IOA hatta 3 bayttir. Daha buyuk adres kodlanamaz: nesne atlanir ve kalici DIN kaydi SCADA'ya gitmeden
     * tamamlanmis sayilirdi. Bir alan gecersizse haritanin tamami reddedilir, onceki harita korunur. */
    for (size_t relay = 0U; relay < IEC104_RELAY_COUNT; relay++)
    {
        if (settings->relay[relay] > IEC104_IOA_MAX) {
            return false;
        }
    }

    for (size_t din = 0U; din < IEC104_DIN_COUNT; din++)
    {
        if (settings->din[din] > IEC104_IOA_MAX) {
            return false;
        }
    }

    station.local_io = *settings;

    return true;
}

void iec104_station_receive(const uint8_t *data, uint16_t length)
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
        close_connection(IEC104_STATION_CLOSE_RX_OVERFLOW);

        return;
    }

    (void)memcpy(&station.rx_buffer[station.rx_buffer_len], data, length);
    station.rx_buffer_len += length;
}

/*
 * Batarya uyarisi noktasini guc karti ozetinden okur. IOA tanimli degilse false doner. Ozet yoksa veya alarm alani
 * gecerli degilse nokta SCADA'ya gecersiz (IV=1) gider.
 */
static bool read_battery_point(iec104_m_sp_na_1_t *point)
{
    const uint32_t ioa = iec104_ioa_3byte_to_uint32(station.config.ioa_aku_uyarisi);

    if (ioa == 0U) {
        return false;
    }

    power_board_snapshot_t power = {0};

    *point = (iec104_m_sp_na_1_t){ .ioa = ioa, .quality = IEC104_QDS_INVALID };

    if (power_board_get_snapshot(bsp_get_tick(), &power) && power.has_summary &&
        ((power.valid_fields & POWER_VALID_ALARMS) != 0U))
    {
        point->value   = (power.active_alarms & BATTERY_ALARM_MASK) != 0U;
        point->quality = 0U;
    }

    return true;
}

/*
 * Batarya uyarisi (M_SP_NA_1, COT 3). Baglantida bir kez, sonra yalniz hattaki SIQ degisince gonderilir; son deger
 * TX kabul edince guncellenir, reddedilirse sonraki turda yeniden denenir.
 */
static void send_battery_warning(void)
{
    iec104_m_sp_na_1_t point = {0};

    if (!read_battery_point(&point)) {
        return;
    }

    const uint8_t siq_byte = (uint8_t)(point.quality | (point.value ? SIQ_VALUE_BIT : 0U));
    if (station.has_battery_sent && (siq_byte == station.last_battery_siq)) {
        return;
    }

    /* Kodlanamayan nokta (INVALID) yeniden denenmez: gonderilmis gibi isaretlenir, yoksa her turda loglanirdi. */
    if (iec104_send_m_sp_na_1(IEC104_FRAME_COT_SPONTANEOUS, &point, 1U).status != IEC104_SEND_BUSY)
    {
        station.has_battery_sent = true;
        station.last_battery_siq = siq_byte;
        CSLOG("IEC104 Istasyon: Batarya uyarisi gonderildi, SIQ=0x%02X\r\n", (unsigned int)siq_byte);
    }
}

/* ---- Urun verisi: IOA cakisma denetimi ve veri kumeleri ---- */

static bool ioa_in_range(uint32_t ioa, uint32_t first, uint32_t length)
{
    return (ioa >= first) && ((ioa - first) < length);
}

/*
 * IOA batarya, modem reset, hatlarin nokta IOA'lari veya ariza bloklarinda kullaniliyor mu. is_active_lines_only
 * true ise yalniz kullanimdaki hatlara bakilir. 0 degerli
 * alanlar kullanilmiyor sayilir. Ariza kayitlari tabandan baslayan ardisik bir blok kapladigi icin yalniz onlarda
 * aralik denetlenir; diger alanlar tek IOA'dir.
 */
static bool is_ioa_used(uint32_t ioa, bool is_active_lines_only)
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
        if ((line == NULL) || (is_active_lines_only && (line->iec104.in_use == 0U))) {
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
 * Web kaydi butun IOA'lari birlikte dogrular, ancak hat IOA'lari kayitta hemen,
 * role/DIN/batarya IOA'lari soket kapaninca devreye girer; acik baglantida gecici cakisma olabilecegi icin
 * denetim calisma aninda yapilir.
 */
static bool is_relay_or_din_ioa_used(void)
{
    for (size_t relay = 0U; relay < IEC104_RELAY_COUNT; relay++)
    {
        const uint32_t ioa = station.local_io.relay[relay];
        if ((ioa != 0U) && is_ioa_used(ioa, true)) {
            return true;
        }
    }

    for (size_t din = 0U; din < IEC104_DIN_COUNT; din++)
    {
        const uint32_t ioa = station.local_io.din[din];
        if ((ioa != 0U) && is_ioa_used(ioa, true)) {
            return true;
        }
    }

    return false;
}

/*
 * Eski zaman etiketini kutuphane tipine cevirir. Alanlari bozuk etiket kodlanamaz ve nesne atlanirdi; nesne
 * kaybolmasin diye boyle etiket kaynagi gecersiz (IV=1) olarak gonderilir.
 */
static iec104_cp56time2a_t convert_timestamp(const cp56time2a_t *timestamp)
{
    uint8_t bytes[IEC104_CP56TIME2A_LEN];

    (void)memcpy(bytes, timestamp, sizeof(bytes));

    iec104_cp56time2a_t time = iec104_frame_parse_cp56time2a(bytes);

    if (time.status != IEC104_CP56TIME2A_VALID) {
        time = (iec104_cp56time2a_t){ .status = IEC104_CP56TIME2A_SOURCE_INVALID };
    }

    return time;
}

/*
 * NOTE: Paketleme eski motordan farklidir (kullanici karari 2026-12-12, gecici). Eski motor her hat icin uc
 * nesnelik ayri ASDU gonderirdi; burada bir aile (akim, enerji, yuk akimi, RF, acma basarisiz) kullanilan butun
 * hatlari tek veri kumesinde tasir ve kutuphane ASDU sinirina gore boler. IOA'lar, degerler ve COT aynidir; yalniz
 * cerceve sayisi ve sinirlari degisir. Gercek GSM/SCADA testlerinde sorun cikarsa eski duzene donulecektir:
 * fill_currents() ve fill_states() hat basina cagrilacak sekilde degistirilir. Sorgu, periyodik yayin ve
 * iec104_station_send_rf_communication_states() bu iki islevi kullanir.
 */

/*
 * Kullanilan hatlarin anlik akimlarini RF servisinden okur ve veri kumesi tamponuna yazar; nesne sayisini dondurur.
 * Canli veri yoksa deger 0, kalite ve zaman gecersizdir (IV=1). Zaman, RTU'nun veriyi aldigi andir.
 */
static size_t fill_currents(bool is_timed)
{
    const uint32_t now_ms = bsp_get_tick();
    size_t         count  = 0U;

    for (uint32_t line_index = 0U; line_index < MAX_POWER_LINE_COUNT; line_index++)
    {
        const power_line_t *line = breaker_get_power_line_by_idx(line_index);
        if ((line == NULL) || (line->iec104.in_use == 0U)) {
            continue;
        }

        for (uint8_t phase = 0U; phase < (uint8_t)PHASE_MAX; phase++)
        {
            rf_phase_data_t    data  = {0};
            iec104_m_me_tf_1_t point = {
                .ioa       = iec104_ioa_3byte_to_uint32(line->iec104.anlik_akim[phase]),
                .quality   = IEC104_QDS_INVALID,
                .timestamp = { .status = IEC104_CP56TIME2A_SOURCE_INVALID }
            };

            if (rf_get_phase_data(line_index, (phase_id_t)phase, now_ms, &data) && data.has_live)
            {
                /* Olcum gecersizse deger 0 gider; cevrim disi sensorun degeri ayrica guncel degildir (NT). */
                point.value     = data.current_valid ? data.live.current_amps : 0.0f;
                point.timestamp = convert_timestamp(&data.received_time);
                point.quality   = 0U;

                if (!data.current_valid || !data.is_online) {
                    point.quality |= IEC104_QDS_INVALID;
                }

                if (!data.is_online) {
                    point.quality |= IEC104_QDS_NOT_TOPICAL;
                }
            }

            if (is_timed)
            {
                station.data_objects.m_me_tf_1[count] = point;
            }
            else
            {
                station.data_objects.m_me_nc_1[count] = (iec104_m_me_nc_1_t){
                    .ioa = point.ioa, .value = point.value, .quality = point.quality
                };
            }

            count++;
        }
    }

    return count;
}

/* Hattin, durum ailesine ait uc fazlik IOA dizisi. */
static const ioa_3byte_t *get_state_ioas(const power_line_t *line, data_set_t data_set)
{
    const ioa_3byte_t *ioas = NULL;

    switch (data_set)
    {
        case DATA_SET_ENERGY:
            ioas = line->iec104.enerji_varyok;
        break;

        case DATA_SET_LOAD:
            ioas = line->iec104.yuk_akimi_varyok;
        break;

        case DATA_SET_RF:
            ioas = line->iec104.rf_haberlesme_varyok;
        break;

        default:
            ioas = line->iec104.trip_failed;
        break;
    }

    return ioas;
}

/*
 * Bir fazin durum noktasini RF servisinden okur: deger, kalite ve zaman. IOA'yi cagiran yazar. Veri yoksa nokta
 * gecersizdir (IV=1). Ailelerin kalite kurallari farklidir ve eski urunle aynidir:
 *   Enerji, yuk akimi: canli veri bayragi; sayac duraksadiysa (uptime_stalled) IV, cevrim disiysa IV ve NT.
 *   RF haberlesme:     deger cevrim ici bilgisidir; cevrim disiysa yalniz NT (IV degil).
 *   Acma basarisiz:    canli veri gerekmez; canli veri yoksa zaman RTU saatidir ve kalite o saatin gecerliligidir.
 */
static iec104_m_sp_tb_1_t read_state(data_set_t data_set, uint32_t line_index, uint8_t phase, uint32_t now_ms)
{
    rf_phase_data_t    data  = {0};
    iec104_m_sp_tb_1_t point = {
        .quality   = IEC104_QDS_INVALID,
        .timestamp = { .status = IEC104_CP56TIME2A_SOURCE_INVALID }
    };
    const bool has_data = rf_get_phase_data(line_index, (phase_id_t)phase, now_ms, &data);

    if (data_set == DATA_SET_TRIP_FAILED)
    {
        if (has_data)
        {
            const cp56time2a_t time = data.has_live ? data.received_time : cp56time2a_now();

            point.value     = data.trip_failed;
            point.quality   = (time.iv_bit != 0U) ? IEC104_QDS_INVALID : 0U;
            point.timestamp = convert_timestamp(&time);
        }
    }
    else if (has_data && data.has_live)
    {
        point.timestamp = convert_timestamp(&data.received_time);
        point.quality   = 0U;

        if (data_set == DATA_SET_RF)
        {
            point.value = data.is_online;
        }
        else
        {
            const uint8_t flag = (data_set == DATA_SET_ENERGY) ? RF_FLAG_ENERGY : RF_FLAG_LOAD;

            point.value = (data.live.flags & flag) != 0U;

            if (data.uptime_stalled || !data.is_online) {
                point.quality |= IEC104_QDS_INVALID;
            }
        }

        if (!data.is_online) {
            point.quality |= IEC104_QDS_NOT_TOPICAL;
        }
    }
    else
    {
        /* Canli veri yok: nokta gecersiz kalir. */
    }

    return point;
}

/* Kullanilan hatlarin bir durum ailesini (enerji, yuk akimi, RF, acma basarisiz) veri kumesi tamponuna yazar. */
static size_t fill_states(data_set_t data_set, bool is_timed)
{
    const uint32_t now_ms = bsp_get_tick();
    size_t         count  = 0U;

    for (uint32_t line_index = 0U; line_index < MAX_POWER_LINE_COUNT; line_index++)
    {
        const power_line_t *line = breaker_get_power_line_by_idx(line_index);
        if ((line == NULL) || (line->iec104.in_use == 0U)) {
            continue;
        }

        const ioa_3byte_t *ioas = get_state_ioas(line, data_set);

        for (uint8_t phase = 0U; phase < (uint8_t)PHASE_MAX; phase++)
        {
            iec104_m_sp_tb_1_t point = read_state(data_set, line_index, phase, now_ms);

            point.ioa = iec104_ioa_3byte_to_uint32(ioas[phase]);

            if (is_timed)
            {
                station.data_objects.m_sp_tb_1[count] = point;
            }
            else
            {
                station.data_objects.m_sp_na_1[count] = (iec104_m_sp_na_1_t){
                    .ioa = point.ioa, .value = point.value, .quality = point.quality
                };
            }

            count++;
        }
    }

    return count;
}

/* Dijital giris durumlarini yazar. Role/DIN IOA'lari baska noktalarla cakisiyorsa DIN gonderilmez. */
static size_t fill_din_states(void)
{
    if (is_relay_or_din_ioa_used()) {
        return 0U;
    }

    const uint8_t states = digital_input_get_all();
    size_t        count  = 0U;

    for (size_t channel = 0U; channel < IEC104_DIN_COUNT; channel++)
    {
        /* IOA'si 0 olan kanal tanimsizdir ve gonderilmez. */
        if (station.local_io.din[channel] == 0U) {
            continue;
        }

        station.data_objects.m_sp_na_1[count] = (iec104_m_sp_na_1_t){
            .ioa   = station.local_io.din[channel],
            .value = (states & (UINT8_C(1) << channel)) != 0U
        };
        count++;
    }

    return count;
}

/* ---- Kendiliginden ve periyodik gonderim ---- */

/*
 * Periyodik yayin (COT 3): akim, enerji, yuk akimi ve RF haberlesme aileleri bu sirayla gider; aileleri
 * iec104_get_publish_data() verir, bolmeyi ve kaldigi yeri kutuphane yonetir. Aralik 0 ise yayin kapalidir.
 */
static void send_periodic_update(void)
{
    const uint32_t interval_s = station.config.periodical_send_interval;

    /* Sayac aralikta durur ve yalniz yayin bitince sifirlanir; yarim kalan yayin bu yuzden beklemeden surer. */
    if ((interval_s == 0U) || (station.periodic_elapsed_s < interval_s)) {
        return;
    }

    /* Yayin bitince (veya hatayla birakilinca) aralik yeniden sayilir; hatayi kutuphane loglar. */
    if (iec104_publish(&station.periodic, PUBLISH_PERIODIC) != IEC104_PUBLISH_PENDING) {
        station.periodic_elapsed_s = 0U;
    }
}

/* dijital giris durumlarini gonderir. Gonderilecek veri yoksa true, kapi kapali veya TX dolu ise false. */
bool iec104_station_send_din_states(void)
{
    if (!iec104_can_send_data()) {
        return false;
    }

    const size_t count = fill_din_states();
    if (count == 0U) {
        return true;
    }

    return iec104_send_m_sp_na_1(IEC104_FRAME_COT_SPONTANEOUS, station.data_objects.m_sp_na_1, count).status !=
           IEC104_SEND_BUSY;
}

/*
 * kullanilan hatlarin RF haberlesme ve acma basarisiz durumlarini M_SP_TB_1 ile gonderir. Hepsi gidince
 * true doner; kapi kapaliysa veya pencere dolarsa false doner ve sonraki cagri kaldigi nesneden surer. Yayin
 * hatayla birakilirsa da false doner; sonraki cagri bastan baslar.
 */
bool iec104_station_send_rf_communication_states(void)
{
    /* NOTE: Sira eski motordan farklidir (kullanici karari 2026-12-12, gecici): once butun RF, sonra butun acma
     * basarisiz noktalari gider. Eski motor faz basina RF ve acma basarisiz noktalarini art arda yazardi. Gercek
     * GSM/SCADA testlerinde sorun cikarsa eski siraya donulecektir; bkz. fill_currents() ustundeki not. */
    return iec104_publish(&station.rf_states, PUBLISH_RF_STATES) == IEC104_PUBLISH_DONE;
}

/* ---- Kalici kayitlar: SCADA onayina bagli teslim ---- */

/* alarm onayi IOA araligi (300000-300023) baska bir alanla cakismiyorsa true. Butun hatlara bakilir. */
bool iec104_station_is_alarm_ack_range_available(void)
{
    for (uint32_t ioa = IEC104_ALARM_ACK_IOA_FIRST; ioa <= IEC104_ALARM_ACK_IOA_LAST; ioa++)
    {
        if (is_ioa_used(ioa, false)) {
            return false;
        }
    }

    return true;
}

/*
 * Ariza kaydi: akim ve sure M_ME_TF_1, enerji ve yuk akimi M_SP_TB_1 olarak, kaydin kendi zaman etiketiyle gider.
 * Gecici ve kalici ariza ayri IOA bloklarini kullanir. Hat kullanimda olmasa da kayit gonderilir: olay gercektir.
 *
 */
static record_action_t build_fault_objects(const fault_log_t *fault, record_objects_t *objects)
{
    const uint32_t feeder = fault->info.feeder;
    /* Guvenli: phase iki bitlik alandir (0..3). */
    const uint8_t  phase  = (uint8_t)fault->info.phase;

    if ((feeder >= MAX_POWER_LINE_COUNT) || (phase >= (uint8_t)PHASE_MAX) ||
        (breaker_get_power_line_by_idx(feeder) == NULL))
    {
        CSLOG_WARN("IEC104 Istasyon: Ariza kaydi gecersiz (fider=%u faz=%u), atlandi\r\n", (unsigned int)feeder,
                   (unsigned int)phase);
        return RECORD_SKIP;
    }

    const bool                is_permanent = (fault->info.type == FAULT_LOG_TYPE_PERMANENT);
    const cp56time2a_t        record_time  = fault->tm;
    const iec104_cp56time2a_t timestamp    = convert_timestamp(&record_time);

    const ioa_3byte_t current_ioa  = is_permanent ?
                                     iec104_get_feeder_permanent_fault_ariza_akimi_ioa(feeder, phase, 0U) :
                                     iec104_get_feeder_temporary_fault_ariza_akimi_ioa(feeder, phase, 0U);
    const ioa_3byte_t duration_ioa = is_permanent ?
                                     iec104_get_feeder_permanent_fault_ariza_suresi_ioa(feeder, phase, 0U) :
                                     iec104_get_feeder_temporary_fault_ariza_suresi_ioa(feeder, phase, 0U);
    const ioa_3byte_t energy_ioa   = is_permanent ?
                                     iec104_get_feeder_permanent_fault_enerji_varyok_ioa(feeder, phase, 0U) :
                                     iec104_get_feeder_temporary_fault_enerji_varyok_ioa(feeder, phase, 0U);
    const ioa_3byte_t load_ioa     = is_permanent ?
                                     iec104_get_feeder_permanent_fault_yuk_akimi_varyok_ioa(feeder, phase, 0U) :
                                     iec104_get_feeder_temporary_fault_yuk_akimi_varyok_ioa(feeder, phase, 0U);

    objects->values[0] = (iec104_m_me_tf_1_t){
        .ioa = iec104_ioa_3byte_to_uint32(current_ioa), .value = fault_log_current_amps(fault), .timestamp = timestamp
    };
    objects->values[1] = (iec104_m_me_tf_1_t){
        .ioa = iec104_ioa_3byte_to_uint32(duration_ioa), .value = (float)fault->fault_duration_ms,
        .timestamp = timestamp
    };
    objects->value_count = 2U;

    objects->points[0] = (iec104_m_sp_tb_1_t){
        .ioa = iec104_ioa_3byte_to_uint32(energy_ioa), .value = (fault->info.power_status != 0U),
        .timestamp = timestamp
    };
    objects->points[1] = (iec104_m_sp_tb_1_t){
        .ioa = iec104_ioa_3byte_to_uint32(load_ioa), .value = (fault->info.nominal_current_status != 0U),
        .timestamp = timestamp
    };
    objects->point_count = 2U;

    return RECORD_SEND;
}

/* Acma basarisiz alarmi: hattin trip_failed IOA'sina tek M_SP_TB_1. */
static record_action_t build_alarm_objects(const iec104_alarm_record_t *alarm, record_objects_t *objects)
{
    if ((alarm->feeder >= MAX_POWER_LINE_COUNT) || (alarm->phase >= (uint8_t)PHASE_MAX) || (alarm->active > 1U))
    {
        CSLOG_WARN("IEC104 Istasyon: Alarm kaydi gecersiz (fider=%u faz=%u), atlandi\r\n",
                   (unsigned int)alarm->feeder, (unsigned int)alarm->phase);
        return RECORD_SKIP;
    }

    const power_line_t *line = breaker_get_power_line_by_idx(alarm->feeder);
    const uint32_t      ioa  = (line != NULL) ? iec104_ioa_3byte_to_uint32(line->iec104.trip_failed[alarm->phase]) : 0U;

    if (ioa == 0U) {
        return RECORD_WAIT;
    }

    const cp56time2a_t record_time = alarm->time;

    objects->points[0] = (iec104_m_sp_tb_1_t){
        .ioa       = ioa,
        .value     = (alarm->active != 0U),
        .quality   = (record_time.iv_bit != 0U) ? IEC104_QDS_INVALID : 0U,
        .timestamp = convert_timestamp(&record_time)
    };
    objects->point_count = 1U;

    return RECORD_SEND;
}

/* Alarm onayi: sabit araliktaki (300000 + fider * 3 + faz) IOA'ya tek M_SP_TB_1. */
static record_action_t build_alarm_ack_objects(const iec104_alarm_ack_record_t *alarm_ack, record_objects_t *objects)
{
    if ((alarm_ack->feeder >= MAX_POWER_LINE_COUNT) || (alarm_ack->phase >= (uint8_t)PHASE_MAX) ||
        !iec104_station_is_alarm_ack_range_available())
    {
        return RECORD_WAIT;
    }

    const cp56time2a_t record_time = alarm_ack->time;

    objects->points[0] = (iec104_m_sp_tb_1_t){
        .ioa       = IEC104_ALARM_ACK_IOA_FIRST + ((uint32_t)alarm_ack->feeder * (uint32_t)PHASE_MAX) +
                     alarm_ack->phase,
        .value     = true,
        .quality   = (record_time.iv_bit != 0U) ? IEC104_QDS_INVALID : 0U,
        .timestamp = convert_timestamp(&record_time)
    };
    objects->point_count = 1U;

    return RECORD_SEND;
}

/* Dijital giris degisimi: kanalin IOA'sina tek M_SP_TB_1. */
static record_action_t build_din_objects(const iec104_din_record_t *din, record_objects_t *objects)
{
    /* Kanalin IOA'si tanimsizsa (0) kayit atilmaz, bekler: harita duzeltilince gonderilir. */
    if ((din->channel >= IEC104_DIN_COUNT) || (station.local_io.din[din->channel] == 0U) ||
        is_relay_or_din_ioa_used())
    {
        return RECORD_WAIT;
    }

    const cp56time2a_t record_time = din->time;

    objects->points[0] = (iec104_m_sp_tb_1_t){
        .ioa       = station.local_io.din[din->channel],
        .value     = (din->active != 0U),
        .timestamp = convert_timestamp(&record_time)
    };
    objects->point_count = 1U;

    return RECORD_SEND;
}

/* Kaydin turune gore nesneleri kurar. Bilinmeyen tur eski motordaki gibi gonderilmeden tamamlanir. */
static record_action_t build_record_objects(const iec104_event_record_t *record, record_objects_t *objects)
{
    record_action_t action = RECORD_SKIP;

    switch (record->kind)
    {
        case IEC104_EVENT_FAULT:
        {
            const fault_log_t fault = record->payload.fault;

            action = build_fault_objects(&fault, objects);
        }
        break;

        case IEC104_EVENT_TRIP_FAILURE:
        {
            const iec104_alarm_record_t alarm = record->payload.alarm;

            action = build_alarm_objects(&alarm, objects);
        }
        break;

        case IEC104_EVENT_TRIP_FAILURE_ACK:
        {
            const iec104_alarm_ack_record_t alarm_ack = record->payload.alarm_ack;

            action = build_alarm_ack_objects(&alarm_ack, objects);
        }
        break;

        case IEC104_EVENT_DIN_CHANGE:
        {
            const iec104_din_record_t din = record->payload.din;

            action = build_din_objects(&din, objects);
        }
        break;

        default:
            action = RECORD_SKIP;
        break;
    }

    return action;
}

/*
 * replay sureci bu islev true dondukce hata saymadan bekler. Onay beklenen kayit varken ve baglanti acik
 * ama gonderim kapisi gecici olarak kapaliyken (suren sorgu, bekleyen komut yaniti, gonderilmemis M_EI) true doner.
 * Eski motorda ariza sorgusu replay ile ayni semaforu tuttugu icin replay sorgu boyunca hata saymazdi; sorgu artik
 * kutuphanede yuruyor ve ayni bekleme buradan saglaniyor. Pencere dolulugu eski motordaki gibi hata sayilir.
 */
bool iec104_station_is_replay_blocked(void)
{
    return station.tracked_record.is_pending || (iec104_station_is_link_active() && !iec104_can_send_data());
}

/*
 * kalici bir kaydi gonderir ve SCADA onayini izler. true: kayit kabul edildi. on_done iki durumda
 * cagrilir ve ikisinde de "kalici gunluk ilerleyebilir" anlamina gelir: kaydin son cercevesini kapsayan SCADA
 * onayi geldiginde, veya kayit yapisal olarak gecersiz oldugu icin hicbir cerceve gonderilmeden atlandiginda
 * (RECORD_SKIP; hemen cagrilir). Atlanan kayit SCADA'ya ulasmamistir; fark yalniz uyari logunda gorunur.
 * false: simdi gonderilemedi, cagiran yeniden dener; hatta hicbir sey gitmemistir.
 */
bool iec104_station_send_event_record(const iec104_event_record_t *record, uint16_t record_id,
                                      iec104_station_record_done_handler_t on_done)
{
    tracked_record_t *tracked = &station.tracked_record;
    record_objects_t  objects = {0};

    if ((record == NULL) || (on_done == NULL) || tracked->is_pending) {
        return false;
    }

    /* Adim 1: Kaydin butun nesneleri gonderimden once kurulur. IOA'lar 24 bit, kalite yalniz IV, zaman etiketi
     * convert_timestamp() ciktisi oldugu icin kurulan her nesne kodlanabilir; yarim kayit hatta cikmaz. */
    const record_action_t action = build_record_objects(record, &objects);

    if (action == RECORD_WAIT) {
        return false;
    }

    /* Adim 2: Gonderilemeyen kayit atlanir. Kalici gunluk yalniz en yeni kaydi ilerletebildigi icin atlanan kayit
     * da tamamlanmis sayilir; aksi halde arkasindaki kayitlar hic gitmez. */
    if (action == RECORD_SKIP)
    {
        on_done(record_id);

        return true;
    }

    /* Adim 3: Ilk ASDU. BUSY ise hatta hicbir sey yoktur; cagiran ayni kaydi yeniden verir. Kutuphane nesneyi
     * kodlayamazsa (INVALID; Adim 1 kurallari bunu onler) kayit hic gitmeyecektir: Adim 2'deki gibi atlanir. */
    const uint8_t        cause  = IEC104_FRAME_COT_SPONTANEOUS;
    iec104_send_status_t status = IEC104_SEND_OK;

    if (objects.value_count != 0U)
    {
        status = iec104_send_m_me_tf_1(cause, objects.values, objects.value_count).status;
    }
    else
    {
        status              = iec104_send_m_sp_tb_1(cause, objects.points, objects.point_count).status;
        objects.point_count = 0U;
    }

    if (status == IEC104_SEND_BUSY) {
        return false;
    }

    if (status == IEC104_SEND_INVALID)
    {
        CSLOG_ERR("IEC104 Istasyon: Kayit kodlanamadi, atlandi, kayit=%u\r\n", (unsigned int)record_id);
        on_done(record_id);

        return true;
    }

    /* Adim 4: Ariza kaydinin ikinci ASDU'su. Pencereye sigmazsa (BUSY) noktalar saklanir ve poll_tracked_record()
     * gonderir; onay izlemesi son ASDU gidince baslar. Kodlanamazsa (INVALID) ikinci ASDU birakilir ve giden ilk
     * ASDU'nun onayi izlenir; kayit sonsuza kadar beklemez. */
    if (objects.point_count != 0U) {
        status = iec104_send_m_sp_tb_1(cause, objects.points, objects.point_count).status;
    }

    if (status == IEC104_SEND_BUSY)
    {
        (void)memcpy(tracked->rest_points, objects.points, sizeof(tracked->rest_points));
        tracked->rest_point_count = objects.point_count;
    }
    else
    {
        if (status == IEC104_SEND_INVALID) {
            CSLOG_ERR("IEC104 Istasyon: Kaydin ikinci ASDU'su kodlanamadi, birakildi, kayit=%u\r\n",
                      (unsigned int)record_id);
        }

        iec104_track_ack();
    }

    tracked->is_pending = true;
    tracked->record_id  = record_id;
    tracked->on_done     = on_done;

    return true;
}

/* Onay beklenen kaydi ilerletir: once kalan ASDU gonderilir, sonra SCADA onayi gelince on_done cagrilir. */
static void poll_tracked_record(void)
{
    tracked_record_t *tracked = &station.tracked_record;

    if (!tracked->is_pending) {
        return;
    }

    if (tracked->rest_point_count != 0U)
    {
        const iec104_send_status_t status =
            iec104_send_m_sp_tb_1(IEC104_FRAME_COT_SPONTANEOUS, tracked->rest_points, tracked->rest_point_count).status;

        /* BUSY'de sonraki turda yeniden denenir. Kodlanamayan ASDU (INVALID) birakilir; giden cercevelerin onayi
         * izlenir ve kayit beklemede kalmaz. */
        if (status != IEC104_SEND_BUSY)
        {
            if (status == IEC104_SEND_INVALID) {
                CSLOG_ERR("IEC104 Istasyon: Kaydin ikinci ASDU'su kodlanamadi, birakildi, kayit=%u\r\n",
                          (unsigned int)tracked->record_id);
            }

            tracked->rest_point_count = 0U;
            iec104_track_ack();
        }

        return;
    }

    if (iec104_is_tracked_ack_received())
    {
        const iec104_station_record_done_handler_t on_done    = tracked->on_done;
        const uint16_t              record_id = tracked->record_id;

        /* Geri cagri yeni kayit gonderebilir; durum once temizlenir. */
        *tracked = (tracked_record_t){0};
        on_done(record_id);
    }
}

void iec104_station_poll(void)
{
    /* Adim 1: Gecersiz kurulumda gelen veri islenmez; kapanis nedeni eski listede olmadigi icin NONE kalir. */
    if (!station.is_config_ready && (station.rx_buffer_len != 0U))
    {
        station.rx_buffer_len = 0U;
        close_connection(IEC104_STATION_CLOSE_NONE);

        return;
    }

    /* Adim 2: Bu soketin ilk verisiyle oturum acilir. Protokol kapanisindan sonra soket reseti gelmeden yeniden
     * acilmaz. Oturum bos baglantida acilmadigi icin TCP yokken t3 islemez. */
    if (!station.has_session && !station.is_close_requested && (station.rx_buffer_len != 0U))
    {
        station.has_session = true;
        if (!iec104_open())
        {
            close_connection(IEC104_STATION_CLOSE_INVALID_FRAME);

            return;
        }
    }

    if (!station.has_session || station.is_close_requested) {
        return;
    }

    /* Adim 3: GSM'den gelen baytlar eski motordaki gibi burada, IEC 104 surecinde islenir. Yarim APDU kutuphanede
     * tutulur. */
    iec104_receive(station.rx_buffer, station.rx_buffer_len);
    station.rx_buffer_len = 0U;

    /* Adim 4: Zamanlayicilar, bekleyen onaylar, baslatma sonu ve suren sorgu. */
    iec104_poll();

    /* Adim 5: Onay beklenen kalici kayit. Onay ile kapanis ayni TCP parcasinda geldiyse de teslim bildirilir. */
    poll_tracked_record();

    /* Adim 6: Kendiliginden gonderimler. Kapi kapaliyken urun verisi okunmaz. */
    if (!station.is_close_requested && iec104_can_send_data())
    {
        send_battery_warning();
        send_periodic_update();
    }
}

void iec104_station_tick(void)
{
    /* Kutuphane sureleri iec104_get_uptime_ms() ile milisaniye olarak olcer. Eski 1 s tick girisi yalniz periyodik
     * yayin araligini sayar; sayac araliga ulasinca durur ve yayin tamamlaninca sifirlanir. Eski motorla ayni:
     * sayac baglantinin ilk STARTDT'sinden once islemez, STOPDT sirasinda islemeye devam eder. */
    if (station.is_transfer_started && (station.periodic_elapsed_s < station.config.periodical_send_interval)) {
        station.periodic_elapsed_s++;
    }
}

void iec104_station_reset(void)
{
    station.rx_buffer_len      = 0U;
    station.has_session        = false;
    station.is_close_requested = false;
    station.close_reason       = IEC104_STATION_CLOSE_NONE;
    station.has_battery_sent   = false;
    station.last_battery_siq   = 0U;
    station.is_transfer_started = false;
    station.periodic_elapsed_s  = 0U;
    station.periodic            = (iec104_publish_t){0};
    station.rf_states           = (iec104_publish_t){0};
    /* Onay beklenen kayit geri cagri yapilmadan birakilir; kalici gunlukte gonderilmemis kalir ve replay yeniden
     * gonderir. */
    station.tracked_record      = (tracked_record_t){0};
    iec104_close();
}

iec104_station_close_reason_t iec104_station_get_close_reason(void)
{
    return station.close_reason;
}

bool iec104_station_is_link_active(void)
{
    return station.has_session && !station.is_close_requested && iec104_is_link_active();
}

uint16_t iec104_station_get_t3_timeout(void)
{
    return station.config.t3_max;
}

uint16_t iec104_station_get_listen_port(void)
{
    return station.config.scada_port;
}

/* ---- iec104_port.h gerceklemesi ---- */

/* Kutuphane olaylari urun surecinin olaylarina cevrilir. */
void iec104_handle_event(iec104_port_event_t event)
{
    switch (event)
    {
        case IEC104_PORT_EVENT_LINK_STARTED:
            station.is_transfer_started = true;
            notify_event(IEC104_STATION_EVT_LINK_ACTIVATED);
        break;

        case IEC104_PORT_EVENT_RESET_CONFIRMED:
            CSLOG("IEC104 Istasyon: Reset onayi gonderildi, yeniden baslatma isteniyor\r\n");
            notify_event(IEC104_STATION_EVT_REBOOT_REQUESTED);
        break;

        case IEC104_PORT_EVENT_CLOSED:
            close_connection(map_close_reason(iec104_get_close_reason()));
        break;

        default:
            /* Bilinmeyen olay yok sayilir. */
        break;
    }
}

bool iec104_send_frame(const uint8_t *frame, size_t frame_len)
{

    /* io.send sozlesmesi: 0 basari, -1 ret. APDU en fazla 255 bayt oldugu icin uint16_t'ye sigar. */
    if ((station.send == NULL) || (frame == NULL) || (frame_len == 0U) || (frame_len > IEC104_APDU_MAX_LEN)) {
        return false;
    }

    return station.send(frame, (uint16_t)frame_len) == 0;
}

uint32_t iec104_get_uptime_ms(void)
{
    return bsp_get_tick();
}

/* Urunun destekledigi komut tipleri. Yeni komut tipi buraya eklenmeden kutuphane onu COT=44 ile reddeder. */
bool iec104_is_type_supported(uint8_t type_id)
{
    bool is_supported = false;

    switch (type_id)
    {
        case IEC104_ASDU_TYPE_C_SC_NA_1:    /* Role komutu. */
        case IEC104_ASDU_TYPE_C_IC_NA_1:    /* Istasyon ve grup sorgusu. */
        case IEC104_ASDU_TYPE_C_CS_NA_1:    /* Saat esitleme. */
        case IEC104_ASDU_TYPE_C_RP_NA_1:    /* Modem reseti. */
        case IEC104_ASDU_TYPE_C_TS_TA_1:    /* Test komutu. */
            is_supported = true;
        break;

        default:
            is_supported = false;
        break;
    }

    return is_supported;
}

/* Reset istegi IOA=0 veya yapilandirilmis modem reset IOA'si ile kabul edilir. Reset burada uygulanmaz; olumlu
 * ACT_CON gittikten sonra IEC104_PORT_EVENT_RESET_CONFIRMED olayinda uygulanir. */
bool iec104_is_c_rp_na_1_supported(uint32_t ioa)
{
    return (ioa == 0U) || (ioa == iec104_ioa_3byte_to_uint32(station.config.ioa_modem_reset));
}

bool iec104_is_c_sc_na_1_supported(uint32_t ioa)
{
    /* IOA 0 "kullanilmiyor" demektir; IOA'si 0 birakilmis role IOA=0 komutuyla surulmez. */
    bool is_relay = (ioa != 0U) && ((ioa == station.local_io.relay[0]) || (ioa == station.local_io.relay[1]));

    if (!is_relay) {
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
    relay_channel_t channel = RELAY_CH_2;

    if (ioa == station.local_io.relay[0]) {
        channel = RELAY_CH_1;
    }

    return relay_set(channel, value);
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

/* Kutuphane zamani cozmus ve takvim olarak dogrulamistir (status VALID). Alanlar dogrudan RTC'ye yazilir; urunun
 * tarih kabul kurali (2026 alt siniri) rtc_sync_with_source() icindedir. */
bool iec104_set_clock(const iec104_cp56time2a_t *time)
{
    if ((time == NULL) || (time->status != IEC104_CP56TIME2A_VALID)) {
        return false;
    }

    const rtc_t new_time = {
        .millisec = (uint16_t)(time->milliseconds % MS_PER_SECOND),
        /* Guvenli: milliseconds en fazla 59999 oldugu icin bolum 0..59 araligindadir. */
        .second   = (uint8_t)(time->milliseconds / MS_PER_SECOND),
        .minute   = time->minute,
        .hour     = time->hour,
        .day      = time->day,
        .month    = time->month,
        .year     = time->year
    };

    return rtc_sync_with_source(&new_time, RTC_SOURCE_IEC104);
}

/* ---- Sorgu verisi (C_IC_NA_1) ---- */

/* Eski motor: istasyon sorgusu butun kumeleri, grup 1 yalniz akimlari, grup 2 akim ve DIN disindaki kumeleri
 * gonderir. */
static bool is_data_set_in_qoi(uint8_t qoi, data_set_t data_set)
{
    bool is_included = false;

    switch (qoi)
    {
        case IEC104_FRAME_QOI_STATION:
            is_included = true;
        break;

        case IEC104_FRAME_QOI_GROUP_1:
            is_included = (data_set == DATA_SET_CURRENT);
        break;

        case IEC104_FRAME_QOI_GROUP_2:
            is_included = (data_set != DATA_SET_CURRENT) && (data_set != DATA_SET_DIN);
        break;

        default:
            is_included = false;
        break;
    }

    return is_included;
}

/* Ariza gunlugundeki kayitlarin akim (veya sure) degerlerini M_ME_TF_1 olarak veri kumesi tamponuna yazar. */
static size_t fill_fault_values(uint8_t feeder, uint8_t phase, fault_log_type_t type, fault_field_t field)
{
    const bool    is_permanent = (type == FAULT_LOG_TYPE_PERMANENT);
    const uint8_t fault_count  = is_permanent ? fault_log_get_perm_count(feeder, phase) :
                                                fault_log_get_temp_count(feeder, phase);
    size_t        count        = 0U;

    for (uint8_t index = 0U; (index < fault_count) && (count < DATA_SET_MAX_OBJECTS); index++)
    {
        fault_log_t fault;

        /* CRC'si bozuk kayit eski motordaki gibi atlanir. */
        if (!fault_log_read_nth(feeder, phase, type, index, &fault)) {
            continue;
        }

        ioa_3byte_t ioa;

        if (field == FAULT_FIELD_CURRENT) {
            ioa = is_permanent ? iec104_get_feeder_permanent_fault_ariza_akimi_ioa(feeder, phase, index) :
                                 iec104_get_feeder_temporary_fault_ariza_akimi_ioa(feeder, phase, index);
        } else {
            ioa = is_permanent ? iec104_get_feeder_permanent_fault_ariza_suresi_ioa(feeder, phase, index) :
                                 iec104_get_feeder_temporary_fault_ariza_suresi_ioa(feeder, phase, index);
        }

        const cp56time2a_t record_time = fault.tm;

        station.data_objects.m_me_tf_1[count] = (iec104_m_me_tf_1_t){
            .ioa       = iec104_ioa_3byte_to_uint32(ioa),
            .value     = (field == FAULT_FIELD_CURRENT) ? fault_log_current_amps(&fault) :
                                                          (float)fault.fault_duration_ms,
            .timestamp = convert_timestamp(&record_time)
        };
        count++;
    }

    return count;
}

/* Ariza gunlugundeki kayitlarin yuk akimi (veya enerji) durumlarini M_SP_TB_1 olarak veri kumesi tamponuna yazar. */
static size_t fill_fault_states(uint8_t feeder, uint8_t phase, fault_log_type_t type, fault_field_t field)
{
    const bool    is_permanent = (type == FAULT_LOG_TYPE_PERMANENT);
    const uint8_t fault_count  = is_permanent ? fault_log_get_perm_count(feeder, phase) :
                                                fault_log_get_temp_count(feeder, phase);
    size_t        count        = 0U;

    for (uint8_t index = 0U; (index < fault_count) && (count < DATA_SET_MAX_OBJECTS); index++)
    {
        fault_log_t fault;

        if (!fault_log_read_nth(feeder, phase, type, index, &fault)) {
            continue;
        }

        ioa_3byte_t ioa;

        if (field == FAULT_FIELD_LOAD) {
            ioa = is_permanent ? iec104_get_feeder_permanent_fault_yuk_akimi_varyok_ioa(feeder, phase, index) :
                                 iec104_get_feeder_temporary_fault_yuk_akimi_varyok_ioa(feeder, phase, index);
        } else {
            ioa = is_permanent ? iec104_get_feeder_permanent_fault_enerji_varyok_ioa(feeder, phase, index) :
                                 iec104_get_feeder_temporary_fault_enerji_varyok_ioa(feeder, phase, index);
        }

        const cp56time2a_t record_time = fault.tm;

        station.data_objects.m_sp_tb_1[count] = (iec104_m_sp_tb_1_t){
            .ioa       = iec104_ioa_3byte_to_uint32(ioa),
            .value     = (field == FAULT_FIELD_LOAD) ? (fault.info.nominal_current_status != 0U) :
                                                       (fault.info.power_status != 0U),
            .timestamp = convert_timestamp(&record_time)
        };
        count++;
    }

    return count;
}

/*
 * Ariza sorgusu (QOI 23: gecici, QOI 24: kalici ariza kayitlari). Veri kumeleri hat, faz ve alan sirasiyla
 * numaralanir: data_index = (hat * faz sayisi + faz) * alan sayisi + alan. Her kume bir ASDU'dur: bir hattin bir
 * fazindaki kayitlarin tek alani, en yeni kayit once. Kullanilmayan hat ve kaydi olmayan faz bos kume doner.
 *
 */
static iec104_data_status_t get_fault_data(uint8_t qoi, size_t data_index,
                                                         iec104_data_set_t *data)
{
    if (data_index >= FAULT_DATA_SET_COUNT) {
        return IEC104_DATA_END;
    }

    /* Guvenli: data_index < hat * faz * alan sayisi; uc deger de kendi sinirinin altindadir. */
    const uint8_t          feeder = (uint8_t)(data_index / ((size_t)PHASE_MAX * (size_t)FAULT_FIELD_COUNT));
    const uint8_t          phase  = (uint8_t)((data_index / (size_t)FAULT_FIELD_COUNT) % (size_t)PHASE_MAX);
    const fault_field_t    field  = (fault_field_t)(data_index % (size_t)FAULT_FIELD_COUNT);
    const fault_log_type_t type   = (qoi == IEC104_FRAME_QOI_GROUP_3) ? FAULT_LOG_TYPE_TEMPORARY :
                                                                        FAULT_LOG_TYPE_PERMANENT;
    const power_line_t    *line   = breaker_get_power_line_by_idx(feeder);

    *data = (iec104_data_set_t){ .objects = &station.data_objects };
    if ((line == NULL) || (line->iec104.in_use == 0U)) {
        return IEC104_DATA_OK;
    }

    if ((field == FAULT_FIELD_CURRENT) || (field == FAULT_FIELD_DURATION))
    {
        data->type_id      = IEC104_ASDU_TYPE_M_ME_TF_1;
        data->object_count = fill_fault_values(feeder, phase, type, field);
    }
    else
    {
        data->type_id      = IEC104_ASDU_TYPE_M_SP_TB_1;
        data->object_count = fill_fault_states(feeder, phase, type, field);
    }

    return IEC104_DATA_OK;
}

/* Istasyon sorgusu ile dort grup desteklenir: 1 akimlar, 2 anlik durumlar, 3 gecici, 4 kalici ariza kayitlari. */
bool iec104_is_interrogation_supported(uint8_t qoi)
{
    return (qoi >= IEC104_FRAME_QOI_STATION) && (qoi <= IEC104_FRAME_QOI_GROUP_4);
}

/*
 * Sorgunun data_index sirasindaki veri kumesini secer; basligi, kodlamayi ve bolmeyi kutuphane yapar. Sorguya
 * girmeyen veya verisi olmayan kume bos (object_count 0) doner ve kutuphane siradakini ister.
 */
iec104_data_status_t iec104_get_interrogation_data(uint8_t qoi, size_t data_index,
                                                                 iec104_data_set_t *data)
{
    if (data == NULL) {
        return IEC104_DATA_END;
    }

    /* Ariza kaydi sorgulari ariza gunlugunden, digerleri anlik urun verisinden okunur. */
    if ((qoi == IEC104_FRAME_QOI_GROUP_3) || (qoi == IEC104_FRAME_QOI_GROUP_4)) {
        return get_fault_data(qoi, data_index, data);
    }

    if (data_index >= (size_t)DATA_SET_COUNT) {
        return IEC104_DATA_END;
    }

    /* Guvenli: data_index < DATA_SET_COUNT denetlendi. */
    const data_set_t data_set = (data_set_t)data_index;
    /* Eski motor: istasyon sorgusu (QOI 20) zaman etiketsiz, grup sorgulari zaman etiketli tip gonderir. */
    const bool       is_timed = (qoi != IEC104_FRAME_QOI_STATION);

    *data = (iec104_data_set_t){ .objects = &station.data_objects };
    if (!is_data_set_in_qoi(qoi, data_set)) {
        return IEC104_DATA_OK;
    }

    switch (data_set)
    {
        case DATA_SET_CURRENT:
            data->type_id      = is_timed ? IEC104_ASDU_TYPE_M_ME_TF_1 : IEC104_ASDU_TYPE_M_ME_NC_1;
            data->object_count = fill_currents(is_timed);
        break;

        case DATA_SET_ENERGY:
        case DATA_SET_LOAD:
        case DATA_SET_RF:
        case DATA_SET_TRIP_FAILED:
            data->type_id      = is_timed ? IEC104_ASDU_TYPE_M_SP_TB_1 : IEC104_ASDU_TYPE_M_SP_NA_1;
            data->object_count = fill_states(data_set, is_timed);
        break;

        case DATA_SET_BATTERY:
            data->type_id      = IEC104_ASDU_TYPE_M_SP_NA_1;
            data->object_count = read_battery_point(&station.data_objects.m_sp_na_1[0]) ? 1U : 0U;
        break;

        case DATA_SET_DIN:
            data->type_id      = IEC104_ASDU_TYPE_M_SP_NA_1;
            data->object_count = fill_din_states();
        break;

        default:
            data->object_count = 0U;
        break;
    }

    return IEC104_DATA_OK;
}

/*
 * Yayinin data_index sirasindaki ailesini secer; bolmeyi ve kaldigi yeri kutuphane yonetir. Yeni aile eklemek icin
 * ilgili siraya bir satir eklenir. Islev yalniz veriyi okur; sayac veya bayrak degistirmez.
 */
iec104_data_status_t iec104_get_publish_data(uint8_t publish_id, size_t data_index, iec104_data_set_t *data)
{
    static const data_set_t periodic_sets[]  = { DATA_SET_CURRENT, DATA_SET_ENERGY, DATA_SET_LOAD, DATA_SET_RF };
    static const data_set_t rf_states_sets[] = { DATA_SET_RF, DATA_SET_TRIP_FAILED };
    const data_set_t       *sets             = NULL;
    size_t                  set_count        = 0U;

    if (data == NULL) {
        return IEC104_DATA_ERROR;
    }

    switch (publish_id)
    {
        case PUBLISH_PERIODIC:
            sets      = periodic_sets;
            set_count = sizeof(periodic_sets) / sizeof(periodic_sets[0]);
        break;

        case PUBLISH_RF_STATES:
            sets      = rf_states_sets;
            set_count = sizeof(rf_states_sets) / sizeof(rf_states_sets[0]);
        break;

        default:
            return IEC104_DATA_ERROR;
    }

    if (data_index >= set_count) {
        return IEC104_DATA_END;
    }

    /* Yayinlar zaman etiketli tip kullanir: akim M_ME_TF_1, durum aileleri M_SP_TB_1. */
    *data = (iec104_data_set_t){ .objects = &station.data_objects };
    if (sets[data_index] == DATA_SET_CURRENT)
    {
        data->type_id      = IEC104_ASDU_TYPE_M_ME_TF_1;
        data->object_count = fill_currents(true);
    }
    else
    {
        data->type_id      = IEC104_ASDU_TYPE_M_SP_TB_1;
        data->object_count = fill_states(sets[data_index], true);
    }

    return IEC104_DATA_OK;
}

/*** end of file ***/
