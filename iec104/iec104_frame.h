/*
 * iec104_frame.h
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC 104 APDU tel sabitlerini, APCI kontrol alanini ve ASDU basligini tanimlar.
 */

#ifndef IEC104_FRAME_H
#define IEC104_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * APDU tel duzeni (IEC 60870-5-104 bolum 5): baslangic[1] uzunluk[1] kontrol[4] ASDU[0..249].
 * Uzunluk alani kontrol alanini ve ASDU'yu sayar; baslangic ve uzunluk baytlarini saymaz.
 */
#define IEC104_START_BYTE         0x68U
#define IEC104_APDU_PREFIX_LEN    2U
#define IEC104_CONTROL_LEN        4U
#define IEC104_APCI_LEN           (IEC104_APDU_PREFIX_LEN + IEC104_CONTROL_LEN)
#define IEC104_APDU_MAX_LEN       255U
#define IEC104_ASDU_HEADER_LEN    6U
#define IEC104_ASDU_MAX_LEN       (IEC104_APDU_MAX_LEN - IEC104_APCI_LEN)
#define IEC104_S_FORMAT_CODE      0x01U
#define IEC104_IOA_LEN            3U

/** @brief APCI cozumleme durumu. */
typedef enum
{
    IEC104_APCI_OK,
    IEC104_APCI_INVALID_ARGUMENT,
    IEC104_APCI_INVALID_LENGTH,
    IEC104_APCI_INVALID_CONTROL
} iec104_apci_status_t;

/** @brief Kontrol alaninin I, S veya U bicimi. */
typedef enum
{
    IEC104_APCI_I,
    IEC104_APCI_S,
    IEC104_APCI_U
} iec104_apci_format_t;

/** @brief U bicimindeki kontrol komutlari; deger kontrol alaninin ilk baytidir. */
typedef enum
{
    IEC104_U_STARTDT_ACT = 0x07U,
    IEC104_U_STARTDT_CON = 0x0BU,
    IEC104_U_STOPDT_ACT  = 0x13U,
    IEC104_U_STOPDT_CON  = 0x23U,
    IEC104_U_TESTFR_ACT  = 0x43U,
    IEC104_U_TESTFR_CON  = 0x83U
} iec104_u_command_t;

/** @brief APCI cozumleme sonucu ve kontrol alani degerleri. */
typedef struct
{
    iec104_apci_status_t status;
    iec104_apci_format_t format;
    uint16_t             send_sequence;
    uint16_t             receive_sequence;
    iec104_u_command_t   u_command;
} iec104_apci_result_t;

/**
 * @brief Tam APDU'yu I, S veya U bicimi olarak dogrular ve kontrol alanini cozer.
 * @param[in] apdu Baslangic bayti alici tarafindan dogrulanmis APDU.
 * @param[in] apdu_len Baslangic ve uzunluk baytlari dahil toplam boy.
 * @return Cozumleme durumu. Diger sonuc alanlari yalniz IEC104_APCI_OK ile gecerlidir.
 * @note send_sequence I biciminde, receive_sequence I ve S bicimlerinde,
 *       u_command U biciminde okunur. Islev ASDU icerigini ve oturum durumunu islemez.
 */
iec104_apci_result_t iec104_frame_parse_apci(const uint8_t *apdu, size_t apdu_len);

/** @brief ASDU basligi cozumleme durumu. */
typedef enum
{
    IEC104_ASDU_HEADER_OK,
    IEC104_ASDU_HEADER_INVALID_ARGUMENT,
    IEC104_ASDU_HEADER_INVALID_LENGTH,
    IEC104_ASDU_HEADER_INVALID_COUNT
} iec104_asdu_header_status_t;

/** @brief ASDU basliginin alanlari ve ayni tampondaki govdenin konumu. */
typedef struct
{
    iec104_asdu_header_status_t status;
    uint8_t                    type_id;
    uint8_t                    object_count;
    bool                       is_sequence;
    uint8_t                    cause;
    bool                       is_test;
    bool                       is_negative;
    uint8_t                    originator_address;
    uint16_t                   common_address;
    const uint8_t              *payload;
    size_t                     payload_len;
} iec104_asdu_header_result_t;

/**
 * @brief I cercevesinden ayrilan ASDU'nun ilk alti baytini cozer.
 * @param[in] asdu ASDU'nun ilk bayti. APCI baytlari bu girdiye dahil degildir.
 * @param[in] asdu_len ASDU'nun toplam bayt sayisi.
 * @return Cozumleme durumu. Diger alanlar yalniz IEC104_ASDU_HEADER_OK ile gecerlidir.
 * @note payload giris tamponunu gosterir. Giris tamponu yeniden kullanilmadan okunmalidir.
 * @note Bilgi nesnelerinin boyu ve icerigi, ASDU tipini isleyen katmanda dogrulanir.
 */
iec104_asdu_header_result_t iec104_frame_parse_asdu_header(const uint8_t *asdu, size_t asdu_len);

/**
 * @brief Bilgi nesnesi adresini (IOA) uc bayttan, dusuk anlamli bayt once okur.
 * @param[in] bytes En az IEC104_IOA_LEN bayt okunabilir kaynak.
 * @return 24 bitlik IOA.
 */
static inline uint32_t iec104_frame_read_ioa(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8U) | ((uint32_t)bytes[2] << 16U);
}

#endif /* IEC104_FRAME_H */

/*** end of file ***/
