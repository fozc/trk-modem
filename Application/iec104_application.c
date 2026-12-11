/**
 * @file iec104_application.c
 * @brief Embedded module implementation.
 *
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */

#define CSLOG_MODULE LOG_MOD_IEC104
#include "iec104_application.h"
#include "iec104.h"
#include "nvram.h"
#include "bsp.h"
#include "contiki.h"
#include "contiki_process.h"
#include "gsm_listener_process.h"
#include "reboot.h"
#include "iec104_replay.h"
#include "sys/pt-sem.h"

/* Replay surecinin tuttugu semafor; iec104_replay.c kullanir. Ariza sorgusu surecleri kaldirildigi icin baska
 * kullanicisi yoktur; replay, suren sorguyu iec104_event_ack_pending() ile bekler. */
struct pt_sem iec104_tx_sem;

/* C_RP_NA_1 reset zinciri: once ACT_CON hatta ciksin, sonra soket kapansin. */
#define IEC104_REBOOT_ACK_FLUSH_MS      3000U
#define IEC104_REBOOT_SOCKET_CLOSE_MS   2000U

void iec104_application_init(void)
{
    /* Semaforu 1 (Binary Mutex olarak) ilklendiriyoruz */
    PT_SEM_INIT(&iec104_tx_sem, 1);
}

void iec104_application_event_handler(iec104_event_t evt)
{
    /* Ariza kaydi sorgularini (QOI 23, 24) kutuphane yurutur (iec104_1.c run_interrogation); veriyi istasyon modulu
     * verir. Bu yuzden IEC104_EVT_SEND_TEMP_FAULTS ve IEC104_EVT_SEND_PERM_FAULTS olaylari artik gelmez. */
    if(evt == IEC104_EVT_REBOOT_REQUESTED)
    {
        /* C_RP_NA_1 (reset process, QRP=1) geldi: ACT_CON onayi TX
         * kuyruguna yazildi. Onay hatta ciksin, sonra soket kapansin,
         * en son fiziksel reset -- master t1 zaman asimi yerine temiz
         * kapanma gorur. */
        if (!process_is_running(&iec104_reboot_process)) {
            process_start(&iec104_reboot_process, NULL);
        }
    }
    else if(evt == IEC104_EVT_LINK_ACTIVATED)
    {
        /* Emniyet sayaci: STARTDT'den 15 s sonra replay kendiliginden
         * kalkar - IKM hangi GI'yi yaparsa yapsin (sertname 2.2.4.2). */
        iec104_replay_link_established();
    }
    else if(evt == IEC104_EVT_REQUEST_SOCKET_CLOSE)
    {
        gsm_listener_socket_event_handler(GSM_LISTENER_IEC104, GSM_USER_EVENT_CLOSE_SOCKET);
    }
    else if(evt == IEC104_EVT_SOCKET_CLOSED)
    {
        if(process_is_running(&iec104_replay_process)){
            process_exit(&iec104_replay_process);
        }
        if(process_is_running(&iec104_replay_fallback_timer)){
            process_exit(&iec104_replay_fallback_timer);
        }

        PT_SEM_INIT(&iec104_tx_sem, 1);
    }
}


PROCESS(iec104_reboot_process, "iec104_reboot_process");
PROCESS_THREAD(iec104_reboot_process, ev, data)
{
    (void)data;
    (void)ev;

    static struct etimer timer;

    PROCESS_BEGIN();

    etimer_set(&timer, IEC104_REBOOT_ACK_FLUSH_MS);
    PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));

    gsm_listener_socket_event_handler(GSM_LISTENER_IEC104, GSM_USER_EVENT_CLOSE_SOCKET);

    etimer_set(&timer, IEC104_REBOOT_SOCKET_CLOSE_MS);
    PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));

    reboot_system();

    PROCESS_END();
}
