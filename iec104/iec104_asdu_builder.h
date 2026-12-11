/*
 * iec104_asdu_builder.h
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Izleme yonundeki veri ASDU'larini (M_SP_NA_1, M_SP_TB_1, M_ME_NC_1, M_ME_TF_1) nesne dizilerinden kodlar.
 */

#ifndef IEC104_ASDU_BUILDER_H
#define IEC104_ASDU_BUILDER_H

#include "iec104_frame.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* QDS (IEC 60870-5-101 7.2.6.3) bitleri; IV, NT, SB ve BL SIQ ile ayni konumdadir. */
#define IEC104_QDS_OVERFLOW        0x01U
#define IEC104_QDS_BLOCKED         0x10U
#define IEC104_QDS_SUBSTITUTED     0x20U
#define IEC104_QDS_NOT_TOPICAL     0x40U
#define IEC104_QDS_INVALID         0x80U

/* SQ=0 ile tek ASDU'ya sigan nokta sayisi: govde 243 bayt; nokta IOA[3] + SIQ[1] (+ CP56Time2a[7]). */
#define IEC104_M_SP_NA_1_MAX_POINTS    ((IEC104_ASDU_MAX_LEN - IEC104_ASDU_HEADER_LEN) / (IEC104_IOA_LEN + 1U))
#define IEC104_M_SP_TB_1_MAX_POINTS    ((IEC104_ASDU_MAX_LEN - IEC104_ASDU_HEADER_LEN) / \
                                        (IEC104_IOA_LEN + 1U + IEC104_CP56TIME2A_LEN))

/* SQ=0 ile tek ASDU'ya sigan olcum sayisi: govde 243 bayt; olcum IOA[3] + deger[4] + QDS[1] + CP56Time2a[7]. */
#define IEC104_M_ME_TF_1_MAX_VALUES    ((IEC104_ASDU_MAX_LEN - IEC104_ASDU_HEADER_LEN) / \
                                        (IEC104_IOA_LEN + 4U + 1U + IEC104_CP56TIME2A_LEN))

/* SQ=0 ile tek ASDU'ya sigan zamansiz olcum sayisi: olcum IOA[3] + deger[4] + QDS[1]. */
#define IEC104_M_ME_NC_1_MAX_VALUES    ((IEC104_ASDU_MAX_LEN - IEC104_ASDU_HEADER_LEN) / (IEC104_IOA_LEN + 4U + 1U))

/** @brief M_SP_NA_1 nesnesindeki IOA, deger ve kalite bitleri. */
typedef struct
{
    uint32_t ioa;
    bool     value;
    uint8_t  quality;
} iec104_m_sp_na_1_t;

/** @brief M_SP_TB_1 nesnesindeki IOA, deger, kalite ve zaman etiketi. */
typedef struct
{
    uint32_t           ioa;
    bool               value;
    uint8_t            quality;
    iec104_cp56time2a_t timestamp;
} iec104_m_sp_tb_1_t;

/** @brief M_ME_TF_1 nesnesindeki IOA, olcum degeri, kalite ve zaman etiketi. */
typedef struct
{
    uint32_t            ioa;
    float               value;
    uint8_t             quality;    /* QDS bitleri teldeki konumlarinda; 1..3 numarali bitler ayrilmistir. */
    iec104_cp56time2a_t timestamp;
} iec104_m_me_tf_1_t;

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
size_t iec104_asdu_build_m_sp_na_1(const iec104_asdu_header_result_t *header,
                                       const iec104_m_sp_na_1_t *points, size_t point_count,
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
size_t iec104_asdu_build_m_sp_tb_1(const iec104_asdu_header_result_t *header,
                                             const iec104_m_sp_tb_1_t *points, size_t point_count,
                                             uint8_t *asdu, size_t asdu_size);

/**
 * @brief M_ME_TF_1 ASDU'sunu verilen basliktan ve zaman etiketli olcumlerden kodlar.
 * @param[in] header COT, T, SQ, OA ve CA alanlari okunur. Type ID, nesne sayisi ve payload alanlari kullanilmaz.
 * @param[in] values Kodlanacak olcumler. Her olcumun yedi baytlik zaman etiketi ayri yazilir.
 * @param[in] value_count Olcum sayisi. VSQ nesne sayisi bu degerden yazilir.
 * @param[out] asdu Hedef tampon. values ile ortusmemelidir.
 * @param[in] asdu_size Hedef tamponun bayt sayisi.
 * @return Yazilan ASDU bayt sayisi. Hatada 0 doner ve hedef tampona yazilmaz.
 * @note Deger IEEE 754 kisa kayan nokta olarak little-endian yazilir; deger araligi denetlenmez.
 * @note QDS'nin ayrilmis bitleri (0x0E) set ise olcum reddedilir. Zaman durumu VALID ise alanlar dogrulanir,
 *       SOURCE_INVALID ise etiket 00 00 80 00 00 00 00 yazilir, INVALID_FIELDS reddedilir.
 * @note SQ=1 icin IOA'lar ardisik olmalidir; yalniz ilk IOA yazilir. Tek ASDU en fazla SQ=0 ile 16, SQ=1 ile 20
 *       olcum tasir. Butun olcumler dogrulandiktan sonra yazmaya baslanir.
 * @note COT secimi (ornegin 3 kendiliginden) cagirana aittir.
 */
size_t iec104_asdu_build_m_me_tf_1(const iec104_asdu_header_result_t *header,
                                               const iec104_m_me_tf_1_t *values, size_t value_count,
                                               uint8_t *asdu, size_t asdu_size);

/** @brief M_ME_NC_1 nesnesindeki IOA, kisa kayan noktali deger ve QDS. */
typedef struct
{
    uint32_t    ioa;
    float       value;
    uint8_t     quality;    /* QDS bitleri teldeki konumlarinda; 1..3 numarali bitler ayrilmistir. */
} iec104_m_me_nc_1_t;

/**
 * @brief M_ME_NC_1 (zaman etiketsiz kisa kayan noktali olcum) ASDU'sunu kodlar. Istasyon sorgusu yanitinda
 *        kullanilir.
 * @param[in] header COT, T, OA ve CA alanlari okunur. Type ID, nesne sayisi, SQ ve payload alanlari kullanilmaz.
 * @param[in] values Kodlanacak olcumler; her olcum kendi IOA'sini tasir (SQ=0).
 * @param[in] value_count Olcum sayisi; en fazla IEC104_M_ME_NC_1_MAX_VALUES.
 * @param[out] asdu Hedef tampon. values ile ortusmemelidir.
 * @param[in] asdu_size Hedef tamponun bayt sayisi.
 * @return Yazilan ASDU bayt sayisi. Hatada 0 doner ve hedef tampona yazilmaz.
 * @note QDS'nin ayrilmis bitleri (0x0E) set ise veya IOA 24 biti asiyorsa olcum reddedilir. Butun olcumler
 *       dogrulandiktan sonra yazmaya baslanir.
 */
size_t iec104_asdu_build_m_me_nc_1(const iec104_asdu_header_result_t *header, const iec104_m_me_nc_1_t *values,
                                   size_t value_count, uint8_t *asdu, size_t asdu_size);

#endif /* IEC104_ASDU_BUILDER_H */

/*** end of file ***/
