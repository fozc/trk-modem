/*
 * test_iec104_golden_vectors.c
 *
 *  Created on: Oct 25, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Uretim istasyonu (iec104_station.c) ve yeni IEC 104 kutuphanesi uzerinden tam tel cercevesi regresyon testleri.
 * Beklenen baytlar elle yazilmis IEC 104/IEEE 754 vektorleridir, kodlayici ciktisi degildir. Vektorler eski motorun
 * tel ciktisindan gelir; yeni yiginin bilerek farkli oldugu yerler vektorun yaninda yorumla belirtilmistir.
 * Kaynak: IEC60870-5-104_Referans.md bolum 2, 5, 8, 9 ve 10.
 */

#include "unity.h"

#include "iec104_station.h"
#include "iec104_config.h"
#include "iec104_platform_fake.h"
#include "iec104_util.h"
#include "mock_digital_input.h"
#include "mock_power_board_scp.h"
#include "mock_relay.h"
#include "mock_rf.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

TEST_SOURCE_FILE("iec104.c")
TEST_SOURCE_FILE("iec104_session.c")
TEST_SOURCE_FILE("iec104_frame.c")
TEST_SOURCE_FILE("iec104_asdu_builder.c")
TEST_SOURCE_FILE("iec104_platform_fake.c")
TEST_SOURCE_FILE("iec104_config.c")
TEST_SOURCE_FILE("iec104_util.c")
TEST_SOURCE_FILE("cp56time2a.c")

/* CA=0x1234, yapilandirilan OA=0x5A, istek OA=0x3C.
 * Float: 1.0=3F800000, -2.5=C0200000, 0.15625=3E200000.
 * Ornek zaman: 2026-10-25 Pazar 23:57:58.987, SU=1.
 * RTC sahtesi 2026-03-11 Carsamba 12:23:47.000 dondurur. */

static const uint8_t start_act[] =
{
    0x68U, 0x04U, 0x07U, 0x00U, 0x00U, 0x00U
};

static const uint8_t start_con[] =
{
    0x68U, 0x04U, 0x0BU, 0x00U, 0x00U, 0x00U
};

static const uint8_t initialization[] =
{
    0x68U, 0x0EU, 0x00U, 0x00U, 0x00U, 0x00U, 0x46U, 0x01U, 0x04U, 0x5AU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x00U
};

static const uint8_t ack_init[] =
{
    0x68U, 0x04U, 0x01U, 0x00U, 0x02U, 0x00U
};

static const uint8_t test_act[] =
{
    0x68U, 0x04U, 0x43U, 0x00U, 0x00U, 0x00U
};

static const uint8_t test_con[] =
{
    0x68U, 0x04U, 0x83U, 0x00U, 0x00U, 0x00U
};

static const uint8_t stop_act[] =
{
    0x68U, 0x04U, 0x13U, 0x00U, 0x00U, 0x00U
};

static const uint8_t stop_con[] =
{
    0x68U, 0x04U, 0x23U, 0x00U, 0x00U, 0x00U
};

static const uint8_t gi20_request[] =
{
    0x68U, 0x0EU, 0x00U, 0x00U, 0x02U, 0x00U, 0x64U, 0x01U, 0x06U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x14U
};

static const uint8_t gi20_con[] =
{
    0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x64U, 0x01U, 0x07U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x14U
};

/* GIRDI MODELI: eski kalite baytlari (OV=01, BL+SB=30) eski motorun test geri cagrisindan gelirdi. Istasyon kaliteyi
 * RF canli verisinden turetir ve yalniz IV/NT uretir; faz 0 ve 1 cevrim ici, faz 2 cevrim disi verilir. */
static const uint8_t gi20_me[] =
{
    0x68U, 0x22U, 0x04U, 0x00U, 0x02U, 0x00U, 0x0DU, 0x03U, 0x14U, 0x3CU,
    0x34U, 0x12U, 0x56U, 0x34U, 0x12U, 0x00U, 0x00U, 0x80U, 0x3FU, 0x00U,
    0x57U, 0x34U, 0x12U, 0x00U, 0x00U, 0x20U, 0xC0U, 0x00U, 0x58U, 0x34U,
    0x12U, 0x00U, 0x00U, 0x20U, 0x3EU, 0xC0U
};

static const uint8_t gi20_energy[] =
{
    0x68U, 0x16U, 0x06U, 0x00U, 0x02U, 0x00U, 0x01U, 0x03U, 0x14U, 0x3CU,
    0x34U, 0x12U, 0x67U, 0x45U, 0x23U, 0x01U, 0x68U, 0x45U, 0x23U, 0x00U,
    0x69U, 0x45U, 0x23U, 0xC1U
};

static const uint8_t gi20_load[] =
{
    0x68U, 0x16U, 0x08U, 0x00U, 0x02U, 0x00U, 0x01U, 0x03U, 0x14U, 0x3CU,
    0x34U, 0x12U, 0x78U, 0x56U, 0x34U, 0x01U, 0x79U, 0x56U, 0x34U, 0x00U,
    0x7AU, 0x56U, 0x34U, 0xC1U
};

/* GIRDI MODELI: RF noktasinin degeri cevrim ici bilgisidir; cevrim disi faz 2 yalniz NT (0x40) tasir. */
static const uint8_t gi20_rf[] =
{
    0x68U, 0x16U, 0x0AU, 0x00U, 0x02U, 0x00U, 0x01U, 0x03U, 0x14U, 0x3CU,
    0x34U, 0x12U, 0x89U, 0x67U, 0x45U, 0x01U, 0x8AU, 0x67U, 0x45U, 0x01U,
    0x8BU, 0x67U, 0x45U, 0x40U
};

/* GIRDI MODELI: eski test acma basarisiz ve DIN geri cagrisi vermedigi icin bu iki kume yoktu; eski motor urunde
 * ikisini de istasyon sorgusunda gonderirdi (poll_interrogation(): LIVE_TRIP_FAILED, iec104_send_din_states()). */
static const uint8_t gi20_trip_failed[] =
{
    0x68U, 0x16U, 0x0CU, 0x00U, 0x02U, 0x00U, 0x01U, 0x03U, 0x14U, 0x3CU,
    0x34U, 0x12U, 0x9AU, 0x78U, 0x56U, 0x01U, 0x9BU, 0x78U, 0x56U, 0x00U,
    0x9CU, 0x78U, 0x56U, 0x00U
};

static const uint8_t gi20_din[] =
{
    0x68U, 0x1AU, 0x0EU, 0x00U, 0x02U, 0x00U, 0x01U, 0x04U, 0x14U, 0x3CU,
    0x34U, 0x12U, 0x14U, 0x27U, 0x00U, 0x01U, 0x15U, 0x27U, 0x00U, 0x00U,
    0x16U, 0x27U, 0x00U, 0x01U, 0x17U, 0x27U, 0x00U, 0x00U
};

/* Iki ek ASDU nedeniyle N(S) 6'dan 8'e kayar. */
static const uint8_t gi20_term[] =
{
    0x68U, 0x0EU, 0x10U, 0x00U, 0x02U, 0x00U, 0x64U, 0x01U, 0x0AU, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x14U
};

static const uint8_t gi21_request[] =
{
    0x68U, 0x0EU, 0x00U, 0x00U, 0x02U, 0x00U, 0x64U, 0x01U, 0x06U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x15U
};

static const uint8_t gi21_con[] =
{
    0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x64U, 0x01U, 0x07U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x15U
};

/* GIRDI MODELI: kalite baytlari gi20_me ile ayni nedenle 01 ve 30 yerine 00. */
static const uint8_t gi21_me[] =
{
    0x68U, 0x37U, 0x04U, 0x00U, 0x02U, 0x00U, 0x24U, 0x03U, 0x15U, 0x3CU,
    0x34U, 0x12U, 0x56U, 0x34U, 0x12U, 0x00U, 0x00U, 0x80U, 0x3FU, 0x00U,
    0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U, 0x0AU, 0x1AU, 0x57U, 0x34U, 0x12U,
    0x00U, 0x00U, 0x20U, 0xC0U, 0x00U, 0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U,
    0x0AU, 0x1AU, 0x58U, 0x34U, 0x12U, 0x00U, 0x00U, 0x20U, 0x3EU, 0xC0U,
    0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U, 0x0AU, 0x1AU
};

static const uint8_t gi21_term[] =
{
    0x68U, 0x0EU, 0x06U, 0x00U, 0x02U, 0x00U, 0x64U, 0x01U, 0x0AU, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x15U
};

static const uint8_t gi22_request[] =
{
    0x68U, 0x0EU, 0x00U, 0x00U, 0x02U, 0x00U, 0x64U, 0x01U, 0x06U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x16U
};

static const uint8_t gi22_con[] =
{
    0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x64U, 0x01U, 0x07U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x16U
};

/* GIRDI MODELI: kalite baytlari gi20 kumeleriyle ayni nedenle degisti. */
static const uint8_t gi22_energy[] =
{
    0x68U, 0x2BU, 0x04U, 0x00U, 0x02U, 0x00U, 0x1EU, 0x03U, 0x16U, 0x3CU,
    0x34U, 0x12U, 0x67U, 0x45U, 0x23U, 0x01U, 0x6BU, 0xE6U, 0x39U, 0x97U,
    0xF9U, 0x0AU, 0x1AU, 0x68U, 0x45U, 0x23U, 0x00U, 0x6BU, 0xE6U, 0x39U,
    0x97U, 0xF9U, 0x0AU, 0x1AU, 0x69U, 0x45U, 0x23U, 0xC1U, 0x6BU, 0xE6U,
    0x39U, 0x97U, 0xF9U, 0x0AU, 0x1AU
};

static const uint8_t gi22_load[] =
{
    0x68U, 0x2BU, 0x06U, 0x00U, 0x02U, 0x00U, 0x1EU, 0x03U, 0x16U, 0x3CU,
    0x34U, 0x12U, 0x78U, 0x56U, 0x34U, 0x01U, 0x6BU, 0xE6U, 0x39U, 0x97U,
    0xF9U, 0x0AU, 0x1AU, 0x79U, 0x56U, 0x34U, 0x00U, 0x6BU, 0xE6U, 0x39U,
    0x97U, 0xF9U, 0x0AU, 0x1AU, 0x7AU, 0x56U, 0x34U, 0xC1U, 0x6BU, 0xE6U,
    0x39U, 0x97U, 0xF9U, 0x0AU, 0x1AU
};

static const uint8_t gi22_rf[] =
{
    0x68U, 0x2BU, 0x08U, 0x00U, 0x02U, 0x00U, 0x1EU, 0x03U, 0x16U, 0x3CU,
    0x34U, 0x12U, 0x89U, 0x67U, 0x45U, 0x01U, 0x6BU, 0xE6U, 0x39U, 0x97U,
    0xF9U, 0x0AU, 0x1AU, 0x8AU, 0x67U, 0x45U, 0x01U, 0x6BU, 0xE6U, 0x39U,
    0x97U, 0xF9U, 0x0AU, 0x1AU, 0x8BU, 0x67U, 0x45U, 0x40U, 0x6BU, 0xE6U,
    0x39U, 0x97U, 0xF9U, 0x0AU, 0x1AU
};

/* GIRDI MODELI: gi20_trip_failed ile ayni nedenle grup 2 sorgusu acma basarisiz kumesini de tasir. */
static const uint8_t gi22_trip_failed[] =
{
    0x68U, 0x2BU, 0x0AU, 0x00U, 0x02U, 0x00U, 0x1EU, 0x03U, 0x16U, 0x3CU,
    0x34U, 0x12U, 0x9AU, 0x78U, 0x56U, 0x01U, 0x6BU, 0xE6U, 0x39U, 0x97U,
    0xF9U, 0x0AU, 0x1AU, 0x9BU, 0x78U, 0x56U, 0x00U, 0x6BU, 0xE6U, 0x39U,
    0x97U, 0xF9U, 0x0AU, 0x1AU, 0x9CU, 0x78U, 0x56U, 0x00U, 0x6BU, 0xE6U,
    0x39U, 0x97U, 0xF9U, 0x0AU, 0x1AU
};

/* Ek ASDU nedeniyle N(S) 5'ten 6'ya kayar. */
static const uint8_t gi22_term[] =
{
    0x68U, 0x0EU, 0x0CU, 0x00U, 0x02U, 0x00U, 0x64U, 0x01U, 0x0AU, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x16U
};

static const uint8_t fault_me[] =
{
    0x68U, 0x28U, 0x02U, 0x00U, 0x00U, 0x00U, 0x24U, 0x02U, 0x03U, 0x5AU,
    0x34U, 0x12U, 0x3CU, 0x00U, 0x01U, 0x00U, 0x00U, 0x48U, 0x41U, 0x00U,
    0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U, 0x0AU, 0x1AU, 0x3DU, 0x00U, 0x01U,
    0x00U, 0x00U, 0x7AU, 0x44U, 0x00U, 0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U,
    0x0AU, 0x1AU
};

static const uint8_t fault_sp[] =
{
    0x68U, 0x20U, 0x04U, 0x00U, 0x00U, 0x00U, 0x1EU, 0x02U, 0x03U, 0x5AU,
    0x34U, 0x12U, 0x3EU, 0x00U, 0x01U, 0x01U, 0x6BU, 0xE6U, 0x39U, 0x97U,
    0xF9U, 0x0AU, 0x1AU, 0x3FU, 0x00U, 0x01U, 0x00U, 0x6BU, 0xE6U, 0x39U,
    0x97U, 0xF9U, 0x0AU, 0x1AU
};

static const uint8_t clock_request[] =
{
    0x68U, 0x14U, 0x00U, 0x00U, 0x02U, 0x00U, 0x67U, 0x01U, 0x06U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U,
    0x0AU, 0x1AU
};

static const uint8_t clock_con[] =
{
    0x68U, 0x14U, 0x02U, 0x00U, 0x02U, 0x00U, 0x67U, 0x01U, 0x07U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U,
    0x0AU, 0x1AU
};

static const uint8_t clock_invalid_request[] =
{
    0x68U, 0x14U, 0x00U, 0x00U, 0x02U, 0x00U, 0x67U, 0x01U, 0x06U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x6BU, 0xE6U, 0xB9U, 0x97U, 0xF9U,
    0x0AU, 0x1AU
};

static const uint8_t clock_negative[] =
{
    0x68U, 0x14U, 0x02U, 0x00U, 0x02U, 0x00U, 0x67U, 0x01U, 0x47U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x6BU, 0xE6U, 0xB9U, 0x97U, 0xF9U,
    0x0AU, 0x1AU
};

static const uint8_t reset_request[] =
{
    0x68U, 0x0EU, 0x00U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U, 0x06U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x01U
};

static const uint8_t reset_con[] =
{
    0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U, 0x07U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x01U
};

static const uint8_t reset_pending_request[] =
{
    0x68U, 0x0EU, 0x00U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U, 0x06U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x02U
};

static const uint8_t reset_negative[] =
{
    0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U, 0x47U, 0x3CU,
    0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x02U
};

static const uint8_t sc_request[] =
{
    0x68U, 0x0EU, 0x00U, 0x00U, 0x02U, 0x00U, 0x2DU, 0x01U, 0x06U, 0x3CU,
    0x34U, 0x12U, 0x56U, 0x34U, 0x12U, 0x81U
};

/* BILINEN KARAR (kutuphanenin lib60870 uyumlu ret davranisi): yeni yiginda C_SC_NA_1 role komutu olarak
 * desteklenir; IOA 0x123456 bir role olmadigi icin ret nedeni 44 (bilinmeyen tip, 0x6C) yerine 47 (bilinmeyen
 * IOA, 0x6F) olur. */
static const uint8_t sc_negative[] =
{
    0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x2DU, 0x01U, 0x6FU, 0x3CU,
    0x34U, 0x12U, 0x56U, 0x34U, 0x12U, 0x81U
};

static const uint8_t dc_request[] =
{
    0x68U, 0x0EU, 0x00U, 0x00U, 0x02U, 0x00U, 0x2EU, 0x01U, 0x06U, 0x3CU,
    0x34U, 0x12U, 0x56U, 0x34U, 0x12U, 0x82U
};

static const uint8_t dc_negative[] =
{
    0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x2EU, 0x01U, 0x6CU, 0x3CU,
    0x34U, 0x12U, 0x56U, 0x34U, 0x12U, 0x82U
};


static const uint8_t wrong_cot_request[] =
{
    0x68U, 0x0EU, 0x00U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U,
    0x14U, 0x3CU, 0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x01U
};

static const uint8_t wrong_cot_negative[] =
{
    0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U,
    0x6DU, 0x3CU, 0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x01U
};

static const uint8_t wrong_ca_request[] =
{
    0x68U, 0x0EU, 0x00U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U,
    0x06U, 0x3CU, 0x35U, 0x12U, 0x00U, 0x00U, 0x00U, 0x01U
};

static const uint8_t wrong_ca_negative[] =
{
    0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U,
    0x6EU, 0x3CU, 0x35U, 0x12U, 0x00U, 0x00U, 0x00U, 0x01U
};

static const uint8_t combined_requests[] =
{
    0x68U, 0x14U, 0x00U, 0x00U, 0x02U, 0x00U, 0x67U, 0x01U,
    0x06U, 0x3CU, 0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x6BU,
    0xE6U, 0x39U, 0x97U, 0xF9U, 0x0AU, 0x1AU,
    0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U,
    0x06U, 0x3CU, 0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x02U
};

static const uint8_t combined_reset_negative[] =
{
    0x68U, 0x0EU, 0x04U, 0x00U, 0x04U, 0x00U, 0x69U, 0x01U,
    0x47U, 0x3CU, 0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x02U
};

#define CAPTURE_COUNT    16U
#define CAPTURE_SIZE     255U

static uint8_t                  captured[CAPTURE_COUNT][CAPTURE_SIZE];
static size_t                   captured_len[CAPTURE_COUNT];
static size_t                   captured_count;
static iec104_station_event_t   last_event;
static rf_phase_data_t          rf_data[PHASE_MAX];

static const cp56time2a_t sample_time =
{
    .milliseconds = 58987U, .minute = 57U, .hour = 23U,
    .day = 25U, .dow = 7U, .month = 10U, .year = 26U, .su_bit = 1U
};

static int capture_frame(const uint8_t *data, uint16_t length)
{
    TEST_ASSERT_LESS_THAN_UINT32(CAPTURE_COUNT, captured_count);
    TEST_ASSERT_TRUE(length <= CAPTURE_SIZE);
    (void)memcpy(captured[captured_count], data, length);
    captured_len[captured_count] = length;
    captured_count++;
    return 0;
}

static void capture_event(iec104_station_event_t event)
{
    last_event = event;
}

/* RF servisi sahtesi: hat 0'in uc fazi icin rf_data[] verisini dondurur. */
static bool fake_rf_get_phase_data(size_t line_index, phase_id_t phase, uint32_t now_ms, rf_phase_data_t *out,
                                   int call_count)
{
    (void)now_ms;
    (void)call_count;
    if ((line_index != 0U) || ((uint32_t)phase >= (uint32_t)PHASE_MAX)) {
        return false;
    }

    *out = rf_data[phase];

    return true;
}

/*
 * Eski vektorlerin degerleri RF canli verisi olarak verilir: akim 1.0, -2.5 ve 0.15625; enerji ve yuk akimi
 * bayraklari faz 0 ve 2'de, acma basarisiz yalniz faz 0'da var. Faz 2 cevrim disidir. Istasyon kaliteyi bu
 * veriden turetir (iec104_station.c read_state(), fill_currents()); eski motorun test geri cagrisi gibi OV, BL
 * veya SB uretemez.
 */
static void set_rf_data(void)
{
    static const float   currents[PHASE_MAX] = {1.0F, -2.5F, 0.15625F};
    static const uint8_t flags[PHASE_MAX]    = {0x03U, 0x00U, 0x03U};

    for (size_t phase = 0U; phase < (size_t)PHASE_MAX; phase++)
    {
        rf_data[phase] = (rf_phase_data_t){
            .received_time = sample_time,
            .has_live      = true,
            .is_online     = (phase != 2U),
            .current_valid = true
        };
        rf_data[phase].live.current_amps = currents[phase];
        rf_data[phase].live.flags        = flags[phase];
        rf_data[phase].trip_failed       = (phase == 0U);
    }
}

/* iec104_platform_fake.c gercekler; nvram.h eklenirse Ceedling gercek nvram.c'yi baglar. */
breaker_t *nvram_get_breaker_rw(void);

static void configure_line(void)
{
    iec104_line_config_t *line = &nvram_get_breaker_rw()->line[0].iec104;

    line->in_use                  = 1U;
    line->anlik_akim[0]           = (ioa_3byte_t){0x56U, 0x34U, 0x12U};
    line->anlik_akim[1]           = (ioa_3byte_t){0x57U, 0x34U, 0x12U};
    line->anlik_akim[2]           = (ioa_3byte_t){0x58U, 0x34U, 0x12U};
    line->enerji_varyok[0]        = (ioa_3byte_t){0x67U, 0x45U, 0x23U};
    line->enerji_varyok[1]        = (ioa_3byte_t){0x68U, 0x45U, 0x23U};
    line->enerji_varyok[2]        = (ioa_3byte_t){0x69U, 0x45U, 0x23U};
    line->yuk_akimi_varyok[0]     = (ioa_3byte_t){0x78U, 0x56U, 0x34U};
    line->yuk_akimi_varyok[1]     = (ioa_3byte_t){0x79U, 0x56U, 0x34U};
    line->yuk_akimi_varyok[2]     = (ioa_3byte_t){0x7AU, 0x56U, 0x34U};
    line->rf_haberlesme_varyok[0] = (ioa_3byte_t){0x89U, 0x67U, 0x45U};
    line->rf_haberlesme_varyok[1] = (ioa_3byte_t){0x8AU, 0x67U, 0x45U};
    line->rf_haberlesme_varyok[2] = (ioa_3byte_t){0x8BU, 0x67U, 0x45U};
    line->trip_failed[0]          = (ioa_3byte_t){0x9AU, 0x78U, 0x56U};
    line->trip_failed[1]          = (ioa_3byte_t){0x9BU, 0x78U, 0x56U};
    line->trip_failed[2]          = (ioa_3byte_t){0x9CU, 0x78U, 0x56U};
    line->temporary_fault         = (ioa_3byte_t){0U, 0U, 1U};
}

static iec104_config_t make_config(void)
{
    return (iec104_config_t){
        .common_address = 0x1234U, .originator_address = 0x5AU,
        .k_max = 64U, .w_max = 24U, .t1_max = 15U, .t2_max = 10U,
        .t3_max = 60U
    };
}

static void initialize_station(const iec104_config_t *config)
{
    const iec104_station_io_t io = {.send = capture_frame, .on_event = capture_event};

    captured_count = 0U;
    last_event     = (iec104_station_event_t)0;
    iec104_station_init(&io, config);
    /* Urunun acilisindaki gibi: harita istasyon kurulduktan sonra verilir (iec104_process.c). */
    TEST_ASSERT_TRUE(iec104_station_set_io_map(&(iec104_local_io_config_t)IEC104_LOCAL_IO_DEFAULTS));
}

static void initialize_stack(void)
{
    const iec104_config_t config = make_config();

    mock_platform_reset();
    mock_platform_set_tick(1000U);
    configure_line();
    initialize_station(&config);
}

static void feed_frame(const uint8_t *data, size_t length)
{
    TEST_ASSERT_TRUE(length <= CAPTURE_SIZE);
    iec104_station_receive(data, (uint16_t)length);
    iec104_station_poll();
}

static void assert_frame(size_t index, const uint8_t *expected, size_t length)
{
    TEST_ASSERT_TRUE(index < captured_count);
    TEST_ASSERT_EQUAL_UINT32(length, captured_len[index]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, captured[index], length);
}

void setUp(void)
{
    (void)memset(rf_data, 0, sizeof(rf_data));
    rf_get_phase_data_Stub(fake_rf_get_phase_data);
    power_board_get_snapshot_IgnoreAndReturn(false);
    digital_input_get_all_IgnoreAndReturn(0x05U);
    initialize_stack();
    feed_frame(start_act, sizeof(start_act));
    feed_frame(ack_init, sizeof(ack_init));
    captured_count = 0U;
}

void tearDown(void)
{
    iec104_station_reset();
}

void test_golden_startdt_and_initialization_full_frames(void)
{
    initialize_stack();
    feed_frame(start_act, sizeof(start_act));
    TEST_ASSERT_EQUAL_UINT32(2U, captured_count);
    assert_frame(0U, start_con, sizeof(start_con));
    assert_frame(1U, initialization, sizeof(initialization));
}

void test_golden_testfr_full_frame(void)
{
    feed_frame(test_act, sizeof(test_act));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, test_con, sizeof(test_con));
}

void test_golden_stopdt_full_frame(void)
{
    feed_frame(stop_act, sizeof(stop_act));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, stop_con, sizeof(stop_con));
}

void test_golden_types1_and13_multi_object_station_frames(void)
{
    set_rf_data();
    feed_frame(gi20_request, sizeof(gi20_request));
    TEST_ASSERT_EQUAL_UINT32(8U, captured_count);
    assert_frame(0U, gi20_con, sizeof(gi20_con));
    assert_frame(1U, gi20_me, sizeof(gi20_me));
    assert_frame(2U, gi20_energy, sizeof(gi20_energy));
    assert_frame(3U, gi20_load, sizeof(gi20_load));
    assert_frame(4U, gi20_rf, sizeof(gi20_rf));
    assert_frame(5U, gi20_trip_failed, sizeof(gi20_trip_failed));
    assert_frame(6U, gi20_din, sizeof(gi20_din));
    assert_frame(7U, gi20_term, sizeof(gi20_term));
}

void test_golden_type36_multi_object_group_frames(void)
{
    set_rf_data();
    feed_frame(gi21_request, sizeof(gi21_request));
    TEST_ASSERT_EQUAL_UINT32(3U, captured_count);
    assert_frame(0U, gi21_con, sizeof(gi21_con));
    assert_frame(1U, gi21_me, sizeof(gi21_me));
    assert_frame(2U, gi21_term, sizeof(gi21_term));
}

void test_golden_type30_multi_object_group_frames(void)
{
    set_rf_data();
    feed_frame(gi22_request, sizeof(gi22_request));
    TEST_ASSERT_EQUAL_UINT32(6U, captured_count);
    assert_frame(0U, gi22_con, sizeof(gi22_con));
    assert_frame(1U, gi22_energy, sizeof(gi22_energy));
    assert_frame(2U, gi22_load, sizeof(gi22_load));
    assert_frame(3U, gi22_rf, sizeof(gi22_rf));
    assert_frame(4U, gi22_trip_failed, sizeof(gi22_trip_failed));
    assert_frame(5U, gi22_term, sizeof(gi22_term));
}

static void record_done(uint16_t record_id)
{
    (void)record_id;
}

void test_golden_fault_replay_two_complete_multi_object_frames(void)
{
    const iec104_event_record_t record =
    {
        .kind = IEC104_EVENT_FAULT,
        .payload.fault =
        {
            .tm = sample_time, .fault_current = 125.0F,
            .fault_duration_ms = 1000U,
            .info = {.phase = 1U, .power_status = 1U}
        }
    };
    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, 1U, record_done));
    TEST_ASSERT_EQUAL_UINT32(2U, captured_count);
    assert_frame(0U, fault_me, sizeof(fault_me));
    assert_frame(1U, fault_sp, sizeof(fault_sp));
}

void test_golden_clock_sync_full_response_and_rtc_application(void)
{
    feed_frame(clock_request, sizeof(clock_request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, clock_con, sizeof(clock_con));
    TEST_ASSERT_EQUAL_UINT32(1U, mock_rtc_sync_count());
    const rtc_t applied = mock_rtc_last_sync();
    TEST_ASSERT_EQUAL_UINT16(987U, applied.millisec);
    TEST_ASSERT_EQUAL_UINT8(58U, applied.second);
    TEST_ASSERT_EQUAL_UINT8(23U, applied.hour);
}

void test_golden_invalid_clock_full_negative_response(void)
{
    feed_frame(clock_invalid_request, sizeof(clock_invalid_request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, clock_negative, sizeof(clock_negative));
    TEST_ASSERT_EQUAL_UINT32(0U, mock_rtc_sync_count());
}

void test_golden_spontaneous_clock_full_unknown_cause_response(void)
{
    const uint8_t request[] =
    {
        0x68U, 0x14U, 0x00U, 0x00U, 0x02U, 0x00U, 0x67U, 0x01U, 0x03U, 0x3CU,
        0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U,
        0x0AU, 0x1AU
    };
    const uint8_t response[] =
    {
        0x68U, 0x14U, 0x02U, 0x00U, 0x02U, 0x00U, 0x67U, 0x01U, 0x6DU, 0x3CU,
        0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U,
        0x0AU, 0x1AU
    };

    feed_frame(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, response, sizeof(response));
    TEST_ASSERT_EQUAL_UINT32(0U, mock_rtc_sync_count());
}

void test_golden_general_reset_full_confirmation(void)
{
    feed_frame(reset_request, sizeof(reset_request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, reset_con, sizeof(reset_con));
    TEST_ASSERT_EQUAL(IEC104_STATION_EVT_REBOOT_REQUESTED, last_event);
}

void test_golden_pending_reset_full_negative_confirmation(void)
{
    feed_frame(reset_pending_request, sizeof(reset_pending_request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, reset_negative, sizeof(reset_negative));
    TEST_ASSERT_NOT_EQUAL(IEC104_STATION_EVT_REBOOT_REQUESTED, last_event);
}

void test_golden_single_command_unknown_ioa_full_negative_response(void)
{
    feed_frame(sc_request, sizeof(sc_request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, sc_negative, sizeof(sc_negative));
}

void test_golden_unsupported_double_command_full_negative_response(void)
{
    feed_frame(dc_request, sizeof(dc_request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, dc_negative, sizeof(dc_negative));
}

void test_golden_wrong_cot_full_negative_response(void)
{
    feed_frame(wrong_cot_request, sizeof(wrong_cot_request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, wrong_cot_negative, sizeof(wrong_cot_negative));
    TEST_ASSERT_NOT_EQUAL(IEC104_STATION_EVT_REBOOT_REQUESTED, last_event);
}

void test_golden_wrong_common_address_full_negative_response(void)
{
    feed_frame(wrong_ca_request, sizeof(wrong_ca_request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, wrong_ca_negative, sizeof(wrong_ca_negative));
    TEST_ASSERT_NOT_EQUAL(IEC104_STATION_EVT_REBOOT_REQUESTED, last_event);
}

void test_golden_two_commands_in_one_tcp_chunk_preserve_both_frames(void)
{
    feed_frame(combined_requests, sizeof(combined_requests));
    TEST_ASSERT_EQUAL_UINT32(2U, captured_count);
    assert_frame(0U, clock_con, sizeof(clock_con));
    assert_frame(1U, combined_reset_negative,
                  sizeof(combined_reset_negative));
    TEST_ASSERT_EQUAL_UINT32(1U, mock_rtc_sync_count());
    TEST_ASSERT_NOT_EQUAL(IEC104_STATION_EVT_REBOOT_REQUESTED, last_event);
}

void test_golden_clock_response_at_every_tcp_split_boundary(void)
{
    for (size_t split = 1U; split < sizeof(clock_request); split++)
    {
        initialize_stack();
        feed_frame(start_act, sizeof(start_act));
        feed_frame(ack_init, sizeof(ack_init));
        captured_count = 0U;
        feed_frame(clock_request, split);
        TEST_ASSERT_EQUAL_UINT32(0U, captured_count);
        feed_frame(&clock_request[split], sizeof(clock_request) - split);
        TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
        assert_frame(0U, clock_con, sizeof(clock_con));
        TEST_ASSERT_EQUAL_UINT32(1U, mock_rtc_sync_count());
        iec104_station_reset();
    }
}

/* GIRDI MODELI: eski vektorun SIQ'su (0x81: SPI=1, IV=1) eski motorun test geri cagrisindan gelirdi. Istasyon IV'yi
 * yalniz guc karti ozeti yokken verir ve o durumda deger 0'dir; guc karti ozeti burada yoktur, SIQ 0x80 olur. */
void test_golden_battery_warning_full_spontaneous_frame(void)
{
    iec104_config_t config = make_config();
    const uint8_t expected[] = {0x68U, 0x0EU, 0x02U, 0x00U,
        0x00U, 0x00U, 0x01U, 0x01U, 0x03U, 0x5AU, 0x34U, 0x12U,
        0x10U, 0x27U, 0x00U, 0x80U};

    config.ioa_aku_uyarisi = iec104_make_ioa_3byte(10000U);
    iec104_station_reset();
    initialize_station(&config);
    feed_frame(start_act, sizeof(start_act));
    TEST_ASSERT_EQUAL_UINT32(3U, captured_count);
    assert_frame(2U, expected, sizeof(expected));
}

/* Test komutlari olumsuz onayda T=1'i korur ve uygulanmaz. */
void test_golden_test_clock_full_negative_confirmation_without_rtc_application(void)
{
    const uint8_t request[] =
    {
        0x68U, 0x14U, 0x00U, 0x00U, 0x02U, 0x00U, 0x67U, 0x01U, 0x86U, 0x3CU,
        0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U,
        0x0AU, 0x1AU
    };
    const uint8_t response[] =
    {
        0x68U, 0x14U, 0x02U, 0x00U, 0x02U, 0x00U, 0x67U, 0x01U, 0xC7U, 0x3CU,
        0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x6BU, 0xE6U, 0x39U, 0x97U, 0xF9U,
        0x0AU, 0x1AU
    };
    feed_frame(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, response, sizeof(response));
    TEST_ASSERT_EQUAL_UINT32(0U, mock_rtc_sync_count());
}

void test_golden_test_reset_full_negative_confirmation_without_reboot(void)
{
    const uint8_t request[] =
    {
        0x68U, 0x0EU, 0x00U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U, 0x86U, 0x3CU,
        0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x01U
    };
    const uint8_t response[] =
    {
        0x68U, 0x0EU, 0x02U, 0x00U, 0x02U, 0x00U, 0x69U, 0x01U, 0xC7U, 0x3CU,
        0x34U, 0x12U, 0x00U, 0x00U, 0x00U, 0x01U
    };
    feed_frame(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT32(1U, captured_count);
    assert_frame(0U, response, sizeof(response));
    TEST_ASSERT_NOT_EQUAL(IEC104_STATION_EVT_REBOOT_REQUESTED, last_event);
}

/*** end of file ***/
