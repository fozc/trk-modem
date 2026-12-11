/*
 * iec104_asdu_command.h
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * RTU'nun aldigi komut ASDU'larinin baslik denetimini ve nesne cozumlemesini tanimlar.
 */

#ifndef IEC104_ASDU_COMMAND_H
#define IEC104_ASDU_COMMAND_H

#include "iec104_frame.h"

#include <stdbool.h>
#include <stdint.h>

/** @brief Komut nesnesi cozumleme durumu. */
typedef enum
{
    IEC104_ASDU_COMMAND_OK,
    IEC104_ASDU_COMMAND_INVALID_ARGUMENT,
    IEC104_ASDU_COMMAND_INVALID_LENGTH,
    IEC104_ASDU_COMMAND_INVALID_IOA
} iec104_asdu_command_status_t;

/** @brief C_IC_NA_1 nesnesindeki IOA ve QOI alanlari. */
typedef struct
{
    iec104_asdu_command_status_t status;
    uint32_t                     ioa;
    uint8_t                      qoi;
} iec104_asdu_interrogation_result_t;

/** @brief C_SC_NA_1 nesnesindeki IOA ve SCO alanlari. */
typedef struct
{
    iec104_asdu_command_status_t status;
    uint32_t                     ioa;
    uint8_t                      qualifier;
    bool                         value;
    bool                         is_select;
    bool                         is_reserved_set;
} iec104_asdu_single_command_result_t;

/** @brief C_TS_TA_1 nesnesindeki IOA alani. TSC ve CP56Time2a yanitta govdeden aynen kopyalanir. */
typedef struct
{
    iec104_asdu_command_status_t status;
    uint32_t                     ioa;
} iec104_asdu_test_command_result_t;

/** @brief C_CS_NA_1 nesnesindeki IOA ve CP56Time2a alanlari. */
typedef struct
{
    iec104_asdu_command_status_t status;
    uint32_t                     ioa;
    iec104_cp56time2a_t          time;
} iec104_asdu_clock_sync_result_t;

/** @brief C_RP_NA_1 nesnesindeki IOA ve QRP alanlari. IOA ve QRP kontrol katmaninda degerlendirilir. */
typedef struct
{
    iec104_asdu_command_status_t status;
    uint32_t                     ioa;
    uint8_t                      qrp;
} iec104_asdu_reset_process_result_t;

/**
 * @brief I cercevesinin yapisal ASDU kosullarini oturumdan once denetler.
 * @param[in] header ASDU basligi cozumleme sonucu.
 * @return true ise baslik oturum islemine uygun, false ise INVALID_FRAME ile kapatilmali.
 * @note Komut tipinde nesne sayisi 1 olmalidir. C_TS_TA_1 icin ayrica SQ=0 ve 12 bayt govde gerekir.
 * @note Bilinmeyen tip ve tipe ozel govde hatalari tip isleme katmanina aittir.
 */
bool iec104_asdu_validate_command_header(const iec104_asdu_header_result_t *header);

/**
 * @brief C_IC_NA_1 nesnesinin IOA ve QOI alanlarini cozer.
 * @param[in] header Komut basligi denetiminden gecmis ASDU basligi. Govde tamponu cagri boyunca okunabilir olmalidir.
 * @return Cozumleme durumu. IOA ve QOI yalniz OK sonucunda gecerlidir.
 * @note Tip veya nesne sayisi uymazsa INVALID_ARGUMENT doner. Tek nesnede iki SQ degeri de ayni govde
 *       duzeniyle okunur.
 * @note COT, desteklenen QOI degerleri ve ASDU yaniti cagirana aittir.
 */
iec104_asdu_interrogation_result_t iec104_asdu_parse_interrogation(const iec104_asdu_header_result_t *header);

/**
 * @brief Tek nesneli C_SC_NA_1 govdesinin IOA ve SCO alanlarini cozer.
 * @param[in] header Komut basligi denetiminden gecmis ASDU basligi. Govde tamponu cagri boyunca okunabilir olmalidir.
 * @return Cozumleme durumu. Diger alanlar yalniz OK sonucunda gecerlidir.
 * @note Tip veya nesne sayisi uymazsa INVALID_ARGUMENT doner. Tek nesnede iki SQ degeri de ayni govde
 *       duzeniyle okunur.
 * @note Ayrilmis SCO biti, QU, COT ve IOA icin uygulama kararini cagiran verir.
 */
iec104_asdu_single_command_result_t iec104_asdu_parse_single_command(const iec104_asdu_header_result_t *header);

/**
 * @brief C_TS_TA_1 govdesinin IOA alanini cozer.
 * @param[in] header Komut basligi denetiminden gecmis ASDU basligi. Govde tamponu cagri boyunca okunabilir olmalidir.
 * @return Cozumleme durumu. IOA 0 degilse INVALID_IOA doner.
 * @note SQ=1 ve 12 bayttan farkli govde iec104_asdu_validate_command_header() icinde oturumdan once
 *       reddedilir; burada yalniz savunma amacli denetlenir. TSC ve zaman alanlari dogrulanmaz.
 */
iec104_asdu_test_command_result_t iec104_asdu_parse_test_command(const iec104_asdu_header_result_t *header);

/**
 * @brief C_CS_NA_1 govdesinin IOA ve CP56Time2a alanlarini cozer.
 * @param[in] header Komut basligi denetiminden gecmis ASDU basligi. Govde tamponu cagri boyunca okunabilir olmalidir.
 * @return Cozumleme durumu. Govde 10 bayt degilse INVALID_LENGTH, IOA 0 degilse INVALID_IOA doner.
 * @note Zamanin gecerliligi ret durumu degildir; time.status alaninda doner ve kontrol katmani degerlendirir.
 */
iec104_asdu_clock_sync_result_t iec104_asdu_parse_clock_sync(const iec104_asdu_header_result_t *header);

/**
 * @brief C_RP_NA_1 govdesinin IOA ve QRP alanlarini cozer.
 * @param[in] header Komut basligi denetiminden gecmis ASDU basligi. Govde tamponu cagri boyunca okunabilir olmalidir.
 * @return Cozumleme durumu. Govde 4 bayt degilse INVALID_LENGTH doner.
 * @note IOA burada denetlenmez: 0 disinda yapilandirilmis reset IOA'si da kabul edildigi icin karar kontrol
 *       katmanindadir. QRP de kontrol katmaninda degerlendirilir.
 */
iec104_asdu_reset_process_result_t iec104_asdu_parse_reset_process(const iec104_asdu_header_result_t *header);

#endif /* IEC104_ASDU_COMMAND_H */

/*** end of file ***/
