/*
 * iec104_replay.c
 *
 *  Created on: Sep 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Olay gunlugundeki gonderilmemis kalici kayitlari en yeniden eskiye
 * spontane (COT=3) gonderen replay sureci ve uretici giris noktalari.
 * Surec STARTDT'den 15 s sonra veya yeni kayit bildirimiyle baslar.
 * Ariza ve alarm kayitlarini IEC104'e yalniz bu surec gonderir; DIN
 * degisimi baglanti aciksa ayrica dogrudan gonderilir.
 * Kaynak: doc/Sartname_Uyum_Analizi_TEDAS_MLZ_2020-072.md madde 3.15
 * (sertname 2.2.4.2).
 *
 * Depolama spi_flash_log tabanli; gonderilmemis kayitlar NVRAM'deki
 * tek parca [low..high] seq araligi olarak izlenir (bkz.
 * iec104_event_log.c baslik yorumu - kopya/kayip odunu orada).
 */
#define CSLOG_MODULE LOG_MOD_IEC104
#include "iec104_replay.h"
#include "iec104_station.h"
#include "iec104_application.h"
#include "iec104_event_log.h"
#include "fault_log.h"
#include "console_logger.h"
#include "contiki.h"
#include "contiki_process.h"

/* Kayitlar arasi bekleme (tick = 1 ms). */
#define REPLAY_RECORD_PERIOD_TICKS   100U
/* Tikanik TX kuyrugu emniyeti: bozuk CRC artik yayimi kilitlemez
 * (spi_flash_log bozuk slotlari atlar); bu sayac yalnizca kuyrugun
 * uzun sure bosalmadigi durumda sureci durdurur. 150 x 100 ms = 15 s. */
#define REPLAY_MAX_CONSEC_FAIL       150U
/* STARTDT sonrasi bekleme: IKM'nin tipik "STARTDT -> genel sorgu" trafigi
 * bitsin; sure dolunca replay sorgu beklemeden kendiliginden baslar
 * (sertname 2.2.4.2 - donen baglantida veri istek beklemeksizin gider).
 * Suren sorguyu replay iec104_station_is_replay_blocked() ile bekler. */
#define REPLAY_FALLBACK_TIMEOUT_S    15U

PROCESS(iec104_replay_process, "iec104_replay_process");
PROCESS(iec104_replay_fallback_timer, "iec104_replay_fallback_timer");

static void iec104_replay_start_if_pending(void);
static void record_done(uint16_t seq);

PROCESS_THREAD(iec104_replay_process, ev, data)
{
	static struct etimer timer;
	static iec104_event_record_t record;
	static uint16_t seq;
	static uint32_t fail_count;
    static bool din_replayed;

	(void)ev;
	(void)data;

	PROCESS_EXITHANDLER({
		/* Soket kapandi: replay durumu NVRAM'e yazilir, kalan kayitlar
		 * unsent kalir ve sonraki baglantida gonderilir. */
		(void)iec104_event_log_sync();
		CSLOG("replay: kesinti, cikis\r\n");
	});

	PROCESS_BEGIN();

	CSLOG("Hafizadaki %u gonderilmemis kayit icin replay basliyor\r\n",
	      iec104_event_log_get_unsent_count());

	/* Suren sorgu ve bekleyen onay iec104_station_is_replay_blocked() ile
	 * beklenir; ayri bir kilit gerekmez. */
	CSLOG("replay: basliyor (unsent=%u)\r\n",
	      iec104_event_log_get_unsent_count());

	etimer_set(&timer, REPLAY_RECORD_PERIOD_TICKS);
	fail_count = 0U;
    din_replayed = false;

	/* Daima "en yeni gonderilmemis" okunur: mark_sent araligin ust ucunu
	 * cektikce ayni sorgu bir sonraki (daha eski) kaydi verir ->
	 * en yeni->eski sirasi kendiliginden kurulur (sertname 2.2.4.2). */
	while (iec104_station_is_link_active())
	{
		bool sent_ok = false;

        if (iec104_station_is_replay_blocked())
        {
            /* t1/connection handling belongs to the protocol layer. */
            PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
            etimer_reset(&timer);
            continue;
        }

		if (iec104_event_log_get_unsent_count() > 0U)
		{
			if (iec104_event_log_read_newest_unsent(&record, &seq) &&
                iec104_station_send_event_record(&record, seq, record_done))
			{
				sent_ok = true;
                din_replayed = din_replayed || (record.kind == IEC104_EVENT_DIN_CHANGE);
			}
		}
        else if (din_replayed)
        {
            /* Eski kayitlardan sonra SCADA'ya guncel DIN durumu verilir. */
            sent_ok = iec104_station_send_din_states();
            din_replayed = !sent_ok;
        }
        else
        {
            if (iec104_station_send_rf_communication_states())
            {
                break;
            }
        }

		if (sent_ok)
		{
			fail_count = 0U;
		}
		else
		{
			fail_count++;
			if (fail_count >= REPLAY_MAX_CONSEC_FAIL)
			{
				CSLOG_ERR("replay: art arda %u basarisiz kayit, replay durduruldu\r\n",
				          (unsigned int)fail_count);
				break;
			}
		}

		PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
		etimer_reset(&timer);
	}

	(void)iec104_event_log_sync();
	CSLOG("replay: bitti (kalan unsent=%u)\r\n",
	      iec104_event_log_get_unsent_count());

	PROCESS_END();
}

/* Tek atimlik baslatma sureci: STARTDT'den REPLAY_FALLBACK_TIMEOUT_S kadar
 * sonra veya iec104_replay_notify() poll'u ile replay'i baslatmayi dener.
 * Kosul kontrolu replay_start_if_pending icinde - surec bos yere
 * calisabilir. Surecten sonra kendiliginden olur; yeniden STARTDT
 * kalmadiysa calismiyorsa bastan baslatilir. */
PROCESS_THREAD(iec104_replay_fallback_timer, ev, data)
{
	static struct etimer timer;

	(void)ev;
	(void)data;

	PROCESS_BEGIN();

	etimer_set(&timer, REPLAY_FALLBACK_TIMEOUT_S * CLOCK_SECOND);

	PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer) ||
                             (PROCESS_EVENT_POLL == ev));

	iec104_replay_start_if_pending();

	PROCESS_END();
}

void iec104_replay_link_established(void)
{
	if (!process_is_running(&iec104_replay_fallback_timer))
	{
		process_start(&iec104_replay_fallback_timer, NULL);
	}
}

/* STARTDT emniyet sayaci ve yeni kayit bildirimi ayni baslatma yolunu
 * kullanir. Yeni kayit mevcut tek atimlik sureci poll ile uyandirir; ek
 * zamanlayici veya yeniden deneme katmani yoktur. Kalici durum gonderilmemis
 * kayit araligidir. */
static void iec104_replay_start_if_pending(void)
{
	if (process_is_running(&iec104_replay_process))
	{
		return;
	}
	if (!iec104_station_is_link_active())
	{
		return;
	}
	if (0U == iec104_event_log_get_unsent_count())
	{
		return;
	}

	process_start(&iec104_replay_process, NULL);
}

static void record_done(uint16_t seq)
{
    iec104_event_log_mark_sent(seq);
    (void)iec104_event_log_sync();
}

void iec104_replay_notify(void)
{
    if (iec104_station_is_link_active() &&
        !process_is_running(&iec104_replay_process))
    {
        /* Baslatma zamanlayiciya birakilir: uretici cagrisinin icinden
         * gonderim yapilmaz. Poll, 15 s'lik beklemeyi atlatir. */
        iec104_replay_link_established();
        process_poll(&iec104_replay_fallback_timer);
    }
}

void iec104_report_din_change(uint8_t channel, bool active, cp56time2a_t time)
{
    const iec104_event_record_t record = {.kind = IEC104_EVENT_DIN_CHANGE,
        .payload.din = {.channel = channel, .active = active, .time = time}};
    uint16_t seq;
    if (!iec104_event_log_add_din(&record.payload.din, &seq))
    {
        CSLOG_ERR("DIN%u: IEC104 olay kaydi yazilamadi\r\n", (unsigned)(channel + 1U));
        return;
    }
    /* DIN kaydi bilerek dogrudan gonderilir: replay yolundan giderse her
     * canli degisimden sonra guncel DIN durumu da yeniden yayinlanirdi.
     * Yeni DIN olaylarinin kalici gunlukten cikarilmasi ayri karardir. */
    if (iec104_station_is_link_active())
    {
        (void)iec104_station_send_event_record(&record, seq, record_done);
    }
    iec104_replay_notify();
}

void iec104_report_fault_event(float fault_current, uint32_t fault_duration_ms,
                               uint8_t nominal_current_status, uint8_t power_status,
                               uint8_t type, uint8_t feeder_id, uint8_t phase_id)
{
	fault_log_t record;
	const fault_log_type_t log_type = (0U == type) ? FAULT_LOG_TYPE_TEMPORARY
	                                               : FAULT_LOG_TYPE_PERMANENT;

	/* 1) 15+15 listeleri (QOI 23/24 ariza sorgulari bunlari okur). */
	if (!fault_log_add(fault_current, fault_duration_ms, nominal_current_status,
	                   power_status, type, feeder_id, phase_id))
	{
		CSLOG_ERR("report: fault_log_add basarisiz\r\n");
		return;
	}
	(void)fault_log_sync();

	/* 2) 3 aylik kalici depo. Az once yazilan kayit olceklendirme dahil
	 *    listeden geri okunur - akim olcegi (x10) tek yerde kalsin.
	 *    add() gonderilmemis araligi yazimdan once NVRAM'de ayirir; ayrica
	 *    senkronizasyon gerekmez. */
	if (!fault_log_read_nth(feeder_id, phase_id, log_type, 0U, &record))
	{
		CSLOG_ERR("report: kayit listeden geri okunamadi\r\n");
		return;
	}

	if (!iec104_event_log_add(&record, NULL))
	{
		CSLOG_ERR("report: olay gunlugune yazilamadi\r\n");
		return;
	}

	/* 3) Kaydi replay sureci gonderir ve SCADA onayina kadar saklar. */
	iec104_replay_notify();
}

/*** end of file ***/
