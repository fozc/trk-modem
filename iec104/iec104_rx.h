/*
 * iec104_rx.h
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * TCP akimindan gelen IEC 104 APDU'larini RTU alim akisi boyunca isler.
 */

#ifndef IEC104_RX_H
#define IEC104_RX_H

#include "iec104_asdu_command.h"
#include "iec104_frame.h"
#include "iec104_session.h"

#include <stddef.h>
#include <stdint.h>

#define IEC104_RX_MAX_FRAME_LEN IEC104_APDU_MAX_LEN

/** @brief APDU alicisinin bekledigi alan. */
typedef enum
{
    FRAMESTART = 0,
    FRAMELENGTH,
    FRAMEBODY
} iec104_rx_state_t;

/** @brief Alim adiminin sonucu. */
typedef enum
{
    IEC104_RX_INCOMPLETE,
    IEC104_RX_COMPLETE,
    IEC104_RX_INVALID_START,
    IEC104_RX_INVALID_LENGTH,
    IEC104_RX_INVALID_ARGUMENT,
    IEC104_RX_DISCARDED
} iec104_rx_status_t;

/** @brief Bir TCP baglantisina ait APDU tamponu ve alici durumu. */
typedef struct
{
    iec104_rx_state_t state;
    uint8_t           buffer[IEC104_RX_MAX_FRAME_LEN];
    size_t            received_len;
    size_t            expected_len;
} iec104_rx_t;

/** @brief Bir APDU icin alinan bayt sayisi, oturum ve ASDU sonucu. */
typedef struct
{
    size_t                        consumed;
    iec104_rx_status_t            rx_status;
    iec104_session_result_t       session_result;
    iec104_apci_result_t          apci;
    iec104_asdu_header_result_t   asdu_header;
    iec104_asdu_type_t            asdu_type;
    union
    {
        iec104_asdu_single_command_result_t single_command;
        iec104_asdu_interrogation_result_t  interrogation;
        iec104_asdu_test_command_result_t   test_command;
        iec104_asdu_clock_sync_result_t     clock_sync;
        iec104_asdu_reset_process_result_t  reset_process;
    } asdu;
} iec104_rx_result_t;

/**
 * @brief TCP girdisinden en fazla bir APDU toplar ve oturumdan gecirir.
 * @param[in,out] rx TCP akimina ait RX tamponu ve alici durumu. Ilk kullanimda ve her yeni TCP baglantisinda
 *                   cagiran kod sifirlar; aksi halde onceki baglantidan kalan yarim APDU'ya eklenir.
 * @param[in,out] session Basariyla acilmis oturum.
 * @param[in] data TCP girdisinin ilk bayti. length sifirsa NULL olabilir.
 * @param[in] length TCP girdisinin bayt sayisi.
 * @return Bu girdiden tuketilen bayt sayisi ve APDU'nun islem sonucu.
 * @note Ayni TCP parcasinda kalan baytlara data + consumed ile devam edilir.
 *       Kapanis bilgisi yalniz session->state ve session->close_reason alanlarindadir.
 * @note CLOSED durumda girdi RX tamponuna yazilmadan atilir. Sonuc DISCARDED ve consumed=length olur.
 * @note ASDU basligi deger olarak doner. Basliktaki payload adresi RX tamponunu gosterir
 *       ve ayni rx ile yapilacak sonraki alima kadar gecerlidir.
 * @note APDU isledikten sonra iec104_session_send_pending() cagrilir. Bu cagri t1 karari vermez; bekleyen
 *       S onayini, STARTDT/STOPDT/TESTFR onaylarini ve yuvadaki komut yanitini iec104_send_frame() ile
 *       gonderebilir. Turun t1 karari iec104_session_handle_apci() girisinde verilir.
 * @note Kabul edilen I cercevesinden sonra yanit yuvasi hala doluysa ASDU uygulamaya verilmez,
 *       oturum REPLY_OVERLOAD ile kapanir ve asdu_type NONE olur.
 * @note rx veya session NULL ise ya da alici durumu bozuksa consumed sifir olabilir. Cagiran
 *       dongu bu durumda durur; aksi halde ayni girdi tekrar tekrar verilir.
 * @note apci, tamamlanan APDU'nun cozulen kontrol alanidir. Kabul edilen U komutunu (ornegin STOPDT_ACT)
 *       uygulama bu alandan okur. APDU tamamlanmadiysa apci.status INVALID_ARGUMENT olur.
 * @note asdu_type, uygulamaya verilen ASDU'nun Type ID'sidir; ASDU verilmediyse NONE olur. union yalniz
 *       C_SC_NA_1 (single_command), C_IC_NA_1 (interrogation), C_TS_TA_1 (test_command), C_CS_NA_1
 *       (clock_sync) ve C_RP_NA_1 (reset_process) icin doldurulur; uyenin status alani komutun sonucunu
 *       verir. Diger tiplerde yalniz asdu_header kullanilir.
 */
iec104_rx_result_t iec104_rx_process(iec104_rx_t *rx, iec104_session_t *session,
                                              const uint8_t *data, size_t length);

#endif /* IEC104_RX_H */

/*** end of file ***/
