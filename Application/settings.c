/*
 * settings.c
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Dort kalici ayar blogu (libnvram) ve cihaz durumu gunlugu (spi_flash_log).
 * Butun erisim isbirlikci (cooperative) Contiki baglamindandir.
 */

#include "settings.h"

#include "console_logger.h"
#include "elog.h"
#include "flash_storage.h"
#include "iec104_config.h"
#include "rf_config.h"
#include "spi_flash_log.h"
#include "spi_flash_organization.h"

#if defined(UNIT_TEST)
#include "auth_defaults_fixture.h"
#else
#include "auth_defaults_gen.h"
#endif

#include <stddef.h>
#include <string.h>

/* ---------------------------------------------------------- blok tanimlari */

/* Blok kimlikleri Flash'ta kayitla birlikte saklanir; degistirilmemelidir. */
#define SETTINGS_SYSTEM_ID      1U
#define SETTINGS_IEC104_ID      2U
#define SETTINGS_RF_ID          3U
#define SETTINGS_AUTH_ID        4U

/* Yapi duzeni degisirse ilgili surum artirilir; eski kayit korunur ve blok
 * fabrika ayarina kadar varsayilanla calisir. */
#define SETTINGS_SYSTEM_VERSION 1U
#define SETTINGS_IEC104_VERSION 1U
#define SETTINGS_RF_VERSION     1U

/* AUTH surumu PBKDF2 tur sayisidir: tur sayisi degisince eski ozetler
 * otomatik olarak gecersiz sayilir (K5). */
#define SETTINGS_AUTH_VERSION   ((uint16_t)AUTH_DEFAULT_ITERATIONS)

/* NVRAM_BLOCKS bolgesindeki sira; her blok A ve B icin iki sektor kullanir. */
#define SETTINGS_SYSTEM_INDEX   0U
#define SETTINGS_IEC104_INDEX   1U
#define SETTINGS_RF_INDEX       2U
#define SETTINGS_AUTH_INDEX     3U
#define SETTINGS_BLOCK_COUNT    4U

#define SETTINGS_SLOT_SIZE      (NVRAM_BLOCK_SIZE / 2U)

/* IEC104 varsayilanlari. k > w olmalidir. */
#define IEC104_DEFAULT_ORIGINATOR_ADDRESS        1U
#define IEC104_DEFAULT_COMMON_ADDRESS            1U
#define IEC104_DEFAULT_PERIODICAL_SEND_INTERVAL  0U
#define IEC104_DEFAULT_T0_MAX                    90U
#define IEC104_DEFAULT_T1_MAX                    45U
#define IEC104_DEFAULT_T2_MAX                    30U
#define IEC104_DEFAULT_T3_MAX                    60U
#define IEC104_DEFAULT_K_MAX                     64U
#define IEC104_DEFAULT_W_MAX                     24U
#define IEC104_DEFAULT_SBO_STATE                 0U
#define IEC104_DEFAULT_SBO_EXECUTE_TIMEOUT       60U

_Static_assert(AUTH_DEFAULT_ITERATIONS <= UINT16_MAX, "AUTH surumu 16 bit");
_Static_assert((NVRAM_INDEX_SETTINGS_FIRST == 0U) && (SETTINGS_BLOCK_COUNT == NVRAM_INDEX_SETTINGS_COUNT),
               "Ayar bloklari merkezi tahsisle ayni olmali");
_Static_assert(MAX_POWER_LINE_COUNT == 7U, "Varsayilan tablolari 7 fider icin yazildi");

/* Dolgu baytlari "ayni veri" karsilastirmasini (memcmp) ve CRC'yi bozar: her
 * blok alanlarinin toplami kadar olmalidir. */
_Static_assert(sizeof(console_log_config_t) == 4U, "console_log_config_t dolgu");
_Static_assert(sizeof(settings_system_t) ==
               (sizeof(modem_config_t) + sizeof(modbus_configs_t) + sizeof(console_log_config_t) + 1U),
               "settings_system_t dolgu");
_Static_assert(offsetof(settings_system_t, modbus) == sizeof(modem_config_t), "SYSTEM modbus");
_Static_assert(offsetof(settings_system_t, retain_output_states) == (sizeof(settings_system_t) - 1U),
               "SYSTEM retain");
_Static_assert(sizeof(settings_iec104_t) ==
               (sizeof(iec104_config_t) + sizeof(iec104_local_io_config_t) +
                (MAX_POWER_LINE_COUNT * sizeof(iec104_line_config_t))),
               "settings_iec104_t dolgu");
_Static_assert(offsetof(settings_iec104_t, line) == (sizeof(iec104_config_t) + sizeof(iec104_local_io_config_t)),
               "IEC104 line");
_Static_assert(sizeof(settings_rf_t) ==
               ((MAX_POWER_LINE_COUNT * sizeof(rf_feeder_t)) + 1U + sizeof(rf_inventory_journal_t)),
               "settings_rf_t dolgu");
_Static_assert(offsetof(settings_rf_t, journal) == ((MAX_POWER_LINE_COUNT * sizeof(rf_feeder_t)) + 1U),
               "RF journal");
_Static_assert(sizeof(settings_auth_t) == (AUTH_ACCOUNT_COUNT * sizeof(auth_record_t)), "settings_auth_t dolgu");
_Static_assert(sizeof(settings_rf_t) <= (SETTINGS_SLOT_SIZE - NVRAM_MAX_OVERHEAD), "RF blogu slota sigmali");
_Static_assert(sizeof(settings_iec104_t) <= (SETTINGS_SLOT_SIZE - NVRAM_MAX_OVERHEAD), "IEC104 blogu slota sigmali");

/* ---------------------------------------------------------- varsayilanlar */

#define DEFAULT_SERIAL_NUMBER   99999999U

static const settings_system_t system_defaults =
{
    .modem =
    {
        .serial_number                 = DEFAULT_SERIAL_NUMBER,
        .web_interface_port            = 80U,
        .sim_card_pin                  = 1234U,
        .apn                           = { .apn = "mgbs", .user_name = "", .user_pass = "password" },
        .ntp_server                    = "pool.ntp.org",
        .ntp_server_port               = 123U,
        .time_zone                     = 3,
        .periodic_modem_reset_period   = 86400U,
        .web_first_data_timeout_sec    = 45U,
        .web_idle_timeout_sec          = 0U,
        .iec104_first_data_timeout_sec = 45U,
        .iec104_idle_timeout_sec       = 0U,
    },
    .modbus =
    {
        .device_addr = 23U,
        .stop_bits   = 1U,
        .baud_rate   = 115200U,
    },
    .log =
    {
        .is_console_enabled = 0U,
        .gsm_level          = 2U,   /* LOG_LVL_VERBOSE */
        .rf_level           = 1U,   /* LOG_LVL_NORMAL */
        .iec104_level       = 1U,   /* LOG_LVL_NORMAL */
    },
    .retain_output_states = 0U,
};

/* 3 baytlik IOA; iec104_make_ioa_3byte() ile ayni bayt sirasi. */
#define IOA3(value) \
    { .ioa_low = (uint8_t)((value) & 0xFFU), .ioa_mid = (uint8_t)(((value) >> 8U) & 0xFFU), \
      .ioa_high = (uint8_t)(((value) >> 16U) & 0xFFU) }

#define PHASE_IOAS(base) { IOA3((base) + 0U), IOA3((base) + 1U), IOA3((base) + 2U) }

/* Fider i: canli IOA'lar 1000 + 100 * i tabanindan, ariza bolgeleri ayri. */
#define LINE_DEFAULTS(index)                                                        \
    {                                                                               \
        .anlik_akim           = PHASE_IOAS(1000U + (100U * (index)) + 30U),         \
        .trip_failed          = PHASE_IOAS(1000U + (100U * (index)) + 70U),         \
        .enerji_varyok        = PHASE_IOAS(1000U + (100U * (index)) + 40U),         \
        .yuk_akimi_varyok     = PHASE_IOAS(1000U + (100U * (index)) + 50U),         \
        .rf_haberlesme_varyok = PHASE_IOAS(1000U + (100U * (index)) + 60U),         \
        .temporary_fault      = IOA3(100000U + (1000U * (index))),                  \
        .permanent_fault      = IOA3(200000U + (1000U * (index))),                  \
        .in_use               = 0U,                                                 \
    }

/* 188.59.76.59, ipv4_to_int() sirasi (ilk oktet en anlamli). */
#define DEFAULT_SCADA_IP    ((188UL << 24U) | (59UL << 16U) | (76UL << 8U) | 59UL)

static const settings_iec104_t iec104_defaults =
{
    .global =
    {
        .scada_ip_address         = DEFAULT_SCADA_IP,
        .scada_port               = 2404U,
        .periodical_send_interval = IEC104_DEFAULT_PERIODICAL_SEND_INTERVAL,
        .t0_max                   = IEC104_DEFAULT_T0_MAX,
        .t1_max                   = IEC104_DEFAULT_T1_MAX,
        .t2_max                   = IEC104_DEFAULT_T2_MAX,
        .t3_max                   = IEC104_DEFAULT_T3_MAX,
        .k_max                    = IEC104_DEFAULT_K_MAX,
        .w_max                    = IEC104_DEFAULT_W_MAX,
        .sbo_execute_timeout      = IEC104_DEFAULT_SBO_EXECUTE_TIMEOUT,
        .is_sbo_active            = IEC104_DEFAULT_SBO_STATE,
        .originator_address       = IEC104_DEFAULT_ORIGINATOR_ADDRESS,
        .common_address           = IEC104_DEFAULT_COMMON_ADDRESS,
        .ioa_aku_uyarisi          = IOA3(10000U),
        .ioa_modem_reset          = IOA3(10001U),
    },
    .local_io = IEC104_LOCAL_IO_DEFAULTS,
    .line =
    {
        LINE_DEFAULTS(0U), LINE_DEFAULTS(1U), LINE_DEFAULTS(2U), LINE_DEFAULTS(3U),
        LINE_DEFAULTS(4U), LINE_DEFAULTS(5U), LINE_DEFAULTS(6U),
    },
};

#define FEEDER_DEFAULTS     { .config = RF_FEEDER_CONFIG_DEFAULTS }

static const settings_rf_t rf_defaults =
{
    .feeder =
    {
        FEEDER_DEFAULTS, FEEDER_DEFAULTS, FEEDER_DEFAULTS, FEEDER_DEFAULTS,
        FEEDER_DEFAULTS, FEEDER_DEFAULTS, FEEDER_DEFAULTS,
    },
};

static const settings_auth_t auth_defaults =
{
    .record =
    {
        [AUTH_ACCOUNT_ADMIN]   = { .salt = AUTH_DEFAULT_ADMIN_SALT, .digest = AUTH_DEFAULT_ADMIN_DIGEST },
        [AUTH_ACCOUNT_FACTORY] = { .salt = AUTH_DEFAULT_FACTORY_SALT, .digest = AUTH_DEFAULT_FACTORY_DIGEST },
    },
};

/* ---------------------------------------------------------- blok durumu */

static settings_system_t system_data;
static settings_iec104_t iec104_data;
static settings_rf_t     rf_data;
static settings_auth_t   auth_data;

static nvram_t blocks[SETTINGS_BLOCK_COUNT] =
{
    [SETTINGS_SYSTEM_INDEX] =
    {
        .id = SETTINGS_SYSTEM_ID, .version = SETTINGS_SYSTEM_VERSION, .data = &system_data,
        .defaults = &system_defaults, .size = sizeof(settings_system_t),
        .flash_addr = NVRAM_BLOCK_ADDR(SETTINGS_SYSTEM_INDEX), .slot_size = SETTINGS_SLOT_SIZE,
    },
    [SETTINGS_IEC104_INDEX] =
    {
        .id = SETTINGS_IEC104_ID, .version = SETTINGS_IEC104_VERSION, .data = &iec104_data,
        .defaults = &iec104_defaults, .size = sizeof(settings_iec104_t),
        .flash_addr = NVRAM_BLOCK_ADDR(SETTINGS_IEC104_INDEX), .slot_size = SETTINGS_SLOT_SIZE,
    },
    [SETTINGS_RF_INDEX] =
    {
        .id = SETTINGS_RF_ID, .version = SETTINGS_RF_VERSION, .data = &rf_data,
        .defaults = &rf_defaults, .size = sizeof(settings_rf_t),
        .flash_addr = NVRAM_BLOCK_ADDR(SETTINGS_RF_INDEX), .slot_size = SETTINGS_SLOT_SIZE,
    },
    [SETTINGS_AUTH_INDEX] =
    {
        .id = SETTINGS_AUTH_ID, .version = SETTINGS_AUTH_VERSION, .data = &auth_data,
        .defaults = &auth_defaults, .size = sizeof(settings_auth_t),
        .flash_addr = NVRAM_BLOCK_ADDR(SETTINGS_AUTH_INDEX), .slot_size = SETTINGS_SLOT_SIZE,
    },
};

static const char *const block_names[SETTINGS_BLOCK_COUNT] = { "SYSTEM", "IEC104", "RF", "AUTH" };

/* AUTH verisi yalniz bos Flash veya gecerli kayitta kullanilir (14.2). */
static bool is_auth_trusted;

/* ---------------------------------------------------------- cihaz durumu */

#define DEVICE_STATE_VERSION    1U
#define RELAY_STATE_MASK        0x03U

typedef struct
{
    uint8_t version;
    uint8_t relay_states;
    uint8_t is_reset_pending;
} device_state_t;

_Static_assert(sizeof(device_state_t) == 3U, "device_state_t dolgu");

static log_ctx_t      device_log;

/* Flash'taki cihaz durumu biliniyor ve yeni kayit yazilabilir. False ise role
 * ve fabrika ayari kayitlari yeniden baslatmaya kadar reddedilir: SPI hatasi
 * spi.c icinde kalicidir ve yalniz acilistaki w25qxx_reset() ile temizlenir. */
static bool           is_device_log_ready;

/* Gunlukteki son kayit; kayit yoksa sifirdir (version 0). */
static device_state_t device_state;

/* Rolelerin guncel durumu. Koruma kapaliyken Flash'a yazilmaz; SYSTEM kaydi
 * ve koruma gecisleri bu degeri degistirmez. */
static uint8_t        relay_states;

/* Basarisiz yazimdan sonra gunlugu bir kez okuyup sonucu belirler: istenen
 * kayit butunuyle okunursa yazim basarilidir, onceki kayit okunursa yazim
 * olmamistir. Baska bir sonuc durumu bilinmez yapar ve gunlugu kilitler. */
static bool resolve_failed_write(const device_state_t *next)
{
    device_state_t newest   = {0};
    bool           is_found = false;

    if (log_read_newest(&device_log, &newest, sizeof(newest), &is_found) == LOG_OK)
    {
        if (is_found && (memcmp(&newest, next, sizeof(newest)) == 0))
        {
            CSLOG_WARN("settings: cihaz durumu yazimi hata dondu ama kayit dogrulandi\r\n");
            device_state = newest;
            return true;
        }

        const bool is_previous = is_found ? (memcmp(&newest, &device_state, sizeof(newest)) == 0)
                                          : (device_state.version == 0U);
        if (is_previous)
        {
            CSLOG_ERR("settings: cihaz durumu yazilamadi, onceki kayit gecerli\r\n");
            return false;
        }
    }

    CSLOG_ERR("settings: cihaz durumu belirlenemedi; role kayitlari kilitlendi\r\n");
    is_device_log_ready = false;

    return false;
}

static bool write_device_state(uint8_t states, uint8_t is_reset_pending)
{
    const device_state_t next =
    {
        .version          = DEVICE_STATE_VERSION,
        .relay_states     = states,
        .is_reset_pending = is_reset_pending,
    };

    if (!is_device_log_ready) {
        return false;
    }

    if (log_write_verified(&device_log, &next) != LOG_OK) {
        return resolve_failed_write(&next);
    }

    device_state = next;

    return true;
}

static void load_device_state(void)
{
    const log_config_t config =
    {
        .base_addr    = RELAY_STATE_LOG_ADDR,
        .sector_count = RELAY_STATE_LOG_SIZE / LOG_SECTOR_SIZE,
        .payload_size = sizeof(device_state_t),
        .ops          = *flash_storage_get_log_ops(),
    };
    device_state_t newest   = {0};
    bool           is_found = false;

    (void)memset(&device_state, 0, sizeof(device_state));
    is_device_log_ready = (log_init(&device_log, &config) == LOG_OK);

    if (!is_device_log_ready)
    {
        CSLOG_ERR("settings: cihaz durumu gunlugu acilamadi\r\n");
        return;
    }

    if ((log_read_newest(&device_log, &newest, sizeof(newest), &is_found) != LOG_OK) ||
        (is_found && (newest.version != DEVICE_STATE_VERSION)))
    {
        /* Bekleyen fabrika ayari bilinemez: roleler kapali baslar ve role
         * kayitlari kilitlenir (bekleyen isaret ezilmesin). */
        CSLOG_ERR("settings: cihaz durumu okunamadi, roleler kapali ve kilitli\r\n");
        is_device_log_ready = false;
        return;
    }

    if (is_found)
    {
        device_state = newest;
        device_state.relay_states &= RELAY_STATE_MASK;
    }
}

/* ---------------------------------------------------------- yardimcilar */

static nvram_result_t load_block(size_t index)
{
    nvram_t *block = &blocks[index];

    block->port = flash_storage_get_nvram_port();

    const nvram_result_t result = nvram_load(block);

    elog_log_nvram_block(block->id, result, NVRAM_HEALTH_UNKNOWN, nvram_get_health(block));

    if ((result != NVRAM_OK) && (result != NVRAM_DEFAULTS_LOADED))
    {
        CSLOG_ERR("settings: %s yuklenemedi (sonuc %u), varsayilanlar kullaniliyor\r\n",
                  block_names[index], (unsigned int)result);
    }

    return result;
}

static nvram_result_t save_block(size_t index, const void *candidate)
{
    if (candidate == NULL) {
        return NVRAM_ERR_PARAM;
    }

    const nvram_health_t previous_health = nvram_get_health(&blocks[index]);
    const nvram_result_t result          = nvram_save(&blocks[index], candidate);

    elog_log_nvram_block(blocks[index].id, result, previous_health, nvram_get_health(&blocks[index]));

    if (result != NVRAM_OK)
    {
        CSLOG_ERR("settings: %s kaydedilemedi (sonuc %u)\r\n", block_names[index], (unsigned int)result);
    }

    return result;
}

/* Dort blogu sirayla varsayilana dondurur; ilk hatada durur. */
static bool restore_blocks(void)
{
    for (size_t index = 0U; index < SETTINGS_BLOCK_COUNT; index++)
    {
        const nvram_health_t previous_health = nvram_get_health(&blocks[index]);
        const nvram_result_t result          = nvram_restore_defaults(&blocks[index]);

        elog_log_nvram_block(blocks[index].id, result, previous_health, nvram_get_health(&blocks[index]));

        if (result != NVRAM_OK)
        {
            CSLOG_ERR("settings: %s varsayilana donemedi (sonuc %u)\r\n",
                      block_names[index], (unsigned int)result);
            return false;
        }
    }

    is_auth_trusted = true;

    return true;
}

/* Bekleyen sifirlamanin 2. ve 3. adimi. */
static bool complete_factory_reset(void)
{
    if (!restore_blocks() || !write_device_state(0U, 0U))
    {
        CSLOG_ERR("settings: fabrika ayari tamamlanamadi; roleler kapali kalir\r\n");
        return false;
    }

    CSLOG("settings: fabrika ayari tamamlandi\r\n");

    return true;
}

/* Koruma kapaliyken gunlukteki son role durumu 0 olmalidir (15.9). */
static void clear_unretained_relay_state(void)
{
    if ((system_data.retain_output_states == 0U) && (device_state.relay_states != 0U))
    {
        if (!write_device_state(0U, device_state.is_reset_pending))
        {
            CSLOG_WARN("settings: role durumu gunlukte sifirlanamadi\r\n");
        }
    }
}

/* ---------------------------------------------------------- public API */

void settings_init(void)
{
    nvram_result_t system_result = NVRAM_ERR_PARAM;

    for (size_t index = 0U; index < SETTINGS_BLOCK_COUNT; index++)
    {
        const nvram_result_t result = load_block(index);

        if (index == SETTINGS_SYSTEM_INDEX) {
            system_result = result;
        } else if (index == SETTINGS_AUTH_INDEX) {
            is_auth_trusted = (result == NVRAM_OK) || (result == NVRAM_DEFAULTS_LOADED);
        } else {
            /* Diger bloklarin sonucu yalniz loglanir. */
        }
    }

    load_device_state();
    relay_states = 0U;

    /* Okunamayan kopya daha yeni olabilir; kabul edilen bir komut, kopya
     * okunur hale gelince eski kayitla geri alinabilir. */
    if (system_result == NVRAM_ERR_READ)
    {
        CSLOG_ERR("settings: SYSTEM okunamadi; role kayitlari kilitlendi\r\n");
        is_device_log_ready = false;
    }

    if (device_state.is_reset_pending != 0U)
    {
        CSLOG("settings: yarim kalan fabrika ayari tamamlaniyor\r\n");
        (void)complete_factory_reset();
        return;
    }

    /* Bozuk, okunamayan veya baska surumdeki SYSTEM'in RAM'deki degeri
     * gecicidir: roleler enerjisiz baslar ve gunlukteki kayit degismez. */
    if ((system_result != NVRAM_OK) && (system_result != NVRAM_DEFAULTS_LOADED))
    {
        CSLOG_WARN("settings: SYSTEM guvenilir degil; roleler kapali basliyor\r\n");
        return;
    }

    clear_unretained_relay_state();

    if (is_device_log_ready && (system_data.retain_output_states != 0U)) {
        relay_states = device_state.relay_states;
    }
}

const settings_system_t *settings_get_system(void)
{
    return &system_data;
}

nvram_result_t settings_save_system(const settings_system_t *candidate)
{
    if (candidate == NULL) {
        return NVRAM_ERR_PARAM;
    }

    const bool is_turning_on  = (system_data.retain_output_states == 0U) && (candidate->retain_output_states != 0U);

    /* Kilitli SYSTEM kaydi reddedilecekse role gunlugu de degismemelidir. */
    if (is_turning_on && !nvram_can_save(&blocks[SETTINGS_SYSTEM_INDEX]))
    {
        CSLOG_ERR("settings: SYSTEM kaydi kilitli, cikis koruma acilmadi\r\n");
        return NVRAM_ERR_LOCKED;
    }

    /* Koruma acilirken eski bir ON kaydi etkinlesmesin: once guncel durum. */
    if (is_turning_on && !write_device_state(relay_states, device_state.is_reset_pending))
    {
        CSLOG_ERR("settings: role durumu yazilamadi, cikis koruma acilmadi\r\n");
        return NVRAM_ERR_WRITE;
    }

    const nvram_result_t result = save_block(SETTINGS_SYSTEM_INDEX, candidate);

    if (result == NVRAM_OK)
    {
        clear_unretained_relay_state();
    }
    else if (is_turning_on && (result == NVRAM_ERR_UNCERTAIN))
    {
        /* Koruma Flash'ta acilmis olabilir; RAM'deki kapali deger ile kabul
         * edilen bir komut reboot'ta gunlukteki durumla geri alinir. */
        CSLOG_ERR("settings: cikis koruma belirsiz; role kayitlari kilitlendi\r\n");
        is_device_log_ready = false;
    }
    else
    {
        /* Kesin hata: Flash'taki koruma degismedi. */
    }

    return result;
}

const settings_iec104_t *settings_get_iec104(void)
{
    return &iec104_data;
}

nvram_result_t settings_save_iec104(const settings_iec104_t *candidate)
{
    return save_block(SETTINGS_IEC104_INDEX, candidate);
}

const settings_rf_t *settings_get_rf(void)
{
    return &rf_data;
}

nvram_result_t settings_save_rf(const settings_rf_t *candidate)
{
    return save_block(SETTINGS_RF_INDEX, candidate);
}

nvram_health_t settings_get_rf_health(void)
{
    return nvram_get_health(&blocks[SETTINGS_RF_INDEX]);
}

const settings_auth_t *settings_get_auth(void)
{
    return is_auth_trusted ? &auth_data : NULL;
}

nvram_result_t settings_save_auth(const settings_auth_t *candidate)
{
    const nvram_result_t result = save_block(SETTINGS_AUTH_INDEX, candidate);

    if (result == NVRAM_OK) {
        is_auth_trusted = true;
    }

    return result;
}

uint8_t settings_get_relay_states(void)
{
    return relay_states;
}

bool settings_save_relay_states(uint8_t states)
{
    if ((states > RELAY_STATE_MASK) || !is_device_log_ready || (device_state.is_reset_pending != 0U)) {
        return false;
    }

    /* Kalici kayitla ayniysa yazim gerekmez; karsilastirma RAM'deki guncel
     * degerle degil gunlukteki son kayitla yapilir (K12). */
    if ((system_data.retain_output_states != 0U) && (states != device_state.relay_states) &&
        !write_device_state(states, 0U))
    {
        return false;
    }

    relay_states = states;

    return true;
}

bool settings_factory_reset(void)
{
    /* Cagiran roleleri relay_all_off() ile kapatmistir (F20). */
    relay_states = 0U;

    if (!write_device_state(0U, 1U))
    {
        /* Onceki kayit dogrulandiysa sifirlama baslamamistir; durum
         * belirlenemediyse gunluk kilitlidir ve isaret yazilmis olabilir. */
        CSLOG_ERR("settings: fabrika ayari baslatilamadi\r\n");
        return false;
    }

    return complete_factory_reset();
}

/*** end of file ***/
