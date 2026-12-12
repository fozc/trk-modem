/*
 * minimal.c
 *
 *  Created on: Dec 12, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC 104 kutuphanesinin en kucuk kullanimi: iki zorunlu port, baslatma, gelen baytlari verme, poll ve tek bir
 * kendiliginden (spontan) veri gonderimi. iec104_port.c ile birlikte derlenir; istege bagli portlarin
 * varsayilanlari kullanilir (komut, sorgu ve saat ayari desteklenmez).
 */

#include "iec104.h"
#include "iec104_port.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- Zorunlu port 1: bir APDU'yu tasimaya (TCP soketi) verir ---- */

static size_t sent_frame_count;

bool iec104_send_frame(const uint8_t *frame, size_t frame_len)
{
    /* Gercek uygulamada: return tcp_send(frame, frame_len); */
    (void)frame;
    (void)frame_len;
    sent_frame_count++;

    return true;
}

/* ---- Zorunlu port 2: geri gitmeyen milisaniye sayaci ---- */

static uint32_t uptime_ms;

uint32_t iec104_get_uptime_ms(void)
{
    return uptime_ms;
}

int main(void)
{
    const iec104_protocol_config_t config =
    {
        .common_address = 1U,
        .k              = 12U,
        .w              = 8U,
        .t1_ms          = 15000U,
        .t2_ms          = 10000U,
        .t3_ms          = 20000U
    };
    /* SCADA'dan gelen baytlar: STARTDT_ACT. Gercek uygulamada TCP soketinden okunur. */
    const uint8_t            startdt_act[] = { 0x68U, 0x04U, 0x07U, 0x00U, 0x00U, 0x00U };
    const iec104_m_sp_na_1_t door          = { .ioa = 1001U, .value = true };

    /* 1) Kutuphane bir kez kurulur; TCP baglantisi kurulunca oturum acilir. */
    if (!iec104_init(&config) || !iec104_open()) {
        return 1;
    }

    /* 2) Gelen baytlar kutuphaneye verilir; ana dongude poll cagrilir. */
    iec104_receive(startdt_act, sizeof(startdt_act));
    iec104_poll();

    /* 3) Aktarim acildiktan sonra veri gonderilir. Sonuc durum ve giden nesne sayisidir. */
    const iec104_send_result_t result = iec104_send_m_sp_na_1(IEC104_FRAME_COT_SPONTANEOUS, &door, 1U);

    /* Beklenen: STARTDT_CON, M_EI_NA_1 ve veri cercevesi, toplam uc cerceve. Cikis kodu 0 ise ornek dogru calisti. */
    return (iec104_is_link_active() && (result.status == IEC104_SEND_OK) && (sent_frame_count == 3U)) ? 0 : 1;
}

/*** end of file ***/
