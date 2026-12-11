/*
 * iec104_1.h
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC 104 kutuphanesinin uygulamaya acilan tek arayuzu: baglanti, alim, periyodik tur ve veri gonderimi.
 */

#ifndef IEC104_1_H
#define IEC104_1_H

#include "iec104_asdu_builder.h"
#include "iec104_frame.h"
#include "iec104_session.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Adlandirma: eski libiec104 ile ayni ada sahip islev ve tipler gecici olarak _1 ile biter (iec104_init_1,
 * iec104_data_received_1 ...). Eski API adlarini iec104_station gercekledigi icin ek simdilik kalir; kaldirilmasi
 * ayri bir adlandirma kararidir.
 *
 * Uygulama yalniz bu basligi ve iec104_port.h icindeki portlari kullanir. Alim, komut isleme, sorgu ve
 * baslatma sonu iec104_1.c icindedir; uygulama cagri sirasini bilmek zorunda degildir.
 *
 * Kutuphane tek TCP baglantisini yonetir ve durumu dosya kapsamindadir. Butun islevler ayni baglamdan (uygulamanin
 * IEC 104 sureci) cagrilir; ISR icinden cagrilmaz.
 */

/* Onaysiz gonderilebilecek I cercevesi sayisinin (k) ust siniri; gonderim zamani dizisinin boyu. */
#define IEC104_MAX_K    255U

/** @brief Istasyonun protokol ayarlari. iec104_init_1() ile kopyalanir. */
typedef struct
{
    uint16_t    common_address;     /* CA; 1..65534. */
    uint8_t     originator_address; /* Kutuphanenin kendi gonderdigi ASDU'larin (M_EI, veri) OA'si. */
    uint16_t    k;                  /* 1..IEC104_MAX_K. */
    uint16_t    w;                  /* 1..32767. */
    uint32_t    t1_ms;
    uint32_t    t2_ms;              /* t1_ms'den kisa. */
    uint32_t    t3_ms;              /* 0 baglanti testini kapatir. */
    bool        is_sbo_active;      /* true: execute oncesi select zorunlu. */
    uint32_t    select_timeout_ms;  /* SBO aciksa sifir olamaz. */
    uint32_t    reset_ioa;          /* C_RP_NA_1 icin IOA=0 ile birlikte kabul edilen IOA; 0: yok. */
} iec104_config_1_t;

/**
 * @brief Ayarlari dogrular ve saklar; acik baglanti varsa durumunu siler.
 * @param[in] config Istasyon ayarlari.
 * @return true ayarlar kabul edildi. false ise iec104_open() baglanti acmaz.
 */
bool iec104_init_1(const iec104_config_1_t *config);

/**
 * @brief Yeni TCP baglantisi icin oturumu acar (STOPPED) ve onceki baglantinin durumunu siler.
 * @return true oturum acildi. false ise ayarlar gecersizdir.
 */
bool iec104_open(void);

/**
 * @brief TCP baglantisi kapaninca oturumu, yarim APDU'yu, SBO select kayitlarini ve suren sorguyu siler.
 * @note Ayarlar korunur. Olay bildirmez.
 */
void iec104_close(void);

/**
 * @brief Calisma aninda SBO'yu acar veya kapatir ve select suresini degistirir.
 * @param[in] is_sbo_active true: execute oncesi select zorunlu.
 * @param[in] select_timeout_ms Select ile execute arasindaki en uzun sure; SBO aciksa sifir olamaz.
 * @return true ayar uygulandi. false ise ayarlar gecerli degil (iec104_init_1 basarisiz) veya sure gecersiz;
 *         onceki ayar ve select kayitlari korunur.
 * @note Ayar degisirse bekleyen select kayitlari silinir. Ayni degerlerle cagri kayitlari korur.
 */
bool iec104_set_sbo(bool is_sbo_active, uint32_t select_timeout_ms);

/**
 * @brief TCP'den gelen baytlari isler: APDU'lari toplar, oturumdan gecirir, komutlari yurutur ve yanitlar.
 * @param[in] data Gelen baytlar.
 * @param[in] length Bayt sayisi. Yarim kalan APDU sonraki cagrida tamamlanir.
 * @note Oturum kapaliysa veya bu cagrida kapanirsa kalan baytlar atilir.
 */
void iec104_data_received_1(const uint8_t *data, size_t length);

/**
 * @brief Periyodik tur: zamanlayicilar (t1, t2, t3), bekleyen onaylar, baslatma sonu (M_EI_NA_1) ve suren sorgu.
 * @note Uygulama dongusunde once iec104_data_received_1(), sonra bu islev, en son veri gonderimleri cagrilir.
 */
void iec104_poll_1(void);

/** @brief Veri aktarimi acik mi (STARTDT kabul edildi, STOPDT gelmedi). */
bool iec104_is_link_active_1(void);

/**
 * @brief Oturumun ilk kapanis nedeni.
 * @return Acik oturumda ve baglanti yokken NONE.
 */
iec104_session_close_reason_t iec104_get_close_reason_1(void);

/**
 * @brief Su ana kadar gonderilen son I cercevesinin SCADA onayini izlemeye baslar.
 * @note Uygulama kalici bir kaydin cercevelerini gonderdikten sonra cagirir. Ayni anda tek izleme vardir.
 */
void iec104_track_ack(void);

/**
 * @brief iec104_track_ack() ile izlenen cerceveler SCADA tarafindan onaylandi mi.
 * @return true: izleme baslatilmadan once gonderilen butun I cerceveleri gecerli N(R) ile onaylandi. Sonuc oturum
 *         kapansa da iec104_close() veya yeni iec104_open() cagrisina kadar korunur.
 */
bool iec104_is_tracked_ack_received(void);

/**
 * @brief Su an izleme verisi gonderilebilir mi.
 * @return true: aktarim acik, M_EI_NA_1 gonderildi, bekleyen komut yaniti ve suren sorgu yok.
 * @note Uygulama veriyi okumadan once sorabilir; gonderim islevleri ayni kosulu kendileri de denetler.
 */
bool iec104_can_send_data(void);

/**
 * @brief M_SP_NA_1 (tek nokta) gonderir; diziyi gerekirse birden fazla I cercevesine boler.
 * @param[in] cause Iletim nedeni (ornegin IEC104_FRAME_COT_SPONTANEOUS).
 * @param[in] points Gonderilecek noktalar; IOA'lar ardisik olmak zorunda degildir (SQ=0).
 * @param[in] point_count Nokta sayisi.
 * @return Islenen nokta sayisi. point_count'tan kucukse (pencere dolu, tasima reddetti veya
 *         iec104_can_send_data() false) cagiran kalan noktalari sonraki turda &points[donus] ile yeniden verir.
 * @note Kodlanamayan nokta (IOA 24 biti asiyor, kalitede ayrilmis bit, gecersiz zaman) loglanir, atlanir ve
 *       islenmis sayilir; arkasindaki noktalar gonderilir. Cagiran hicbir durumda ayni indekste takilmaz.
 */
size_t iec104_send_m_sp_na_1(uint8_t cause, const iec104_m_sp_na_1_t *points, size_t point_count);

/**
 * @brief M_SP_TB_1 (zaman etiketli tek nokta) gonderir; diziyi gerekirse birden fazla I cercevesine boler.
 * @param[in] cause Iletim nedeni.
 * @param[in] points Gonderilecek noktalar (SQ=0).
 * @param[in] point_count Nokta sayisi.
 * @return Islenen nokta sayisi; bkz. iec104_send_m_sp_na_1().
 */
size_t iec104_send_m_sp_tb_1(uint8_t cause, const iec104_m_sp_tb_1_t *points, size_t point_count);

/**
 * @brief M_ME_TF_1 (zaman etiketli kisa kayan noktali olcum) gonderir; diziyi gerekirse birden fazla I
 *        cercevesine boler.
 * @param[in] cause Iletim nedeni.
 * @param[in] values Gonderilecek olcumler (SQ=0).
 * @param[in] value_count Olcum sayisi.
 * @return Islenen olcum sayisi; bkz. iec104_send_m_sp_na_1().
 */
size_t iec104_send_m_me_tf_1(uint8_t cause, const iec104_m_me_tf_1_t *values, size_t value_count);

#endif /* IEC104_1_H */

/*** end of file ***/
