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
#define IEC104_FRAME_START_BYTE    0x68U
#define IEC104_APDU_PREFIX_LEN     2U
#define IEC104_CONTROL_LEN         4U
#define IEC104_APCI_LEN            (IEC104_APDU_PREFIX_LEN + IEC104_CONTROL_LEN)
#define IEC104_APDU_MAX_LEN        255U
#define IEC104_ASDU_HEADER_LEN     6U
#define IEC104_ASDU_MAX_LEN        (IEC104_APDU_MAX_LEN - IEC104_APCI_LEN)
#define IEC104_S_FORMAT_CODE       0x01U
#define IEC104_IOA_LEN             3U
#define IEC104_IOA_MAX             0xFFFFFFU
#define IEC104_CP56TIME2A_LEN      7U

/* ASDU basligindaki COT baytinin yeri ve bitleri: neden[0..5], P/N[6], T[7]. */
#define IEC104_ASDU_COT_OFFSET     2U
#define IEC104_COT_CAUSE_MASK      0x3FU
#define IEC104_COT_NEGATIVE_BIT    0x40U
#define IEC104_COT_TEST_BIT        0x80U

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

/**
 * @brief ASDU tip tanimlayicilari (Type ID); IEC 60870-5-101/104. Liste ve aciklamalar eski urunun
 *        iec104_data_types.h dosyasindan alinmistir.
 * @note NONE (256) teldeki 0..255 araliginin disindadir ve uygulamaya ASDU verilmedigini belirtir. Telden
 *       gelen Type ID 0 standartta tanimsizdir; diger listede olmayan tipler gibi COT=44 ile reddedilir.
 */
typedef enum
{
    IEC104_ASDU_TYPE_M_SP_NA_1 = 1,    /* single-point information */
    IEC104_ASDU_TYPE_M_SP_TA_1 = 2,    /* single-point information with time tag */
    IEC104_ASDU_TYPE_M_DP_NA_1 = 3,    /* double-point information */
    IEC104_ASDU_TYPE_M_DP_TA_1 = 4,    /* double-point information with time tag */
    IEC104_ASDU_TYPE_M_ST_NA_1 = 5,    /* step position information */
    IEC104_ASDU_TYPE_M_ST_TA_1 = 6,    /* step position information with time tag */
    IEC104_ASDU_TYPE_M_BO_NA_1 = 7,    /* bitstring of 32 bits */
    IEC104_ASDU_TYPE_M_BO_TA_1 = 8,    /* bitstring of 32 bits with time tag */
    IEC104_ASDU_TYPE_M_ME_NA_1 = 9,    /* measured value, normalized value */
    IEC104_ASDU_TYPE_M_ME_TA_1 = 10,   /* measured value, normalized value with time tag */
    IEC104_ASDU_TYPE_M_ME_NB_1 = 11,   /* measured value, scaled value */
    IEC104_ASDU_TYPE_M_ME_TB_1 = 12,   /* measured value, scaled value with time tag */
    IEC104_ASDU_TYPE_M_ME_NC_1 = 13,   /* measured value, short floating point number */
    IEC104_ASDU_TYPE_M_ME_TC_1 = 14,   /* measured value, short floating point number with time tag */
    IEC104_ASDU_TYPE_M_IT_NA_1 = 15,   /* integrated totals */
    IEC104_ASDU_TYPE_M_IT_TA_1 = 16,   /* integrated totals with time tag */
    IEC104_ASDU_TYPE_M_PS_NA_1 = 20,   /* packed single-point information with status change detection */
    IEC104_ASDU_TYPE_M_ME_ND_1 = 21,   /* measured value, normalized value without quality descriptor */
    IEC104_ASDU_TYPE_M_SP_TB_1 = 30,   /* single-point information with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_DP_TB_1 = 31,   /* double-point information with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_ST_TB_1 = 32,   /* step position information with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_BO_TB_1 = 33,   /* bitstring of 32 bit with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_ME_TD_1 = 34,   /* measured value, normalized value with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_ME_TE_1 = 35,   /* measured value, scaled value with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_ME_TF_1 = 36,   /* measured value, short floating point number with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_IT_TB_1 = 37,   /* integrated totals with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_EP_TD_1 = 38,   /* event of protection equipment with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_EP_TE_1 = 39,   /* packed start events of protection equipment with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_EP_TF_1 = 40,   /* packed output circuit information of protection equipment with time tag
                                          CP56Time2a */
    IEC104_ASDU_TYPE_S_IT_TC_1 = 41,   /* integrated totals containing time tagged security statistics */
    IEC104_ASDU_TYPE_C_SC_NA_1 = 45,   /* single command */
    IEC104_ASDU_TYPE_C_DC_NA_1 = 46,   /* double command */
    IEC104_ASDU_TYPE_C_RC_NA_1 = 47,   /* regulating step command */
    IEC104_ASDU_TYPE_C_SE_NA_1 = 48,   /* set point command, normalized value */
    IEC104_ASDU_TYPE_C_SE_NB_1 = 49,   /* set point command, scaled value */
    IEC104_ASDU_TYPE_C_SE_NC_1 = 50,   /* set point command, short floating point number */
    IEC104_ASDU_TYPE_C_BO_NA_1 = 51,   /* bitstring of 32 bits */
    IEC104_ASDU_TYPE_C_SC_TA_1 = 58,   /* single command with time tag CP56Time2a */
    IEC104_ASDU_TYPE_C_DC_TA_1 = 59,   /* double command with time tag CP56Time2a */
    IEC104_ASDU_TYPE_C_RC_TA_1 = 60,   /* regulating step command with time tag CP56Time2a */
    IEC104_ASDU_TYPE_C_SE_TA_1 = 61,   /* set point command, normalized value with time tag CP56Time2a */
    IEC104_ASDU_TYPE_C_SE_TB_1 = 62,   /* set point command, scaled value with time tag CP56Time2a */
    IEC104_ASDU_TYPE_C_SE_TC_1 = 63,   /* set point command, short floating-point number with time tag CP56Time2a */
    IEC104_ASDU_TYPE_C_BO_TA_1 = 64,   /* bitstring of 32 bits with time tag CP56Time2a */
    IEC104_ASDU_TYPE_M_EI_NA_1 = 70,   /* end of initialization */
    IEC104_ASDU_TYPE_S_CH_NA_1 = 81,   /* authentication challenge */
    IEC104_ASDU_TYPE_S_RP_NA_1 = 82,   /* authentication reply */
    IEC104_ASDU_TYPE_S_AR_NA_1 = 83,   /* aggressive mode authentication request session key status request */
    IEC104_ASDU_TYPE_S_KR_NA_1 = 84,   /* session key status request */
    IEC104_ASDU_TYPE_S_KS_NA_1 = 85,   /* session key status */
    IEC104_ASDU_TYPE_S_KC_NA_1 = 86,   /* session key change */
    IEC104_ASDU_TYPE_S_ER_NA_1 = 87,   /* authentication error */
    IEC104_ASDU_TYPE_S_US_NA_1 = 90,   /* user status change */
    IEC104_ASDU_TYPE_S_UQ_NA_1 = 91,   /* update key change request */
    IEC104_ASDU_TYPE_S_UR_NA_1 = 92,   /* update key change reply */
    IEC104_ASDU_TYPE_S_UK_NA_1 = 93,   /* update key change symmetric */
    IEC104_ASDU_TYPE_S_UA_NA_1 = 94,   /* update key change asymmetric */
    IEC104_ASDU_TYPE_S_UC_NA_1 = 95,   /* update key change confirmation */
    IEC104_ASDU_TYPE_C_IC_NA_1 = 100,  /* interrogation command */
    IEC104_ASDU_TYPE_C_CI_NA_1 = 101,  /* counter interrogation command */
    IEC104_ASDU_TYPE_C_RD_NA_1 = 102,  /* read command */
    IEC104_ASDU_TYPE_C_CS_NA_1 = 103,  /* clock synchronization command */
    IEC104_ASDU_TYPE_C_TS_NA_1 = 104,  /* test command */
    IEC104_ASDU_TYPE_C_RP_NA_1 = 105,  /* reset process command */
    IEC104_ASDU_TYPE_C_TS_TA_1 = 107,  /* test command with time tag CP56Time2a */
    IEC104_ASDU_TYPE_P_ME_NA_1 = 110,  /* parameter of measured value, normalized value */
    IEC104_ASDU_TYPE_P_ME_NB_1 = 111,  /* parameter of measured value, scaled value */
    IEC104_ASDU_TYPE_P_ME_NC_1 = 112,  /* parameter of measured value, short floating-point number */
    IEC104_ASDU_TYPE_P_AC_NA_1 = 113,  /* parameter activation */
    IEC104_ASDU_TYPE_F_FR_NA_1 = 120,  /* file ready */
    IEC104_ASDU_TYPE_F_SR_NA_1 = 121,  /* section ready */
    IEC104_ASDU_TYPE_F_SC_NA_1 = 122,  /* call directory, select file, call file, call section */
    IEC104_ASDU_TYPE_F_LS_NA_1 = 123,  /* last section, last segment */
    IEC104_ASDU_TYPE_F_AF_NA_1 = 124,  /* ack file, ack section */
    IEC104_ASDU_TYPE_F_SG_NA_1 = 125,  /* segment */
    IEC104_ASDU_TYPE_F_DR_TA_1 = 126,  /* directory */
    IEC104_ASDU_TYPE_F_SC_NB_1 = 127,  /* Query Log - Request archive file */
    IEC104_ASDU_TYPE_NONE      = 256   /* Tel araligi disinda; alim sonucunda ASDU yok */
} iec104_asdu_type_t;

/**
 * @brief Iletim nedeni (COT) degerleri; IEC 60870-5-101 bolum 7.2.3.
 * @note Kodlayici 0..63 araligindaki tanimsiz degerleri de oldugu gibi yazar.
 */
typedef enum
{
    IEC104_FRAME_COT_SPONTANEOUS          = 3U,
    IEC104_FRAME_COT_INITIALIZED          = 4U,
    IEC104_FRAME_COT_ACT                  = 6U,
    IEC104_FRAME_COT_ACT_CON              = 7U,
    IEC104_FRAME_COT_DEACT                = 8U,
    IEC104_FRAME_COT_ACT_TERM             = 10U,
    IEC104_FRAME_COT_INTERROGATED_STATION = 20U,
    IEC104_FRAME_COT_UNKNOWN_TYPE         = 44U,
    IEC104_FRAME_COT_UNKNOWN_CAUSE        = 45U,
    IEC104_FRAME_COT_UNKNOWN_CA           = 46U,
    IEC104_FRAME_COT_UNKNOWN_IOA          = 47U
} iec104_frame_cot_t;

/**
 * @brief C_IC_NA_1 QOI degerleri (IEC 60870-5-101 7.2.6.22). Veri ASDU'larinin COT'u QOI'nin kendisidir.
 * @note 0 kullanilmaz, 1..19 ve 37..63 ayrilmistir, 64..255 ozel kullanimdir. Hangi grubun desteklendigine
 *       uygulama iec104_is_interrogation_supported() ile karar verir.
 */
typedef enum
{
    IEC104_FRAME_QOI_STATION  = 20U,
    IEC104_FRAME_QOI_GROUP_1  = 21U,
    IEC104_FRAME_QOI_GROUP_2  = 22U,
    IEC104_FRAME_QOI_GROUP_3  = 23U,
    IEC104_FRAME_QOI_GROUP_4  = 24U,
    IEC104_FRAME_QOI_GROUP_5  = 25U,
    IEC104_FRAME_QOI_GROUP_6  = 26U,
    IEC104_FRAME_QOI_GROUP_7  = 27U,
    IEC104_FRAME_QOI_GROUP_8  = 28U,
    IEC104_FRAME_QOI_GROUP_9  = 29U,
    IEC104_FRAME_QOI_GROUP_10 = 30U,
    IEC104_FRAME_QOI_GROUP_11 = 31U,
    IEC104_FRAME_QOI_GROUP_12 = 32U,
    IEC104_FRAME_QOI_GROUP_13 = 33U,
    IEC104_FRAME_QOI_GROUP_14 = 34U,
    IEC104_FRAME_QOI_GROUP_15 = 35U,
    IEC104_FRAME_QOI_GROUP_16 = 36U
} iec104_frame_qoi_t;

/** @brief CP56Time2a zaman etiketinin dogrulama durumu. */
typedef enum
{
    IEC104_CP56TIME2A_VALID,
    IEC104_CP56TIME2A_SOURCE_INVALID,
    IEC104_CP56TIME2A_INVALID_FIELDS
} iec104_cp56time2a_status_t;

/**
 * @brief CP56Time2a zaman etiketinin cozulmus alanlari; IEC 60870-5-101 bolum 7.2.6.18.
 * @note milliseconds dakika icindeki degerdir (0..59999). year, teldeki iki basamakli yildir (2000-2099).
 */
typedef struct
{
    iec104_cp56time2a_status_t status;
    uint16_t                   milliseconds;
    uint8_t                    minute;
    uint8_t                    hour;
    uint8_t                    day;
    uint8_t                    day_of_week;
    uint8_t                    month;
    uint8_t                    year;
    bool                       summer_time;
} iec104_cp56time2a_t;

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
 * @brief ASDU basligini verilen alanlardan kodlar ve govdeyi arkasina kopyalar.
 * @param[in]  header    Kodlanacak alanlar; govde payload ve payload_len alanlarindan okunur.
 *                       status alani kullanilmaz.
 * @param[out] asdu      Hedef tampon; govdenin kaynak tamponuyla cakismamalidir.
 * @param[in]  asdu_size Hedef tamponun bayt sayisi.
 * @param[out] asdu_len  Yazilan ASDU boyu.
 * @return Basarida true. Bir isaretci NULL ise, cause 63'u asarsa, object_count 1..127 disindaysa
 *         veya ASDU hedef tampona ya da 249 bayta sigmazsa false; bu durumda tampona yazilmaz.
 * @note Yanitin COT, P/N ve CA degerlerine cagiran karar verir. Cozulen istek basligi
 *       kopyalanip bu alanlari degistirilerek ayni govdeyle geri gonderilebilir.
 */
bool iec104_frame_build_asdu(const iec104_asdu_header_result_t *header, uint8_t *asdu, size_t asdu_size,
                             size_t *asdu_len);

/**
 * @brief Yedi baytlik CP56Time2a alanini cozer ve dogrular.
 * @param[in] data En az IEC104_CP56TIME2A_LEN bayt okunabilir kaynak.
 * @return Cozulen alanlar. IV=1 ise SOURCE_INVALID, takvim alanlari gecersizse INVALID_FIELDS, aksi halde VALID.
 * @note Ayrilmis bitler okunmaz.
 */
iec104_cp56time2a_t iec104_frame_parse_cp56time2a(const uint8_t *data);

/**
 * @brief CP56Time2a takvim alanlarini dogrular; status alani kullanilmaz.
 * @param[in] timestamp Dogrulanacak zaman. NULL olmamalidir.
 * @return Alanlar araliktaysa ve gun ayin gun sayisini asmiyorsa true.
 * @note Artik yil, 2000-2099 araliginda dorde bolunebilen yil olarak alinir.
 */
bool iec104_frame_is_cp56time2a_valid(const iec104_cp56time2a_t *timestamp);

/**
 * @brief CP56Time2a alanini yedi bayta yazar.
 * @param[in] timestamp Yazilacak zaman. VALID ise alanlar onceden dogrulanmis olmalidir.
 * @param[out] data En az IEC104_CP56TIME2A_LEN bayt yazilabilir hedef.
 * @note SOURCE_INVALID ise giris alanlari kullanilmaz ve 00 00 80 00 00 00 00 yazilir (eski urunle ayni).
 */
void iec104_frame_write_cp56time2a(const iec104_cp56time2a_t *timestamp, uint8_t *data);

/**
 * @brief Bilgi nesnesi adresini (IOA) uc bayttan, dusuk anlamli bayt once okur.
 * @param[in] bytes En az IEC104_IOA_LEN bayt okunabilir kaynak.
 * @return 24 bitlik IOA.
 */
static inline uint32_t iec104_frame_read_ioa(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8U) | ((uint32_t)bytes[2] << 16U);
}

/**
 * @brief Bilgi nesnesi adresini (IOA) uc bayta, dusuk anlamli bayt once yazar.
 * @param[out] bytes En az IEC104_IOA_LEN bayt yazilabilir hedef.
 * @param[in]  ioa   Yazilacak IOA; 24 bitin ustundeki bitler atilir.
 */
static inline void iec104_frame_write_ioa(uint8_t *bytes, uint32_t ioa)
{
    bytes[0] = (uint8_t)(ioa & 0xFFU);
    bytes[1] = (uint8_t)((ioa >> 8U) & 0xFFU);
    bytes[2] = (uint8_t)((ioa >> 16U) & 0xFFU);
}

#endif /* IEC104_FRAME_H */

/*** end of file ***/
