/*
 * iec104_asdu_measured_value.h
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * M_ME_TF_1 (zaman etiketli kisa kayan noktali olcum) nesnelerinin kodlama arayuzunu tanimlar.
 */

#ifndef IEC104_ASDU_MEASURED_VALUE_H
#define IEC104_ASDU_MEASURED_VALUE_H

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

/* SQ=0 ile tek ASDU'ya sigan olcum sayisi: govde 243 bayt; olcum IOA[3] + deger[4] + QDS[1] + CP56Time2a[7]. */
#define IEC104_M_ME_TF_1_MAX_VALUES    ((IEC104_ASDU_MAX_LEN - IEC104_ASDU_HEADER_LEN) / \
                                        (IEC104_IOA_LEN + 4U + 1U + IEC104_CP56TIME2A_LEN))

/** @brief M_ME_TF_1 nesnesindeki IOA, olcum degeri, kalite ve zaman etiketi. */
typedef struct
{
    uint32_t            ioa;
    float               value;
    uint8_t             quality;    /* QDS bitleri teldeki konumlarinda; 1..3 numarali bitler ayrilmistir. */
    iec104_cp56time2a_t timestamp;
} iec104_timed_measured_float_t;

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
size_t iec104_asdu_build_timed_measured_floats(const iec104_asdu_header_result_t *header,
                                               const iec104_timed_measured_float_t *values, size_t value_count,
                                               uint8_t *asdu, size_t asdu_size);

#endif /* IEC104_ASDU_MEASURED_VALUE_H */

/*** end of file ***/
