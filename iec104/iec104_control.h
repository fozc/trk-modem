/*
 * iec104_control.h
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kabul edilen komut ASDU'larinda ret sirasini uygular, tek komutu yurutur ve yanitini gonderir.
 */

#ifndef IEC104_CONTROL_H
#define IEC104_CONTROL_H

#include "iec104_rx.h"
#include "iec104_session.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Ayni anda etkin olabilecek SBO secimi sayisi; eski urunde iki role bagimsiz secilebiliyordu. */
#define IEC104_CONTROL_SELECTION_COUNT    2U

/** @brief Kontrol katmaninin istasyon ve SBO ayarlari. */
typedef struct
{
    uint16_t    station_address;        /* CA; 0 ve 65535 kabul edilmez. */
    bool        is_sbo_active;          /* true: execute oncesi select zorunlu. */
    uint32_t    select_timeout_ms;      /* Select ile execute arasindaki en uzun sure. */
    uint32_t    reset_ioa;              /* C_RP_NA_1 icin IOA=0 ile birlikte kabul edilen urune ozel IOA; 0: yok. */
} iec104_control_config_t;

/** @brief C_SC_NA_1 select (S/E=1) ile kaydedilen, ayni IOA'ya gelecek execute'u (S/E=0) bekleyen SBO secimi. */
typedef struct
{
    bool        is_selected;
    bool        value;
    uint8_t     originator_address;
    uint32_t    ioa;
    uint32_t    selected_at_ms;
} iec104_control_selection_t;

/** @brief Kutuphanenin yuruttugu genel veya grup sorgusunun asamasi. */
typedef enum
{
    IEC104_INTERROGATION_IDLE = 0,
    IEC104_INTERROGATION_CONFIRM,       /* Olumlu ACT_CON TX'e kabul edilmeyi bekliyor. */
    IEC104_INTERROGATION_DATA,          /* Veri ASDU'lari index sirasiyla gonderiliyor. */
    IEC104_INTERROGATION_TERMINATE      /* ACT_TERM (olumlu veya olumsuz) TX'e kabul edilmeyi bekliyor. */
} iec104_interrogation_stage_t;

/** @brief Kabul edilen sorgunun durumu. Yanitlar ve veri ASDU'lari bu degerlerle kurulur. */
typedef struct
{
    iec104_interrogation_stage_t    stage;
    uint8_t                         qoi;                    /* 20..36; veri ASDU'larinin COT'u. */
    uint8_t                         originator_address;     /* Sorgudan alinan OA. */
    bool                            is_test;                /* Sorgunun T biti; ACT_CON ve ACT_TERM'de korunur. */
    bool                            is_negative_term;       /* Veri portu ERROR dondurduyse ACT_TERM olumsuzdur. */
    size_t                          index;                  /* Siradaki veri ASDU'su. */
} iec104_control_interrogation_t;

/** @brief Kontrol katmaninin ayarlari, SBO secimleri ve sorgu durumu. */
typedef struct
{
    iec104_control_config_t         config;
    iec104_control_selection_t      selection[IEC104_CONTROL_SELECTION_COUNT];
    iec104_control_interrogation_t  interrogation;
} iec104_control_t;

/** @brief Bir alim sonucunun kontrol katmanindaki sonucu. */
typedef enum
{
    IEC104_CONTROL_IGNORED = 0,
    IEC104_CONTROL_REPLIED,
    IEC104_CONTROL_REPLY_FAILED,
    IEC104_CONTROL_INTERROGATION_STARTED,
    IEC104_CONTROL_RESET_REQUEST
} iec104_control_status_t;

/** @brief Kontrol sonucu ve komutun uygulamaya verilip verilmedigi. */
typedef struct
{
    iec104_control_status_t status;
    bool                    is_command_executed;    /* Tek komut iec104_execute_single_command() ile kabul edildi. */
} iec104_control_result_t;

/**
 * @brief Kontrol ayarlarini dogrular, kopyalar ve role secimlerini temizler.
 * @param[out] control Kontrol nesnesi.
 * @param[in] config Istasyon ve SBO ayarlari.
 * @return true ayarlar kabul edildi. false ise kontrol sifirlanir ve hicbir komut islenmez.
 * @note Istasyon adresi 1..65534 olmalidir. SBO aciksa select_timeout_ms sifir olamaz. reset_ioa en fazla
 *       IEC104_IOA_MAX olabilir.
 *       SBO kapaliyken sure kullanilmaz. Tek komut IOA'larini uygulamanin portu belirler.
 */
bool iec104_control_init(iec104_control_t *control, const iec104_control_config_t *config);

/**
 * @brief Calisma aninda SBO'yu acar veya kapatir ve select suresini degistirir.
 * @param[in,out] control Basariyla init edilmis kontrol nesnesi.
 * @param[in] is_sbo_active true: execute oncesi select zorunlu.
 * @param[in] select_timeout_ms Select ile execute arasindaki en uzun sure; SBO aciksa sifir olamaz.
 * @return true ayar uygulandi. false ise control NULL, init edilmemis veya ayar gecersizdir; onceki ayar ve
 *         SBO secimleri korunur, kontrol calismaya devam eder.
 * @note Ayar degisirse bekleyen SBO secimleri silinir; onceki moddan kalan select yeni moddaki execute ile
 *       eslesmez. Ayni degerlerle cagri secimleri korur. Istasyon adresi ve reset_ioa degismez.
 * @pre iec104_control_process() ile ayni baglamdan cagrilir; ayar yazimi ile secimlerin silinmesi arasina
 *      execute girmemelidir. ISR icinden cagrilmaz.
 */
bool iec104_control_set_sbo(iec104_control_t *control, bool is_sbo_active, uint32_t select_timeout_ms);

/**
 * @brief Yeni TCP baglantisinda onceki baglantidan kalan SBO secimlerini ve sorguyu temizler.
 * @param[in,out] control Kontrol nesnesi.
 * @note STOPDT_ACT ve iec104_control_set_sbo() yalniz SBO secimlerini temizler; sorguya dokunmaz.
 */
void iec104_control_reset(iec104_control_t *control);

/**
 * @brief Kabul edilen sorguyu bir adim ilerletir: ACT_CON, veri ASDU'lari ve ACT_TERM.
 * @param[in,out] control Basariyla init edilmis kontrol nesnesi.
 * @param[in,out] session Sorgunun geldigi oturum.
 * @note Oturum CLOSED ise sorgu temizlenir. Aktarim STARTED degilse (STOPDT) veya yanit yuvasi doluysa asama
 *       ve index korunur, veri portu cagrilmaz; sorgu STARTDT sonrasinda kaldigi yerden surer.
 * @note TX bir adimi kabul etmezse ayni adim sonraki cagrida tekrar denenir; index yalniz gonderim kabul
 *       edilince ilerler. ACT_TERM yalniz son veri gonderildikten sonra gider. Veri portu ERROR dondururse
 *       olumsuz ACT_TERM, TX kabul edene kadar tekrar denenir.
 * @note Uygulama bu islevi iec104_session_poll() ve iec104_rx_process() donuslerinde, oturum isleminden
 *       sonra cagirir; boylece bekleyen komut yaniti sorgu cercevelerinden once gider.
 * @pre iec104_control_process() ile ayni baglamdan cagrilir. ISR icinden cagrilmaz.
 */
void iec104_control_poll(iec104_control_t *control, iec104_session_t *session);

/**
 * @brief Sorgu suruyor mu.
 * @param[in] control Kontrol nesnesi.
 * @return true sorgu IDLE disindaki bir asamada. NULL ise false.
 * @note Eski urunle ayni kural: sorgu surerken uygulama kendiliginden olaylari bekletir.
 */
bool iec104_control_is_interrogation_active(const iec104_control_t *control);

/**
 * @brief iec104_rx_process() sonucunu kontrol katmaninda isler.
 * @param[in,out] control Basariyla init edilmis kontrol nesnesi.
 * @param[in,out] session Sonucu ureten oturum. Yanitlar iec104_session_send_reply() ile gonderilir.
 * @param[in] received Ayni oturumun iec104_rx_process() sonucu. Govde RX tamponunu gosterir.
 * @pre Ayni rx ile bir sonraki iec104_rx_process() cagrisindan once cagrilir; komut govdesi bu cagrida RX
 *      tamponundan cozulur.
 * @return IGNORED: islenecek komut yok. REPLIED: yanit TX'e verildi veya yuvaya alindi.
 *         REPLY_FAILED: yanit gonderilemedi. INTERROGATION_STARTED: sorgu kabul edildi, kutuphane yurutuyor;
 *         ACT_CON'un TX'e ulastigini gostermez.
 *         RESET_REQUEST: C_RP_NA_1 QRP=1 icin olumlu ACT_CON oturuma kabul edildi.
 * @note Kabul edilen STOPDT_ACT, STOPDT_CON beklenmeden SBO secimlerini temizler; sorgu duraklar.
 * @note asdu_type NONE ise (ornegin dolu yuva nedeniyle REPLY_OVERLOAD) tek komut portu cagrilmaz.
 * @note Oturum alim ile bu cagri arasinda kapandiysa sonuc IGNORED olur; komut islenmez, yanit denenmez.
 * @note Ret sirasi: tip (44), CA (46), govde boyu (44), COT ACT degil (45), T veya P/N (olumsuz ACT_CON),
 *       IOA (47). Tek komutta IOA adimi iec104_is_single_command_supported() ile select ve execute icin sorulur.
 * @note Her alim sonucunda, komut tasimasa da, suresi dolan SBO secimleri silinir.
 * @note SBO secimleri IOA'ya gore tutulur. Ayni IOA'nin secimi guncellenir, suresi dolmus yer yeniden
 *       kullanilir. IEC104_CONTROL_SELECTION_COUNT etkin secim varken baska IOA'ya gelen select olumsuz
 *       ACT_CON alir ve mevcut secimler korunur.
 * @note REPLY_FAILED ve is_command_executed=true birlikte donerse komut uygulamaya verilmistir. Uygulama ayni
 *       execute'u tekrar denememelidir; secim tuketildigi icin tekrar olumsuz ACT_CON alir.
 * @note RESET_REQUEST sonrasinda uygulama istegi ayni TCP baglantisi icin saklar ve reseti olumlu ACT_CON TX'e
 *       kabul edilince baslatir. Kural: bu donusten hemen sonra ve her iec104_session_poll() ile
 *       iec104_rx_process() donusunde, yeni ASDU bu isleve verilmeden once, session->reply_len sifirsa istek
 *       bir kez tuketilir; degilse ve oturum CLOSED ise istek silinir. Reset beklerken uygulama
 *       iec104_session_send_reply() islevini baska bir yoldan cagirmamalidir; yuvayi yalniz bu islev
 *       doldurursa baska bir yanit karar verilmeden yuvaya giremez. Fiziksel reset uygulamaya aittir.
 * @note C_IC_NA_1: QOI 20..36 disinda, port desteklemiyorsa veya bir sorgu surerken gelen sorgu olumsuz ACT_CON
 *       alir (yanit yuvasindan). Kabul edilen sorgunun ACT_CON'u yuvaya girmez; iec104_control_poll() ile
 *       gonderilir ve ayni cagride bir kez denenir. Veri iec104_build_interrogation_asdu() portundan gelir.
 * @note Basariyla init edilmemis kontrol hicbir sonucu islemez ve IGNORED dondurur.
 */
iec104_control_result_t iec104_control_process(iec104_control_t *control, iec104_session_t *session,
                                               const iec104_rx_result_t *received);

#endif /* IEC104_CONTROL_H */

/*** end of file ***/
