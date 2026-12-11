/*
 * iec104_asdu_single_point.h
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * M_SP_NA_1 ve M_SP_TB_1 nesnelerinin cozumleme arayuzunu tanimlar.
 */

#ifndef IEC104_ASDU_SINGLE_POINT_H
#define IEC104_ASDU_SINGLE_POINT_H

#include "iec104_frame.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @brief Tek nokta nesneleri cozumleme durumu. */
typedef enum
{
    IEC104_ASDU_SINGLE_POINT_OK,
    IEC104_ASDU_SINGLE_POINT_INVALID_ARGUMENT,
    IEC104_ASDU_SINGLE_POINT_UNSUPPORTED_TYPE,
    IEC104_ASDU_SINGLE_POINT_INVALID_LENGTH,
    IEC104_ASDU_SINGLE_POINT_INSUFFICIENT_CAPACITY,
    IEC104_ASDU_SINGLE_POINT_IOA_OVERFLOW
} iec104_asdu_single_point_status_t;

/** @brief M_SP_NA_1 nesnesindeki IOA, deger ve kalite bitleri. */
typedef struct
{
    uint32_t ioa;
    bool     value;
    uint8_t  quality;
} iec104_single_point_t;

/** @brief CP56Time2a zaman etiketinin dogrulama durumu. */
typedef enum
{
    IEC104_CP56TIME2A_VALID,
    IEC104_CP56TIME2A_SOURCE_INVALID,
    IEC104_CP56TIME2A_INVALID_FIELDS
} iec104_cp56time2a_status_t;

/** @brief CP56Time2a zaman etiketinin cozulmus alanlari. */
typedef struct
{
    iec104_cp56time2a_status_t status;
    uint16_t                  milliseconds;
    uint8_t                   minute;
    uint8_t                   hour;
    uint8_t                   day;
    uint8_t                   day_of_week;
    uint8_t                   month;
    uint8_t                   year;
    bool                      summer_time;
} iec104_cp56time2a_t;

/** @brief M_SP_TB_1 nesnesindeki IOA, deger, kalite ve zaman etiketi. */
typedef struct
{
    uint32_t           ioa;
    bool               value;
    uint8_t            quality;
    iec104_cp56time2a_t timestamp;
} iec104_timed_single_point_t;

/**
 * @brief M_SP_NA_1 nesnelerini teldeki sirayla cozer.
 * @param[in] header Baslik cozumleyicisinden donen gecerli ASDU basligi.
 * @param[out] points Cagirani ait cikti dizisi. ASDU tamponuyla ortusmemelidir.
 * @param[in] point_capacity Cikti dizisinin nesne cinsinden kapasitesi.
 * @return Cozumleme durumu. Basarida header->object_count nesne yazilir, hatada dizi degismez.
 * @note quality, SIQ'nun ust dort bitini teldeki konumlarinda tasir.
 */
iec104_asdu_single_point_status_t iec104_asdu_parse_single_points(const iec104_asdu_header_result_t *header,
                                                                 iec104_single_point_t *points,
                                                                 size_t point_capacity);

/**
 * @brief M_SP_TB_1 nesnelerinin SIQ ve CP56Time2a alanlarini teldeki sirayla cozer.
 * @param[in] header Baslik cozumleyicisinden donen gecerli ASDU basligi.
 * @param[out] points Cagiranin cikti dizisi. ASDU tamponuyla ortusmemelidir.
 * @param[in] point_capacity Cikti dizisinin nesne cinsinden kapasitesi.
 * @return Cozumleme durumu. Basarida header->object_count nesne yazilir, yapisal hatada dizi degismez.
 * @note Zaman gecersizse nokta korunur. Zamanin durumu timestamp.status alaninda doner.
 * @note milliseconds dakika icindeki degerdir. year, teldeki iki basamakli yildir.
 */
iec104_asdu_single_point_status_t iec104_asdu_parse_timed_single_points(const iec104_asdu_header_result_t *header,
                                                                       iec104_timed_single_point_t *points,
                                                                       size_t point_capacity);

/**
 * @brief M_SP_NA_1 ASDU'sunu verilen basliktan ve noktalardan kodlar.
 * @param[in] header COT, T, SQ, OA ve CA alanlari okunur. Type ID, nesne sayisi ve payload alanlari kullanilmaz.
 * @param[in] points Kodlanacak noktalar. quality yalniz SIQ ust dort bitini (BL, SB, NT, IV) tasiyabilir.
 * @param[in] point_count Nokta sayisi, 1..127. VSQ nesne sayisi bu degerden yazilir.
 * @param[out] asdu Hedef tampon. points ile ortusmemelidir.
 * @param[in] asdu_size Hedef tamponun bayt sayisi.
 * @return Yazilan ASDU bayt sayisi. Hatada 0 doner ve hedef tampona yazilmaz.
 * @note SQ=1 icin IOA'lar ardisik olmalidir; yalniz ilk IOA yazilir. Tek ASDU en fazla SQ=0 ile 60,
 *       SQ=1 ile 127 nokta tasir. Butun noktalar dogrulandiktan sonra yazmaya baslanir.
 * @note COT secimi (ornegin 3 kendiliginden, 20 istasyon sorgusu) cagirana aittir.
 */
size_t iec104_asdu_build_single_points(const iec104_asdu_header_result_t *header,
                                       const iec104_single_point_t *points, size_t point_count,
                                       uint8_t *asdu, size_t asdu_size);

/**
 * @brief M_SP_TB_1 ASDU'sunu verilen basliktan ve zaman etiketli noktalardan kodlar.
 * @param[in] header COT, T, SQ, OA ve CA alanlari okunur. Type ID, nesne sayisi ve payload alanlari kullanilmaz.
 * @param[in] points Kodlanacak noktalar. Her noktanin yedi baytlik zaman etiketi ayri yazilir.
 * @param[in] point_count Nokta sayisi, 1..127. VSQ nesne sayisi bu degerden yazilir.
 * @param[out] asdu Hedef tampon. points ile ortusmemelidir.
 * @param[in] asdu_size Hedef tamponun bayt sayisi.
 * @return Yazilan ASDU bayt sayisi. Hatada 0 doner ve hedef tampona yazilmaz.
 * @note Zaman durumu VALID ise alanlar dogrulanir ve SU korunur. SOURCE_INVALID ise giris alanlari
 *       kullanilmaz, etiket 00 00 80 00 00 00 00 olarak yazilir. INVALID_FIELDS reddedilir.
 * @note SQ=1 icin IOA'lar ardisik olmalidir. Tek ASDU en fazla SQ=0 ile 22, SQ=1 ile 30 nokta tasir.
 */
size_t iec104_asdu_build_timed_single_points(const iec104_asdu_header_result_t *header,
                                             const iec104_timed_single_point_t *points, size_t point_count,
                                             uint8_t *asdu, size_t asdu_size);

#endif /* IEC104_ASDU_SINGLE_POINT_H */

/*** end of file ***/

