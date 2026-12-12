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

/*
 * Zorunlu portlar: iec104_send_frame() ve iec104_get_uptime_ms(). Varsayilanlari yoktur; uygulama saglamazsa
 * baglama (link) hatasi olusur.
 *
 * Istege bagli portlar: digerlerinin hepsi. iec104_port.c bunlar icin zayif (weak) varsayilan tanim verir; varsayilan
 * hicbir komut tipini, IOA'yi ve sorguyu desteklemez, saati ayarlamaz, veri uretmez. Uygulama ayni adla kendi
 * islevini yazdiginda varsayilanin yerini alir. Zayif tanim yalniz ELF hedefinde etkindir; baska nesne biciminde
 * iec104_port.c, portlarini kendisi yazan uygulamayla birlikte derlenmez.
 */

/**
 * @brief Butun bir APDU'yu tasimaya sunar. Bu islevi uygulamanin portu saglar.
 * @param[in] frame Gonderilecek APDU'nun ilk bayti. Adres cagri boyunca gecerlidir.
 * @param[in] frame_len APDU'nun toplam bayt sayisi.
 * @return true APDU'nun tamami sirayla gonderime kabul edildi, false sifir bayt kabul edildi.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
bool iec104_send_frame(const uint8_t *frame, size_t frame_len);

/**
 * @brief Acilistan beri gecen sureyi monoton milisaniye sayaci olarak okur (uptime).
 * @return 32 bitlik milisaniye sayaci. UINT32_MAX sonrasinda (yaklasik 49,7 gun) sifira doner.
 * @note Yalniz t1/t2/t3, SBO suresi gibi gecen sure olcumleri icindir; tarih-saat yerine kullanilmaz.
 *       Islevi uygulamanin portu saglar. RTC ayarlari sayaci etkilemez.
 */
uint32_t iec104_get_uptime_ms(void);

/**
 * @brief Kontrol yonundeki bir komut tipinin bu urunde desteklenip desteklenmedigini bildirir.
 * @param[in] type_id Komutun tip numarasi (IEC104_ASDU_TYPE_C_SC_NA_1, _C_IC_NA_1, _C_CS_NA_1, _C_RP_NA_1,
 *                    _C_TS_TA_1).
 * @return true tip islenir. false ise komut bilinmeyen tip (COT=44) ile reddedilir.
 * @note Yalniz kutuphanenin isleyebildigi tipler sorulur; kutuphanenin tanimadigi tip sorulmadan COT=44 alir.
 *       Tipin protokol kurallari (govde boyu, CA, COT, IOA, SBO, yanit) kutuphanededir; uygulama yalniz urunun
 *       o tipi kullanip kullanmadigini soyler.
 * @note Varsayilan: hicbir tip desteklenmez.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
bool iec104_is_type_supported(uint8_t type_id);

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
 * @brief C_RP_NA_1 (reset process): bu IOA ile gelen genel reset isteginin kabul edilip edilmeyecegini sorar.
 * @param[in] ioa Komuttaki bilgi nesnesi adresi (0 dahil).
 * @return true istek kabul edilir, olumlu ACT_CON gider. false ise olumsuz ACT_CON gider (COT=47 degil).
 * @note Bu islev reseti uygulamaz. Olumlu ACT_CON gonderildikten sonra IEC104_PORT_EVENT_RESET_CONFIRMED
 *       olayi gelir; fiziksel reset o olayda uygulanir. Genel reset disindaki QRP degerleri bu isleve sorulmadan
 *       reddedilir.
 * @note Varsayilan: hicbir reset istegi kabul edilmez.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
bool iec104_is_c_rp_na_1_supported(uint32_t ioa);

/**
 * @brief Istasyon veya grup sorgusunun bu urunde desteklenip desteklenmedigini bildirir. Bu islevi uygulamanin
 *        portu saglar.
 * @param[in] qoi IEC104_FRAME_QOI_STATION..IEC104_FRAME_QOI_GROUP_16 araligindaki QOI.
 * @return true sorgu kabul edilir. false ise sorgu olumsuz ACT_CON alir.
 * @note Kutuphane on tanimli grup listesi tutmaz. Standart aralik disindaki QOI bu isleve sorulmadan reddedilir.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
bool iec104_is_interrogation_supported(uint8_t qoi);

/**
 * @brief Bir sorguda veya yayinda istenebilecek en fazla veri kumesi sayisi.
 * @note Veri portlari data_index 0..IEC104_MAX_DATA_SET_COUNT-1 icin kume verebilir; bu sinirda END donmeyen
 *       port hatali sayilir. Sinir, hic END donmeyen veya surekli bos kume veren portun turu kilitlemesini onler.
 */
#define IEC104_MAX_DATA_SET_COUNT    256U

/** @brief Veri portlarinin (sorgu ve yayin) sonucu. */
typedef enum
{
    IEC104_DATA_OK = 0,   /* Veri kumesi dolduruldu; bos olabilir. */
    IEC104_DATA_END,      /* Gonderilecek veri kumesi kalmadi. */
    IEC104_DATA_ERROR     /* Veri okunamadi; sorgu olumsuz ACT_TERM ile, yayin IEC104_PUBLISH_ERROR ile biter. */
} iec104_data_status_t;

/**
 * @brief Veri portunun sectigi veri kumesi: ayni tipte nesnelerden olusan bir dizi.
 * @note Dizi uygulamanin bellegindedir ve portun bir sonraki cagrisina kadar gecerli kalir.
 */
typedef struct
{
    uint8_t      type_id;       /* IEC104_ASDU_TYPE_M_SP_NA_1, _M_SP_TB_1, _M_ME_NC_1 veya _M_ME_TF_1 */
    const void  *objects;       /* Tipe gore iec104_m_sp_na_1_t, _m_sp_tb_1_t, _m_me_nc_1_t veya _m_me_tf_1_t dizisi. */
    size_t       object_count;  /* Dizideki nesne sayisi; tek ASDU'ya sigmasi gerekmez. 0: bu kumede veri yok. */
} iec104_data_set_t;

/**
 * @brief C_IC_NA_1 (genel/grup sorgusu): sorgunun data_index sirasindaki veri kumesini secer. Bu islevi
 *        uygulamanin portu saglar.
 * @param[in] qoi Veri kumelerini secen sorgu niteleyicisi (IEC104_FRAME_QOI_STATION..IEC104_FRAME_QOI_GROUP_16).
 * @param[in] data_index Bu sorgudaki veri kumesi sirasi, 0'dan baslar.
 * @param[out] data OK ile doldurulan tip, dizi ve nesne sayisi.
 * @return OK, END veya ERROR.
 * @note Uygulama yalniz veriyi secer. Basligi (sorgu yaniti COT'u, sorgunun OA'si, istasyon CA'si) kutuphane
 *       yazar; diziyi kodlar ve gerekirse birden fazla I cercevesine boler. Kodlanamayan nesne loglanir ve
 *       atlanir.
 * @note Cagri kaydi tuketmez. Pencere dolarsa ayni qoi ve data_index tekrar istenir ve kutuphane kaldigi
 *       nesneden surdurur; bu yuzden ayni data_index icin nesnelerin sirasi ve sayisi degismemelidir.
 * @note OK ile object_count 0 ise kume atlanir ve siradaki data_index istenir; sorgu END gelince biter.
 *       Nesne bildirip NULL dizi veren veya gonderilmeyen tip bildiren kume ERROR sayilir.
 *       data_index IEC104_MAX_DATA_SET_COUNT oldugunda END donmeyen port da ERROR sayilir.
 * @note Aktarim durmusken (STOPDT) veya yanit yuvasi doluyken cagrilmaz.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
iec104_data_status_t iec104_get_interrogation_data(uint8_t qoi, size_t data_index, iec104_data_set_t *data);

/**
 * @brief iec104_publish() ile yurutulen yayinin data_index sirasindaki veri kumesini secer. Bu islevi
 *        uygulamanin portu saglar.
 * @param[in] publish_id Yayini secen kimlik; degerlerini ve anlamini uygulama belirler.
 * @param[in] data_index Bu yayindaki veri kumesi sirasi, 0'dan baslar.
 * @param[out] data OK ile doldurulan tip, dizi ve nesne sayisi.
 * @return OK, END veya ERROR.
 * @note Sozlesme iec104_get_interrogation_data() ile aynidir: cagri veriyi tuketmez; pencere dolarsa ayni
 *       publish_id ve data_index tekrar istenir, bu yuzden nesnelerin sirasi ve sayisi degismemelidir. Bos kume
 *       atlanir. Islev yalniz veriyi secer; sayac, bayrak gibi baska durumu degistirmez.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
iec104_data_status_t iec104_get_publish_data(uint8_t publish_id, size_t data_index, iec104_data_set_t *data);

/** @brief Kutuphanenin uygulamaya bildirdigi olaylar. */
typedef enum
{
    IEC104_PORT_EVENT_LINK_STARTED = 0,     /* STARTDT kabul edildi, veri aktarimi basladi. */
    IEC104_PORT_EVENT_RESET_CONFIRMED,      /* C_RP_NA_1 olumlu ACT_CON gonderildi; fiziksel reset uygulamanindir. */
    IEC104_PORT_EVENT_CLOSED                /* Oturum kapandi; neden iec104_get_close_reason() ile okunur. */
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

