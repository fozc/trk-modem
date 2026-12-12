/*
 * iec104_station.h
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kontrollu istasyonun (RTU) IEC 104 uygulamasi: urunun verisini ve komutlarini iec104 kutuphanesine baglar.
 */

#ifndef IEC104_STATION_H
#define IEC104_STATION_H

#include "iec104_event_log.h"
#include "types.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/* Onay beklenmeden once select icin varsayilan sure (saniye); ayardaki sure 0 ise kullanilir. */
#define IEC104_STATION_SBO_SELECT_TIMEOUT_S    60U

/**
 * @brief Istasyonun urun surecine bildirdigi olaylar.
 *
 * SOCKET_CLOSED'i istasyon uretmez; tasiyici (GSM) urun surecine bildirir.
 */
typedef enum
{
    IEC104_STATION_EVT_SOCKET_CLOSED        = 3,
    IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE = 4, /* Istasyon baglantinin kapatilmasini istiyor. */
    IEC104_STATION_EVT_REBOOT_REQUESTED     = 5, /* C_RP_NA_1 onayi SCADA'ya ulasti; gecikmeli reset tetiklenir. */
    IEC104_STATION_EVT_LINK_ACTIVATED       = 6  /* STARTDT tamamlandi; replay emniyet sayaci baslar. */
} iec104_station_event_t;

/**
 * @brief Yerel protokol kapanis nedeni; iec104_station_reset() veya init'e kadar korunur.
 *
 * Sayisal degerler elog kayitlarinda kullanilir; sira degistirilmemelidir.
 */
typedef enum
{
    IEC104_STATION_CLOSE_NONE = 0,
    IEC104_STATION_CLOSE_ACK_TIMEOUT,
    IEC104_STATION_CLOSE_TESTFR_TIMEOUT,
    IEC104_STATION_CLOSE_REPLY_TIMEOUT,
    IEC104_STATION_CLOSE_INIT_TIMEOUT,
    IEC104_STATION_CLOSE_INVALID_ACK,
    IEC104_STATION_CLOSE_SEQUENCE_ERROR,
    IEC104_STATION_CLOSE_INVALID_FRAME,
    IEC104_STATION_CLOSE_RX_OVERFLOW,
    IEC104_STATION_CLOSE_NOT_STARTED,
    IEC104_STATION_CLOSE_REPLY_OVERLOAD
} iec104_station_close_reason_t;

/**
 * @brief Istasyonun urun surecinden aldigi iki islev.
 */
typedef struct
{
    int  (*send)(const uint8_t *data, uint16_t length); /* Hazir APDU'yu tasiyiciya yazar; 0 basari. */
    void (*on_event)(iec104_station_event_t event);
} iec104_station_io_t;

/**
 * @brief Kalici kaydin isi bittiginde cagrilir; kalici gunluk ilerleyebilir.
 */
typedef void (*iec104_station_record_done_handler_t)(uint16_t record_id);

/**
 * @brief Istasyonu baslatir ve oturumu sifirlar.
 *
 * @param[in] io      Tasima ve olay islevleri; NULL ise gonderim ve bildirim yapilmaz.
 * @param[in] config  Kalici IEC 104 ayari; NULL ise varsayilanlar kullanilir.
 */
void iec104_station_init(const iec104_station_io_t *io, const iec104_config_t *config);

/**
 * @brief Yeni ayari uygular; yalniz oturum kapaliyken kabul edilir.
 *
 * @return Ayar gecerliyse ve uygulandiysa true.
 */
bool iec104_station_set_config(const iec104_config_t *config);

/**
 * @brief SBO'yu ve select suresini oturum acikken de hemen uygular; baglanti, sorgu ve onay izleme etkilenmez.
 *
 * Ayar degisirse bekleyen select kayitlari silinir. SBO kapatildiktan sonra gelen execute select aranmadan
 * uygulanir; SBO acildiktan sonra select'siz execute reddedilir. Ayni degerlerle cagri bekleyen select'i korur.
 *
 * @param[in] is_sbo_active    true: execute oncesi select zorunlu.
 * @param[in] select_timeout_s Select ile execute arasindaki en uzun sure (saniye); 0 ise varsayilan sure.
 *
 * @return Ayar uygulandiysa true; istasyon ayarlari gecerli degilse false.
 */
bool iec104_station_set_sbo(bool is_sbo_active, uint16_t select_timeout_s);

/**
 * @brief Role ve dijital giris IOA haritasini uygular; yalniz oturum kapaliyken kabul edilir.
 *
 * iec104_station_init() haritayi bos birakir. IOA'si 0 olan role veya DIN tanimsizdir: role komutu COT 47 alir,
 * DIN noktasi sorguda ve durum gonderiminde yer almaz, DIN degisim kaydi harita duzeltilene kadar bekler.
 *
 * @return Harita uygulandiysa true. Oturum aciksa, settings NULL ise veya bir IOA 24 biti (0xFFFFFF) asiyorsa
 *         false doner ve onceki harita korunur.
 */
bool iec104_station_set_io_map(const iec104_local_io_config_t *settings);

/**
 * @brief Tasiyicidan gelen baytlari alim tamponuna ekler; isleme iec104_station_poll() icinde yapilir.
 */
void iec104_station_receive(const uint8_t *data, uint16_t length);

/**
 * @brief Her surec turunda cagrilir: alinan baytlar, zamanlayicilar, bekleyen kayit, batarya ve periyodik yayin.
 */
void iec104_station_poll(void);

/**
 * @brief Saniyede bir cagrilir; periyodik yayin araligini sayar.
 */
void iec104_station_tick(void);

/**
 * @brief Soket kapandiginda cagrilir; oturumu ve bekleyen gonderimleri sifirlar.
 */
void iec104_station_reset(void);

/**
 * @brief Oturum acik, kapanis istenmemis ve veri aktarimi (STARTDT) etkinse true.
 */
bool iec104_station_is_link_active(void);

/**
 * @brief Oturumun ilk yerel kapanis nedeni; karsi taraf kapattiysa NONE.
 */
iec104_station_close_reason_t iec104_station_get_close_reason(void);

/**
 * @brief Etkin ayardaki t3 suresi (saniye); bekleyen NVRAM kaydindan etkilenmez.
 */
uint16_t iec104_station_get_t3_timeout(void);

/**
 * @brief Etkin ayardaki dinleme portu; bekleyen NVRAM kaydindan etkilenmez.
 */
uint16_t iec104_station_get_listen_port(void);

/**
 * @brief Dijital giris durumlarini kendiliginden (COT 3) gonderir.
 *
 * @return Gonderildiyse veya gonderilecek veri yoksa true; kapi kapali veya pencere dolu ise false.
 */
bool iec104_station_send_din_states(void);

/**
 * @brief Kullanilan hatlarin RF haberlesme ve acma basarisiz durumlarini kendiliginden (COT 3) gonderir.
 *
 * @return Hepsi gittiyse true. Pencere dolarsa false doner; sonraki cagri kaldigi nesneden surer.
 */
bool iec104_station_send_rf_communication_states(void);

/**
 * @brief Alarm onayi IOA araligi baska bir alanla cakismiyorsa true.
 */
bool iec104_station_is_alarm_ack_range_available(void);

/**
 * @brief Kalici bir kaydi (ariza, alarm, alarm onayi, DIN) gonderir ve SCADA onayini izler.
 *
 * on_done iki durumda cagrilir: kaydin son cercevesini kapsayan SCADA onayi geldiginde, veya kayit yapisal
 * olarak gecersiz oldugu icin hicbir cerceve gonderilmeden atlandiginda (hemen). Atlanan kayit SCADA'ya
 * ulasmamistir; fark yalniz uyari logunda gorunur. Ayni anda tek kayit izlenir.
 *
 * @return Kayit kabul edildiyse true. false: simdi gonderilemedi, hatta hicbir sey gitmedi; cagiran yeniden dener.
 */
bool iec104_station_send_event_record(const iec104_event_record_t *record, uint16_t record_id,
                                      iec104_station_record_done_handler_t on_done);

/**
 * @brief Replay sureci bu islev true dondukce hata saymadan bekler.
 *
 * Onay beklenen kayit varken ve baglanti acik ama gonderim kapisi gecici olarak kapaliyken (suren sorgu,
 * bekleyen komut yaniti, gonderilmemis M_EI_NA_1) true doner. Pencere dolulugu bu kapsamda degildir.
 */
bool iec104_station_is_replay_blocked(void);

#ifdef __cplusplus
}
#endif

#endif /* IEC104_STATION_H */

/*** end of file ***/
