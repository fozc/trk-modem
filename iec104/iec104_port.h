/*
 * iec104_port.h
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC 104 kutuphanesinin tasima, zaman, komut, saat, sorgu ve olay portlarini tanimlar. Komut portlarinin adi
 * isledikleri Type ID'yi tasir (ornegin C_SC_NA_1 icin iec104_execute_c_sc_na_1).
 */

#ifndef IEC104_PORT_H
#define IEC104_PORT_H

#include "iec104_frame.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @brief Butun bir APDU'yu tasimaya sunar. Bu islevi uygulamanin portu saglar.
 * @param[in,out] tx_context Oturumun porta verdigi tasima baglami.
 * @param[in] frame Gonderilecek APDU'nun ilk bayti. Adres cagri boyunca gecerlidir.
 * @param[in] frame_len APDU'nun toplam bayt sayisi.
 * @return true APDU'nun tamami sirayla gonderime kabul edildi, false sifir bayt kabul edildi.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
bool iec104_send_frame(void *tx_context, const uint8_t *frame, size_t frame_len);

/**
 * @brief Acilistan beri gecen sureyi monoton milisaniye sayaci olarak okur (uptime).
 * @return 32 bitlik milisaniye sayaci. UINT32_MAX sonrasinda (yaklasik 49,7 gun) sifira doner.
 * @note Yalniz t1/t2/t3, SBO suresi gibi gecen sure olcumleri icindir; tarih-saat yerine kullanilmaz.
 *       Islevi uygulamanin portu saglar. RTC ayarlari sayaci etkilemez.
 */
uint32_t iec104_get_uptime_ms(void);

/**
 * @brief C_SC_NA_1 (tek komut): IOA'nin bu istasyonda tanimli ve su an izinli olup olmadigini sorar.
 *        Bu islevi uygulamanin portu saglar.
 * @param[in] ioa Komuttaki bilgi nesnesi adresi.
 * @return true komut islenebilir, false komut IOA hatasi (COT=47) ile reddedilir.
 * @note Kontrol katmani bu islevi select ve execute icin her komutta cagirir. Select'ten sonra izin
 *       kalkarsa execute de reddedilir ve iec104_execute_c_sc_na_1() cagrilmaz.
 * @note IOA'nin role, dijital cikis veya baska bir islem olduguna uygulama karar verir. Uygulama burada
 *       yapilandirilmis IOA'larin cakismadigini da denetler.
 */
bool iec104_is_c_sc_na_1_supported(uint32_t ioa);

/**
 * @brief C_SC_NA_1 (tek komut): komutu uygular. Bu islevi uygulamanin portu saglar.
 * @param[in] ioa iec104_is_c_sc_na_1_supported() ile kabul edilmis IOA.
 * @param[in] value Komut degeri (SCS): true 1, false 0.
 * @return true uygulama komutu kabul etti; ACT_CON ve ACT_TERM gonderilir. false ise olumsuz ACT_CON gider.
 * @note true, fiziksel islemin tamamlandigini dogrulamaz.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
bool iec104_execute_c_sc_na_1(uint32_t ioa, bool value);

/**
 * @brief RTC'den guncel tarih-saati CP56Time2a alanlari olarak okur. Bu islevi uygulamanin portu saglar.
 * @return Guncel zaman. RTC ayarlanmamis veya gecersizse status SOURCE_INVALID olur; bu durumda kodlayici
 *         zaman etiketini IV=1 ile yazar.
 * @note Zaman etiketli izleme verisi (ornegin M_SP_TB_1) ve sorgu yanitlari icindir. Gecen sure olcumu
 *       icin iec104_get_uptime_ms() kullanilir.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
iec104_cp56time2a_t iec104_get_clock(void);

/**
 * @brief Saati C_CS_NA_1 ile gelen zamana ayarlar. Bu islevi uygulamanin portu saglar.
 * @param[in] time Takvim olarak dogrulanmis zaman; status her zaman VALID'dir.
 * @return true saat ayarlandi, olumlu ACT_CON gider. false ise olumsuz ACT_CON gider.
 * @note IV=1 veya hatali takvim alaninda kontrol katmani bu islevi cagirmaz. Urun kurallari (ornegin
 *       2026 alt siniri) ve son esitleme kaydi uygulamaya aittir.
 * @note Yanit istekteki govdeyi aynen tasir; uygulamanin yanittaki zamani degistirmesi ertelenmistir.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
bool iec104_set_clock(const iec104_cp56time2a_t *time);

/**
 * @brief Istasyon veya grup sorgusunun bu urunde desteklenip desteklenmedigini bildirir. Bu islevi uygulamanin
 *        portu saglar.
 * @param[in] qoi IEC104_FRAME_QOI_STATION..IEC104_FRAME_QOI_GROUP_16 araligindaki QOI.
 * @return true sorgu kabul edilir. false ise sorgu olumsuz ACT_CON alir.
 * @note Kutuphane on tanimli grup listesi tutmaz. Standart aralik disindaki QOI bu isleve sorulmadan reddedilir.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
bool iec104_is_interrogation_supported(uint8_t qoi);

/** @brief Sorgu verisi portunun sonucu. */
typedef enum
{
    IEC104_INTERROGATION_DATA_OK = 0,   /* ASDU kodlandi; asdu_len gecerli. */
    IEC104_INTERROGATION_DATA_END,      /* Bu QOI icin gonderilecek veri kalmadi. */
    IEC104_INTERROGATION_DATA_ERROR     /* ASDU kurulamadi; sorgu olumsuz ACT_TERM ile biter. */
} iec104_interrogation_data_status_t;

/** @brief Sorgu verisi portuna verilen istek: hangi sorgunun kacinci veri ASDU'su ve hangi baslikla. */
typedef struct
{
    uint8_t                     qoi;                /* IEC104_FRAME_QOI_STATION..IEC104_FRAME_QOI_GROUP_16 */
    size_t                      asdu_index;         /* Bu sorgudaki veri ASDU sirasi, 0'dan baslar. */
    iec104_asdu_header_result_t response_header;    /* COT, OA ve CA hazir. */
} iec104_interrogation_request_t;

/**
 * @brief C_IC_NA_1 (genel/grup sorgusu): sorgunun asdu_index sirasindaki veri ASDU'sunu kodlar. Bu islevi
 *        uygulamanin portu saglar.
 * @param[in] request qoi veri kumesini, asdu_index kumedeki paketi secer. response_header'da COT (sorgu
 *                    yaniti, QOI ile ayni sayi), OA (sorgudan) ve CA (istasyon adresi) hazirdir. Port basligin
 *                    yerel kopyasinda SQ'yu secer; Type ID'yi kodlayici yazar, nesne sayisi kodlayiciya verilen
 *                    nokta sayisindan yazilir.
 * @param[out] asdu Hedef tampon.
 * @param[in] asdu_size Hedef tamponun boyu.
 * @param[out] asdu_len OK ile yazilan ASDU boyu.
 * @return OK, END veya ERROR.
 * @note ASDU sira numarasina gore uretilir; cagri kaydi tuketmez. Gonderim kabul edilmezse ayni qoi ve
 *       asdu_index tekrar istenir. SIZE_MAX sirasindaki ASDU gonderildikten sonra sorgu olumsuz ACT_TERM ile
 *       biter; sira sifira donmez.
 * @note Aktarim durmusken (STOPDT) veya yanit yuvasi doluyken cagrilmaz.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
iec104_interrogation_data_status_t iec104_build_interrogation_asdu(const iec104_interrogation_request_t *request,
                                                                   uint8_t *asdu, size_t asdu_size,
                                                                   size_t *asdu_len);

/** @brief Kutuphanenin uygulamaya bildirdigi olaylar. */
typedef enum
{
    IEC104_PORT_EVENT_LINK_STARTED = 0,     /* STARTDT kabul edildi, veri aktarimi basladi. */
    IEC104_PORT_EVENT_RESET_CONFIRMED,      /* C_RP_NA_1 olumlu ACT_CON gonderildi; fiziksel reset uygulamanindir. */
    IEC104_PORT_EVENT_CLOSED                /* Oturum kapandi; neden iec104_get_close_reason_1() ile okunur. */
} iec104_port_event_t;

/**
 * @brief Baglanti olayini uygulamaya bildirir. Bu islevi uygulamanin portu saglar.
 * @param[in] event Olay. LINK_STARTED her STARTDT kabulunde, RESET_CONFIRMED kabul edilen her reset komutunda,
 *                  CLOSED her TCP baglantisinda en fazla bir kez gelir.
 * @note CLOSED sonrasinda TCP baglantisini uygulama kapatir ve iec104_close() cagirir.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
void iec104_handle_event(iec104_port_event_t event);

#endif /* IEC104_PORT_H */

/*** end of file ***/

