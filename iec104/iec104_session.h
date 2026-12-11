/*
 * iec104_session.h
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC 104 oturumunda kontrol isteklerini ve sira numaralarini yonetir.
 */

#ifndef IEC104_SESSION_H
#define IEC104_SESSION_H

#include "iec104_frame.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @brief TCP baglantisindaki veri aktarim durumu.
 * @note Sifir degeri CLOSED'dur. Sifirlanmis ama acilmamis oturum her istegi reddeder.
 *       CLOSED ve NONE nedeni "baglanti yok", CLOSED ve diger nedenler "oturum kapatildi" demektir.
 */
typedef enum
{
    IEC104_SESSION_CLOSED = 0,
    IEC104_SESSION_STOPPED,
    IEC104_SESSION_STARTED,
    IEC104_SESSION_STOPPING
} iec104_session_state_t;

/** @brief Cagiran kodun TCP baglantisini kapatma nedeni. */
typedef enum
{
    IEC104_SESSION_CLOSE_NONE = 0,
    IEC104_SESSION_CLOSE_ACK_TIMEOUT,
    IEC104_SESSION_CLOSE_TESTFR_TIMEOUT,
    IEC104_SESSION_CLOSE_REPLY_TIMEOUT,
    IEC104_SESSION_CLOSE_INVALID_ACK,
    IEC104_SESSION_CLOSE_SEQUENCE_ERROR,
    IEC104_SESSION_CLOSE_INVALID_FRAME,
    IEC104_SESSION_CLOSE_NOT_STARTED,
    IEC104_SESSION_CLOSE_REPLY_OVERLOAD,
    IEC104_SESSION_CLOSE_INIT_TIMEOUT    /* M_EI_NA_1 t1 icinde gonderilemedi; karari iec104_1.c verir. */
} iec104_session_close_reason_t;

/** @brief APCI cercevesinin kabul sonucu. */
typedef enum
{
    IEC104_SESSION_REJECTED = 0,
    IEC104_SESSION_ACCEPTED
} iec104_session_result_t;

/** @brief Uygulamanin oturum acilirken verdigi ve oturum boyunca degismeyen ayarlar. */
typedef struct
{
    uint16_t    k;                  /**< Onaysiz gonderilebilecek en fazla I cercevesi, 1-32767. */
    uint16_t    w;                  /**< S onayi gondermeden alinabilecek en fazla I cercevesi, 1-32767. */
    uint32_t    t1_ms;              /**< Gonderilen cercevenin onayi icin bekleme suresi. */
    uint32_t    t2_ms;              /**< Alinan I cercevesinin onayini geciktirme suresi, t1_ms'den kisa. */
    uint32_t    t3_ms;              /**< Bosluk testi suresi. Sifir bosluk testini kapatir. */
    uint32_t    *send_times_ms;     /**< En az k yuvali gonderim zamani dizisi. Oturum boyunca gecerli kalir. */
    size_t      send_time_capacity; /**< send_times_ms dizisinin yuva sayisi. */
} iec104_session_config_t;

/** @brief Bir TCP baglantisinin oturum durumu. */
typedef struct
{
    iec104_session_config_t       config;                   /**< open() ile kopyalanan ayarlar. */
    iec104_session_state_t        state;                    /**< Veri aktarim durumu. */
    iec104_session_close_reason_t close_reason;             /**< Ilk kapanis nedeni; acik oturumda NONE. */
    bool                          should_send_startdt_con;  /**< STARTDT_ACT alindi, STARTDT_CON gonderilecek. */
    bool                          should_send_testfr_con;   /**< TESTFR_ACT alindi, TESTFR_CON gonderilecek. */
    bool                          is_waiting_testfr_con;    /**< Oturum TESTFR_ACT gonderdi, TESTFR_CON bekliyor. */
    uint16_t                      send_sequence;            /**< V(S): sonraki gonderilecek I icin N(S). */
    uint16_t                      oldest_unacked_sequence;  /**< Karsi tarafin henuz onaylamadigi en eski N(S). */
    uint16_t                      receive_sequence;         /**< V(R): beklenen sonraki N(S) degeri. */
    uint16_t                      unacked_rx_count;         /**< S veya I ile henuz onaylanmamis alinan I sayisi. */
    uint32_t                      last_rx_ms;               /**< Son kabul edilen APDU zamani; t3 buradan sayilir. */
    uint32_t                      testfr_sent_ms;           /**< Oturumun TESTFR_ACT gonderdigi zaman. */
    uint32_t                      first_unacked_rx_ms;      /**< Onaylanmamis ilk I cercevesinin alindigi zaman. */
    uint32_t                      u_reply_pending_since_ms; /**< U yanitinin beklemeye basladigi zaman. */
    size_t                        oldest_send_time_index;   /**< send_times_ms halkasinda en eski onaysiz I yuvasi. */
    uint8_t                       reply_asdu[IEC104_ASDU_MAX_LEN]; /**< Henuz gonderilemeyen komut yaniti. */
    size_t                        reply_len;                /**< Yuvadaki yanitin boyu; sifirsa yuva bostur. */
    bool                          should_send_act_term;     /**< ACT_CON gidince ayni kare ACT_TERM olarak gidecek. */
    uint32_t                      reply_pending_since_ms;   /**< Yuvadaki yanitin beklemeye basladigi zaman. */
    bool                          is_tracking_ack;          /**< tracked_sequence icin onay bekleniyor. */
    uint16_t                      tracked_sequence;         /**< Izlenen son I cercevesinden sonraki N(S). */
    bool                          is_tracked_ack_received;  /**< Izlenen cerceveyi kapsayan N(R) alindi. */
} iec104_session_t;

/**
 * @brief Yeni TCP baglantisi icin yapilandirmayi denetler, oturumu STOPPED acar ve t3 suresini baslatir.
 * @param[in,out] session Oturum nesnesi. Basarida tum alanlari yeniden yazilir.
 * @param[in] config Uygulamanin ayarlari. Oturuma kopyalanir.
 * @return true oturum acildi. false ise yapilandirma gecersizdir.
 * @note Gecersiz yapilandirmada yalniz durum CLOSED olur. Onceki kapanis nedeni ve sayaclar
 *       okunabilir kalir, boylece eski baglantinin oturumu yanlislikla acik kalmaz.
 * @note TCP akiminin APDU alim durumunu cagiran kod (iec104_open()) ayrica sifirlar.
 */
bool iec104_session_open(iec104_session_t *session, const iec104_session_config_t *config);

/**
 * @brief Oturumu CLOSED durumuna alir ve ilk kapanma nedenini saklar.
 * @param[in,out] session Kapatilacak oturum.
 * @param[in] reason Kapanis nedeni. NONE bir kapanis baslatmaz.
 * @note TCP baglantisini cagiran kod kapatir. Yeni baglanti icin session_open() kullanilir.
 */
void iec104_session_close(iec104_session_t *session, iec104_session_close_reason_t reason);

/**
 * @brief APCI kontrol istegini veya I/S sira numaralarini isler.
 * @param[in,out] session Basariyla acilmis oturum nesnesi.
 * @param[in] apci Alinan APDU'nun cozumleme sonucu.
 * @return ACCEPTED veya REJECTED. Kapanis bilgisi session->state ve close_reason alanlarindadir.
 * @note Onay beklerken gelen ayni tipteki istekler bekleyen onayi paylasir.
 * @note STOPPING durumunda daha once gonderilen I cercevelerinin S onaylari kabul edilir.
 * @note Suresi dolan oturum cerceveyi islemeden CLOSED durumuna gecer.
 * @pre Ayni oturuma tek baglamdan erisilir. ISR icinden cagrilmaz.
 */
iec104_session_result_t iec104_session_handle_apci(iec104_session_t *session, const iec104_apci_result_t *apci);

/**
 * @brief Bekleyen U yanitlarini, komut yanitini, S onayini (w veya t2) ve STOPDT_CON'u gonderir.
 * @param[in,out] session Guncellenecek oturum. CLOSED ise hicbir sey gonderilmez.
 * @note t1 karari vermez; alim turunda karar handle_apci girisinde verilir. Kutuphane girisi (iec104_1.c) APDU'dan
 *       sonra bu islevi cagirir. Veri gelmediginde zamanlayicilar icin iec104_session_poll() kullanilir.
 * @pre Ayni oturuma tek baglamdan erisilir. ISR icinden cagrilmaz.
 */
void iec104_session_send_pending(iec104_session_t *session);

/**
 * @brief Periyodik tur: t1 kararini verir, bekleyen cerceveleri gonderir ve t3 baglanti testini isler.
 * @param[in,out] session Guncellenecek oturum.
 * @note Uygulama dongusunde once poll, sonra iec104_session_send_asdu() cagrilir; send_asdu t1 denetlemez.
 * @note Aktarim STARTDT_CON kabul edilince baslar. Kabul edilmeyen onay bekler.
 * @note STOPDT_CON iki yondeki I cercevesi onaylari tamamlaninca gonderime verilir.
 * @note CLOSED durumunda TCP baglantisini cagiran kod kapatir.
 * @pre Ayni oturuma tek baglamdan erisilir. ISR icinden cagrilmaz.
 */
void iec104_session_poll(iec104_session_t *session);

/**
 * @brief Su ana kadar gonderilen son I cercevesinin onayini izlemeye baslar.
 * @param[in,out] session Oturum nesnesi.
 * @note Ayni anda tek izleme vardir; yeni cagri oncekinin yerini alir. Onaysiz I cercevesi yoksa izleme hemen
 *       tamamlanir. Sonuc iec104_session_is_tracked_ack_received() ile okunur ve oturum kapansa da korunur; boylece
 *       ayni TCP parcasinda onaydan sonra gelen kapanis teslim bilgisini silmez.
 * @pre Ayni oturuma tek baglamdan erisilir. ISR icinden cagrilmaz.
 */
void iec104_session_track_ack(iec104_session_t *session);

/**
 * @brief Izlenen I cercevesini kapsayan gecerli N(R) alindi mi.
 * @param[in] session Oturum nesnesi.
 * @return true: iec104_session_track_ack() cagrisindan onceki butun I cerceveleri karsi tarafca onaylandi.
 */
bool iec104_session_is_tracked_ack_received(const iec104_session_t *session);

/**
 * @brief Hazir ASDU'yu I biciminde tasimaya sunar.
 * @param[in,out] session Aktarimi baslamis ve gonderim penceresi ayarlanmis oturum.
 * @param[in] asdu Kodlanmis ASDU.
 * @param[in] asdu_len ASDU'nun bayt sayisi.
 * @return true I cercevesinin tamami kabul edildi, false gonderime alinmadi.
 * @note Tasima kabul edince gonderim sira numarasi ilerler ve bekleyen alim onayi tamamlanir.
 * @note Pencere ve zaman dizisi ayarlari iec104_session_open() icinde denetlenir.
 * @pre Ayni oturuma tek baglamdan erisilir. ISR icinden cagrilmaz.
 */
bool iec104_session_send_asdu(iec104_session_t *session, const uint8_t *asdu, size_t asdu_len);

/**
 * @brief Komut yanitini (ACT_CON veya olumsuz yanit) gonderir; gonderilemezse oturumun tek yanit yuvasinda saklar.
 * @param[in,out] session Aktarimi baslamis oturum.
 * @param[in] asdu Kodlanmis yanit ASDU'su.
 * @param[in] asdu_len ASDU'nun bayt sayisi.
 * @param[in] should_send_act_term true ise ACT_CON TX'e kabul edilince ayni kare ACT_TERM olarak gonderilir.
 *            Yalniz olumlu ACT_CON (COT=7, P/N=0) icin gecerlidir.
 * @return true yanit TX'e kabul edildi veya oturum ASDU'yu yuvasina kopyalayip sorumlulugunu aldi.
 *         Cagiran bu donusten sonra kaynak tamponu yeniden kullanabilir.
 *         false ise yanit alinmadi: arguman gecersiz, aktarim baslamamis veya yuva dolu.
 * @note Yuva doluyken yeni yanit oturumu REPLY_OVERLOAD ile kapatir.
 * @note Yuvadaki yanit yalniz STARTED durumunda denenir. t1 icinde gonderilemezse oturum
 *       REPLY_TIMEOUT ile kapanir; sure ACT_CON kabul edilince ACT_TERM icin yeniden baslar.
 * @note Yuva doluyken iec104_session_send_asdu() olay gondermez; komut yaniti olaylardan once gider.
 * @pre Ayni oturuma tek baglamdan erisilir. ISR icinden cagrilmaz.
 */
bool iec104_session_send_reply(iec104_session_t *session, const uint8_t *asdu, size_t asdu_len,
                               bool should_send_act_term);

#endif /* IEC104_SESSION_H */

/*** end of file ***/

