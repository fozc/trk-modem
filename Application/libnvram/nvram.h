/*
 * nvram.h
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Bir ayar yapisini Flash'ta iki kopya (A/B) olarak saklayan kutuphane.
 */

#ifndef NVRAM_H
#define NVRAM_H

#ifdef __cplusplus
extern "C"
{
#endif

#include "nvram_port.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @brief Kayit basina en buyuk ek yuk: 16 baslik + 4 CRC + 15 hizalama + 16 commit. */
#define NVRAM_MAX_OVERHEAD    51U

/** @brief Islem sonucu. */
typedef enum
{
    NVRAM_OK = 0,           /**< Veri Flash'ta kalici ve RAM'de. */
    NVRAM_DEFAULTS_LOADED,  /**< Yalniz load: iki kopya da bos; RAM'de varsayilanlar. */
    NVRAM_ERR_CORRUPT,      /**< Yalniz load: gecerli kayit yok, bozuk kayit var; RAM'de varsayilanlar. */
    NVRAM_ERR_PARAM,        /**< NULL, boyut, hizalama veya yapilandirma hatasi; Flash'a erisilmedi. */
    NVRAM_ERR_WRITE,        /**< Ilk kopya commit yazilmadan basarisiz; RAM ve gecerli kopya eski degerde. */
    NVRAM_ERR_READ,         /**< Bir kopya okunamadi. Yeniden load edilene kadar kayit kilitli. */
    NVRAM_ERR_UNCERTAIN,    /**< Ilk kopyanin commit'i dogrulanamadi. Yeniden load edilene kadar kayit kilitli. */
    NVRAM_ERR_VERSION,      /**< En yeni kayit baska surumde ve korunur. Yalniz restore_defaults kaydeder. */
    NVRAM_ERR_LOCKED        /**< Kayit kilitli; load yapilmadi veya onceki sonuc kayda izin vermiyor. */
} nvram_result_t;

/** @brief Yedek kopyanin durumu. */
typedef enum
{
    NVRAM_HEALTH_UNKNOWN = 0,     /**< Blok yuklenmedi; kayit kilitli. */
    NVRAM_HEALTH_REDUNDANT,       /**< Iki kopya ayni gecerli kaydi tasir. */
    NVRAM_HEALTH_SINGLE_COPY,     /**< Tek dogrulanmis kopya var; sonraki kayit yedegi onarir. */
    NVRAM_HEALTH_NOT_PERSISTED    /**< RAM'deki veri Flash'ta yok. */
} nvram_health_t;

/**
 * @brief Bir blok: Flash'ta birlikte saklanan tek ayar yapisi.
 *
 * Kullanici ilk sekiz alani doldurur ve nesneyi statik ayirir. Geri kalan
 * alanlar kutuphaneye aittir; dogrudan okunmaz ve yazilmaz.
 */
typedef struct
{
    /* Kullanici doldurur. */
    uint16_t             id;           /**< Blok kimligi; ayni Flash'ta tekil, 0 olamaz. */
    uint16_t             version;      /**< Veri duzeni surumu. */
    void                *data;         /**< RAM goruntusu; yalniz kutuphane yazar. */
    const void          *defaults;     /**< size baytlik varsayilan degerler. */
    uint32_t             size;         /**< Veri boyutu, bayt (sizeof). */
    uint32_t             flash_addr;   /**< A kopyasinin adresi; erase_size katidir. */
    uint32_t             slot_size;    /**< Bir kopyaya ayrilan alan; erase_size katidir. B = flash_addr + slot_size. */
    const nvram_port_t  *port;         /**< Bellegin port tanimi. */

    /* Kutuphaneye aittir. */
    uint32_t             sequence;
    nvram_result_t       lock;
    nvram_health_t       health;
    bool                 is_slot_valid[2];   /**< Slot korunacak kaydi tasir; kayit once diger slota yazilir. */
} nvram_t;

/**
 * @brief Blogu Flash'tan RAM goruntusune yukler.
 *
 * Bos veya bozuk Flash'ta varsayilanlari RAM'e kopyalar ve Flash'a yazmaz.
 * Iki kopyadan biri eski veya bozuksa digerinden onarir.
 *
 * @param[in,out] block  Kullanici alanlari doldurulmus blok.
 *
 * @return NVRAM_OK, NVRAM_DEFAULTS_LOADED, NVRAM_ERR_CORRUPT, NVRAM_ERR_READ,
 *         NVRAM_ERR_VERSION veya NVRAM_ERR_PARAM. NVRAM_ERR_PARAM disinda
 *         RAM goruntusu tanimlidir.
 */
nvram_result_t nvram_load(nvram_t *block);

/**
 * @brief Aday veriyi iki kopyaya yazar, basariliysa RAM goruntusune alir.
 *
 * @param[in,out] block     Yuklenmis blok.
 * @param[in]     new_data  size baytlik aday; block->data olamaz.
 *
 * @return NVRAM_OK (veri kalici; yedek durumu icin nvram_get_health),
 *         NVRAM_ERR_WRITE, NVRAM_ERR_UNCERTAIN, NVRAM_ERR_LOCKED veya
 *         NVRAM_ERR_PARAM. NVRAM_OK disinda RAM degismez.
 */
nvram_result_t nvram_save(nvram_t *block, const void *new_data);

/**
 * @brief Varsayilanlari kaydeder. Surum uyusmazliginda tek kayit yoludur.
 *
 * @param[in,out] block  Yuklenmis blok.
 *
 * @return nvram_save ile ayni sonuclar.
 */
nvram_result_t nvram_restore_defaults(nvram_t *block);

/**
 * @brief nvram_save cagrisinin kilit nedeniyle reddedilip reddedilmeyecegini
 *        Flash'a erismeden bildirir.
 *
 * Baska bir kaliciligi bu blogun kaydina baglayan uygulama, once o kaydi
 * yazmadan bu sorguyla kilidi denetleyebilir.
 *
 * @param[in] block  Blok.
 *
 * @return Blok yuklenmisse ve kayit kilitli degilse true. Yuklenmemis blokta,
 *         READ, UNCERTAIN veya VERSION kilidinde ve NULL icin false. True,
 *         kaydin basarili olacagini garanti etmez.
 */
bool nvram_can_save(const nvram_t *block);

/**
 * @brief Yedek kopyanin durumunu dondurur.
 *
 * @param[in] block  Blok.
 *
 * @return Son load veya kayit isleminden sonraki durum; NULL icin UNKNOWN.
 */
nvram_health_t nvram_get_health(const nvram_t *block);

#ifdef __cplusplus
}
#endif

#endif /* NVRAM_H */

/*** end of file ***/
