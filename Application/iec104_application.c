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
#include "app_nvram.h"
#include "bsp.h"
#include "contiki.h"
#include "contiki_process.h"
#include "breaker.h"
#include "fault_log.h"
#include "gsm_listener_process.h"
#include "reboot.h"
#include "iec104_replay.h"
#include "sys/pt-sem.h"

/* Uygulama katmani yayicilarini (GI grup 3/4 + replay) birbirine
 * serilestiren semafor; iec104_replay.c de kullanir. */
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
    if(evt == IEC104_EVT_SEND_TEMP_FAULTS)
    {
        if (!process_is_running(&iec104_send_temporary_faults)) {
            process_start(&iec104_send_temporary_faults, NULL);
        }
    }
    else if(evt == IEC104_EVT_SEND_PERM_FAULTS)
    {
        if (!process_is_running(&iec104_send_permanent_faults)) {
            process_start(&iec104_send_permanent_faults, NULL);
        }
    }
    else if(evt == IEC104_EVT_REBOOT_REQUESTED)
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
        if(process_is_running(&iec104_send_temporary_faults)){
            process_exit(&iec104_send_temporary_faults);
        }
        if(process_is_running(&iec104_send_permanent_faults)){
            process_exit(&iec104_send_permanent_faults);
        }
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


PROCESS(iec104_send_temporary_faults, "iec104_send_temporary_faults");
PROCESS_THREAD(iec104_send_temporary_faults, ev, data)
{
    (void)data;

    static struct etimer timer;
    static uint8_t feeder_id;
    static phase_id_t phase_id;
    static iec104_fault_emit_state_t emit_state;

    PROCESS_EXITHANDLER({
        CSLOG("Finished sending temporary fault data for all feeders and phases. Exiting process.\r\n");
        CSLOG("%s EXIT \r\n", PROCESS_CURRENT()->name);

    });

    PROCESS_BEGIN();

    CSLOG("PROCESS %s START \r\n", PROCESS_CURRENT()->name);
    etimer_set(&timer, 100);
    feeder_id = 0;

    PT_SEM_WAIT(&iec104_send_temporary_faults.pt, &iec104_tx_sem);

    CSLOG("Starting to send temporary fault data for feeders and phases...\r\n");
    while (!iec104_send_general_interrogation_con(QOI_GROUP_3, 0U))
    {
        PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
        etimer_reset(&timer);
    }

    for(feeder_id = 0; (feeder_id < MAX_POWER_LINE_COUNT); feeder_id++)
    {
        const power_line_t *line = breaker_get_power_line_by_idx(feeder_id);
        if (line == NULL || !line->iec104.in_use) {
            continue;
        }

        for(phase_id = PHASE_L1; (phase_id < PHASE_MAX); phase_id++)
        {
            emit_state = (iec104_fault_emit_state_t){0};

            while(!iec104_emit_feeder_temporary_faults(feeder_id, phase_id,
                                                      COT_INTERROGATED_GROUP3,
                                                      &emit_state))
            {
                /* STOPDT pauses this producer; socket close exits it. */
                PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
                etimer_reset(&timer);
            }
        }
    }

    while (!iec104_send_general_interrogation_term(QOI_GROUP_3, 0U))
    {
        PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
        etimer_reset(&timer);
    }

    PT_SEM_SIGNAL(&process_pt, &iec104_tx_sem);

    /* Sorgu beklerken DIN kaydinda takilip birakan replay, yeni olay veya
     * STARTDT beklemeden kalan kayitlar icin yeniden baslatilir. STARTDT
     * emniyet sayaci hala bekliyorsa erken tetiklenmez. */
    if (!process_is_running(&iec104_replay_fallback_timer))
    {
        iec104_replay_link_established();
        process_poll(&iec104_replay_fallback_timer);
    }

    PROCESS_END();
}

PROCESS(iec104_send_permanent_faults, "iec104_send_permanent_faults");
PROCESS_THREAD(iec104_send_permanent_faults, ev, data)
{
    (void)data;

    static struct etimer timer;
    static uint8_t feeder_id;
    static phase_id_t phase_id;
    static iec104_fault_emit_state_t emit_state;

    PROCESS_EXITHANDLER({
        CSLOG("Finished sending permanent fault data for all feeders and phases. Exiting process.\r\n");
        CSLOG("%s EXIT \r\n", PROCESS_CURRENT()->name);
    });

    PROCESS_BEGIN();

    CSLOG("PROCESS %s START \r\n", PROCESS_CURRENT()->name);
    etimer_set(&timer, 100);
    feeder_id = 0;

    PT_SEM_WAIT(&iec104_send_permanent_faults.pt, &iec104_tx_sem);

    CSLOG("Starting to send permanent fault data for feeders and phases...\r\n");
    while (!iec104_send_general_interrogation_con(QOI_GROUP_4, 0U))
    {
        PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
        etimer_reset(&timer);
    }

    for(feeder_id = 0; (feeder_id < MAX_POWER_LINE_COUNT); feeder_id++)
    {
        const power_line_t *line = breaker_get_power_line_by_idx(feeder_id);
        if (line == NULL || !line->iec104.in_use) {
            continue;
        }

        for(phase_id = PHASE_L1; (phase_id < PHASE_MAX); phase_id++)
        {
            emit_state = (iec104_fault_emit_state_t){0};

            while(!iec104_emit_feeder_permanent_faults(feeder_id, phase_id,
                                                      COT_INTERROGATED_GROUP4,
                                                      &emit_state))
            {
                /* STOPDT pauses this producer; socket close exits it. */
                PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
                etimer_reset(&timer);
            }
        }
    }

    while (!iec104_send_general_interrogation_term(QOI_GROUP_4, 0U))
    {
        PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
        etimer_reset(&timer);
    }

    PT_SEM_SIGNAL(&process_pt, &iec104_tx_sem);

    /* Sorgu beklerken DIN kaydinda takilip birakan replay, yeni olay veya
     * STARTDT beklemeden kalan kayitlar icin yeniden baslatilir. STARTDT
     * emniyet sayaci hala bekliyorsa erken tetiklenmez. */
    if (!process_is_running(&iec104_replay_fallback_timer))
    {
        iec104_replay_link_established();
        process_poll(&iec104_replay_fallback_timer);
    }

    PROCESS_END();
}
