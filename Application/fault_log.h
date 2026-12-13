/*
 * fault_log.h
 *
 *  Created on: Feb 21, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */

#ifndef FAULT_LOG_H_
#define FAULT_LOG_H_

#include <stdint.h>
#include "types.h"

/* BOLATeX BQ-10 sequence classification lives in rf_faults.c.
 * A phase-list entry count is not a feeder-level opening count. */
typedef enum
{
    /* RF 3 after 6; exclude sequences ending in 100/101/117. */
    FAULT_LOG_TYPE_TEMPORARY = 0,
    /* RF 1/7; 100/101 only without 1/7; 117 has no assigned feeder. */
    FAULT_LOG_TYPE_PERMANENT = 1
}fault_log_type_t;

typedef struct
{
    cp56time2a_t    tm;                 /* Ariza zamani. */
    float           fault_current;
    uint32_t        fault_duration_ms;
    struct
    {
        uint8_t feeder : 3;                 /* 0: Fider 1, 6: Fider 7 */
        uint8_t phase : 2;                  /* 0: L1, 1: L2, 2: L3 */
        uint8_t nominal_current_status : 1; /* RF: 1 = yuk akimi var */
        uint8_t power_status : 1;           /* 0: Kapali, 1: Acik */
        uint8_t type : 1;                   /* 0: Gecici, 1: Kalici */
    } __attribute__((packed)) info;
}__attribute__((packed)) fault_log_t;

/* Kayit CRC'si yoktur: gecmis libnvram blok CRC'si, olay gunlugu kendi kayit
 * CRC'si ile korunur. Kayit ici CRC, dis CRC'yi kayit degisimine kor yapiyordu
 * (F24). */
_Static_assert(sizeof(fault_log_t) == 16U, "fault record must be 16 bytes");
_Static_assert(offsetof(fault_log_t, fault_duration_ms) == 11U,
               "fault duration must follow timestamp and current");
_Static_assert(offsetof(fault_log_t, info) == 15U, "fault info must be the last byte");

/* fault_current alani 0.1 A cozunurlukle (x10) saklanir; amper cinsinden
 * okumanin tek erisim noktasi - olcegi bilen yer yalnizca burasi olsun. */
static inline float fault_log_current_amps(const fault_log_t *log)
{
    return log->fault_current / 10.0f;
}

/* Yazma tarafiyla simetri: amper cinsinden degeri kayda cevirir. Olcek
 * sabitleri (x10, /10) yalnizca bu iki inline icinde yasamalidir. */
static inline void fault_log_set_current_amps(fault_log_t *log, float amps)
{
    log->fault_current = amps * 10.0f;
}

/**
 * @brief Yedi fiderin gecmisini Flash'tan RAM'e yukler ve shell komutunu kaydeder.
 */
void fault_log_init(void);

/** @brief Tum fiderleri shell kanalina yazar. */
void fault_log_dump(void);

/** @brief Tum fiderlerin gecmisini varsayilana (bos) dondurur. */
void fault_log_clear(void);

/**
 * @brief Kaydi ilgili fider/faz/tur listesine ekler ve hemen kalicilastirir.
 *
 * Kaydin zaman damgasi degistirilmez.
 *
 * @param[in] record  Eklenecek kayit; feeder, phase ve type alanlari listeyi secer.
 *
 * @return Kayit Flash'ta kalici ve RAM'de ise true. false ise RAM degismez;
 *         belirsiz yazimda blok yeniden yuklenene kadar kilitli kalir.
 */
bool fault_log_add(const fault_log_t *record);

/* Listede tutulan kayit sayisi (en fazla 15). */
uint8_t fault_log_get_temp_count(uint8_t feeder_id, uint8_t phase_id);
uint8_t fault_log_get_perm_count(uint8_t feeder_id, uint8_t phase_id);

/* n. en yeni kaydi okur (n=0 en yeni). n aralik disindaysa veya kaydin
 * fider/faz/tur alani listeyle uyusmuyorsa false doner. */
bool fault_log_read_nth(uint8_t feeder_id, uint8_t phase_id, fault_log_type_t type, uint8_t n, fault_log_t *log);

#endif /* FAULT_LOG_H_ */

/*** end of file ***/
