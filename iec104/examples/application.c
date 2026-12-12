/*
 * application.c
 *
 *  Created on: Dec 12, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC 104 kutuphanesinin kapsamli kullanimi: komut, saat ayari, genel sorgu, dort veri tipiyle tekli ve coklu
 * kendiliginden gonderim, pencere dolunca surdurme ve onaya bagli kayit teslimi.
 *
 * Bu dosya butun portlari kendisi tanimlar ve iec104_port.c OLMADAN derlenir. Zayif (weak) tanimi destekleyen
 * derleyicide (ELF hedefleri) iec104_port.c derlemede kalir ve yalniz gereken portlar yazilir. Desteklemeyen
 * derleyicide iec104_port.c projeye kopyalanip duzenlenir veya bu dosyadaki gibi butun portlar yazilir.
 *
 * Kutuphane kullanici verisi saklamaz. Buradaki kayit kuyrugu uygulamanindir ve ornekte RAM'dedir; enerji
 * kesintisine dayanmasi gereken kayitlar icin uygulama kuyrugu kendi kalici belleginde tutar.
 */

#include "iec104.h"
#include "iec104_port.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* ---- 1. Zorunlu portlar ---- */

static uint32_t uptime_ms = 1000U;
static size_t   sent_frame_count;

bool iec104_send_frame(const uint8_t *frame, size_t frame_len)
{
    /* Gercek uygulamada: return tcp_send(frame, frame_len); */
    (void)frame;
    (void)frame_len;
    sent_frame_count++;

    return true;
}

uint32_t iec104_get_uptime_ms(void)
{
    return uptime_ms;
}

/* ---- 2. Uygulamanin veri noktalari ---- */

#define IOA_DOOR             1001U
#define IOA_VOLTAGE_FIRST    2001U
#define IOA_STATE_FIRST      3001U
#define IOA_CURRENT_FIRST    4000U
#define IOA_RELAY            5000U
#define IOA_EVENT            6001U

#define VOLTAGE_COUNT        3U
#define CURRENT_COUNT        40U

static bool               relay_state;
static bool               is_clock_set;
static iec104_m_sp_na_1_t door = { .ioa = IOA_DOOR, .value = true };
static iec104_m_me_nc_1_t voltages[VOLTAGE_COUNT] =
{
    { .ioa = IOA_VOLTAGE_FIRST, .value = 230.5f },
    { .ioa = IOA_VOLTAGE_FIRST + 1U, .value = 231.2f },
    { .ioa = IOA_VOLTAGE_FIRST + 2U, .value = 229.8f }
};

/* ---- 3. Istege bagli portlar: komut, saat, genel sorgu ---- */

/* Uygulamanin destekledigi komut tipleri tek yerde. Burada olmayan tip COT 44 ile reddedilir. */
bool iec104_is_type_supported(uint8_t type_id)
{
    switch (type_id)
    {
        case IEC104_ASDU_TYPE_C_SC_NA_1:
        case IEC104_ASDU_TYPE_C_IC_NA_1:
        case IEC104_ASDU_TYPE_C_CS_NA_1:
            return true;

        default:
            return false;
    }
}

/* Tek komut (C_SC_NA_1): hangi IOA'nin komut noktasi oldugu ve komutun uygulanmasi. */
bool iec104_is_c_sc_na_1_supported(uint32_t ioa)
{
    return ioa == IOA_RELAY;
}

bool iec104_execute_c_sc_na_1(uint32_t ioa, bool value)
{
    (void)ioa;
    relay_state = value;        /* Gercek uygulamada: relay_set(value) */

    return true;
}

/* Saat esitleme (C_CS_NA_1): alanlari kutuphane dogrular; uygulama RTC'ye yazar. */
bool iec104_set_clock(const iec104_cp56time2a_t *time)
{
    (void)time;                 /* Gercek uygulamada: rtc_write(time->year, time->month, ...) */
    is_clock_set = true;

    return true;
}

/* Genel sorgu (C_IC_NA_1): kutuphane ACT_CON, veri ve ACT_TERM sirasini yurutur; uygulama veri kumelerini verir. */
bool iec104_is_interrogation_supported(uint8_t qoi)
{
    return qoi == IEC104_FRAME_QOI_STATION;
}

iec104_data_status_t iec104_get_interrogation_data(uint8_t qoi, size_t data_index, iec104_data_set_t *data)
{
    (void)qoi;

    switch (data_index)
    {
        case 0U:
            *data = (iec104_data_set_t){ IEC104_ASDU_TYPE_M_SP_NA_1, &door, 1U };
            return IEC104_DATA_OK;

        case 1U:
            *data = (iec104_data_set_t){ IEC104_ASDU_TYPE_M_ME_NC_1, voltages, VOLTAGE_COUNT };
            return IEC104_DATA_OK;

        default:
            return IEC104_DATA_END;
    }
}

/* Bu ornekte kullanilmayan portlar. Zayif tanimi destekleyen derleyicide yazilmalari gerekmez. */
iec104_cp56time2a_t iec104_get_clock(void)
{
    return (iec104_cp56time2a_t){ .status = IEC104_CP56TIME2A_SOURCE_INVALID };
}

bool iec104_is_c_rp_na_1_supported(uint32_t ioa)
{
    (void)ioa;

    return false;
}

iec104_data_status_t iec104_get_publish_data(uint8_t publish_id, size_t data_index, iec104_data_set_t *data)
{
    (void)publish_id;
    (void)data_index;
    (void)data;

    return IEC104_DATA_END;
}

/* ---- 4. Pencereden buyuk dizi: uygulama yalniz kaldigi indeksi tutar ---- */

static iec104_m_me_tf_1_t currents[CURRENT_COUNT];
static size_t             current_offset;

/* true: butun olcumler gitti. BUSY'de sonraki cagri kaldigi yerden surer; kodlanamayan olcum atlanir. */
static bool send_currents(void)
{
    const iec104_send_result_t result = iec104_send_m_me_tf_1(IEC104_FRAME_COT_SPONTANEOUS, &currents[current_offset],
                                                              CURRENT_COUNT - current_offset);

    current_offset += result.sent;

    if (result.status == IEC104_SEND_INVALID) {
        current_offset++;       /* Bu ornegin karari: bozuk olcumu atla, kalanini sonraki cagrida gonder. */
    }

    return current_offset >= CURRENT_COUNT;
}

/* ---- 5. Onaya bagli kayit teslimi: kuyruk uygulamanin, onay izleme kutuphanenin ---- */

#define EVENT_QUEUE_LEN    4U

static iec104_m_sp_tb_1_t event_queue[EVENT_QUEUE_LEN];
static size_t             event_count;
static size_t             dropped_event_count;
static bool               is_event_sent;

/* Oturum kapaninca onayi gelmemis kaydin gonderim durumu silinir; kayit yeni oturumda yeniden gonderilir.
 * STOPDT oturumu kapatmaz: kutuphane gonderdigi cerceveyi ve onay izlemesini korur, SCADA onayi STOPDT sirasinda
 * da gelebilir. Bu yuzden "yeniden gonder" karari aktarim durumuna (iec104_is_link_active) degil oturumun
 * kapanisina baglanir. Oturum iki yoldan kapanir: kutuphane kapatir (zaman asimi, protokol hatasi) ve asagidaki
 * olayi bildirir; ya da TCP baglantisi kopar ve uygulama iec104_close() cagirir. */
void iec104_handle_event(iec104_port_event_t event)
{
    if (event == IEC104_PORT_EVENT_CLOSED) {
        is_event_sent = false;
    }
}

/* Tasima katmani TCP baglantisinin koptugunu bildirince cagrilir. */
static void handle_tcp_closed(void)
{
    iec104_close();
    is_event_sent = false;
}

static void pop_event(void)
{
    event_count--;
    (void)memmove(&event_queue[0], &event_queue[1], event_count * sizeof(event_queue[0]));
    is_event_sent = false;
}

/* Ana donguden cagrilir. Gonderilen kayit yalniz SCADA onayi gelince kuyruktan cikar; kodlanamayan kayit hic
 * gonderilemeyecegi icin sayilir ve atilir. */
static void process_event_queue(void)
{
    if (event_count == 0U) {
        return;
    }

    if (!is_event_sent)
    {
        const iec104_send_result_t result = iec104_send_m_sp_tb_1(IEC104_FRAME_COT_SPONTANEOUS, &event_queue[0], 1U);

        if (result.status == IEC104_SEND_OK)
        {
            /* Cerceve TX'e verildi; SCADA onayi ayrica izlenir. */
            iec104_track_ack();
            is_event_sent = true;
        }
        else if (result.status == IEC104_SEND_INVALID)
        {
            /* Kayit hic gonderilemez; kuyrugun basini tikamasin. Karar uygulamanin: burada sayilir ve atilir. */
            dropped_event_count++;
            pop_event();
        }
        else
        {
            /* BUSY: baglanti yok veya pencere dolu; kayit kuyrukta bekler. */
        }
    }
    else if (iec104_is_tracked_ack_received())
    {
        pop_event();
    }
    else
    {
        /* Onay bekleniyor. STOPDT sirasinda da beklenir; oturum kapanirsa iec104_handle_event() durumu siler. */
    }
}

/* ---- 6. Ornegi calistiran SCADA taklidi ---- */

static uint16_t acked_count;        /* SCADA'nin onayladigi I cercevesi sayisi: N(R). */
static uint16_t command_count;      /* SCADA'nin gonderdigi I cercevesi sayisi: N(S). */

static void receive(const uint8_t *data, size_t length)
{
    iec104_receive(data, length);
    iec104_poll();
}

/* U cercevesi: STARTDT_ACT (0x07) veya STOPDT_ACT (0x13). Sira numaralari ayni oturumda surer. */
static void scada_u_frame(uint8_t command)
{
    const uint8_t u_frame[] = { 0x68U, 0x04U, command, 0x00U, 0x00U, 0x00U };

    receive(u_frame, sizeof(u_frame));
}

/* Yeni TCP oturumunun ilk STARTDT'si: sira numaralari sifirdan baslar. */
static void scada_start(void)
{
    acked_count   = 0U;
    command_count = 0U;
    scada_u_frame(0x07U);
}

/* S cercevesi: SCADA o ana kadar aldigi frame_count I cercevesini onaylar. */
static void scada_ack(uint16_t frame_count)
{
    acked_count = (uint16_t)(acked_count + frame_count);

    const uint8_t s_frame[] =
    {
        0x68U, 0x04U, 0x01U, 0x00U, (uint8_t)(acked_count << 1U), (uint8_t)(acked_count >> 7U)
    };

    receive(s_frame, sizeof(s_frame));
}

/* Tek nesneli komut ASDU'su (CA=1, COT=6) I cercevesi olarak verilir. */
static void scada_command(uint8_t type_id, uint32_t ioa, const uint8_t *body, uint8_t body_len)
{
    uint8_t frame[32] =
    {
        0x68U, (uint8_t)(13U + body_len), (uint8_t)(command_count << 1U), (uint8_t)(command_count >> 7U),
        (uint8_t)(acked_count << 1U), (uint8_t)(acked_count >> 7U), type_id, 0x01U, IEC104_FRAME_COT_ACT, 0x00U,
        0x01U, 0x00U, (uint8_t)ioa, (uint8_t)(ioa >> 8U), (uint8_t)(ioa >> 16U)
    };

    (void)memcpy(&frame[15], body, body_len);
    command_count++;
    receive(frame, (size_t)15U + body_len);
}

/* Ornegin kendi denetimi: beklenmeyen ilk adimin sira numarasi cikis kodu olur (0: butun adimlar dogru). */
static uint8_t step_count;
static uint8_t failed_step;

static bool check(bool is_ok, const char *step)
{
    (void)step;
    step_count++;

    if (!is_ok && (failed_step == 0U)) {
        failed_step = step_count;
    }

    return is_ok;
}

int main(void)
{
    /* k=2: pencere dolmasini gostermek icin kucuk tutulmustur. */
    const iec104_protocol_config_t config =
    {
        .common_address = 1U, .k = 2U, .w = 1U, .t1_ms = 15000U, .t2_ms = 10000U, .t3_ms = 20000U
    };
    /* Zaman etiketini uygulama verir (kendi RTC'sinden). */
    const iec104_cp56time2a_t stamp   = { .year = 26U, .month = 12U, .day = 12U, .hour = 21U, .minute = 30U };
    bool                      is_pass = true;

    if (!iec104_init(&config) || !iec104_open()) {
        return 1;
    }

    scada_start();
    scada_ack(1U);                                              /* M_EI_NA_1 */
    is_pass = check(iec104_is_link_active(), "aktarim acildi") && is_pass;

    /* Tekli gonderim: M_SP_NA_1 */
    iec104_send_result_t result = iec104_send_m_sp_na_1(IEC104_FRAME_COT_SPONTANEOUS, &door, 1U);

    is_pass = check((result.status == IEC104_SEND_OK) && (result.sent == 1U), "M_SP_NA_1 tekli") && is_pass;
    scada_ack(1U);

    /* Coklu gonderim: M_SP_TB_1 */
    const iec104_m_sp_tb_1_t states[] =
    {
        { .ioa = IOA_STATE_FIRST, .value = true, .timestamp = stamp },
        { .ioa = IOA_STATE_FIRST + 1U, .value = false, .timestamp = stamp }
    };

    result  = iec104_send_m_sp_tb_1(IEC104_FRAME_COT_SPONTANEOUS, states, 2U);
    is_pass = check((result.status == IEC104_SEND_OK) && (result.sent == 2U), "M_SP_TB_1 coklu") && is_pass;
    scada_ack(1U);

    /* Coklu gonderim: M_ME_NC_1 */
    result  = iec104_send_m_me_nc_1(IEC104_FRAME_COT_SPONTANEOUS, voltages, VOLTAGE_COUNT);
    is_pass = check((result.status == IEC104_SEND_OK) && (result.sent == VOLTAGE_COUNT), "M_ME_NC_1 coklu") && is_pass;
    scada_ack(1U);

    /* Pencereden buyuk dizi: M_ME_TF_1, 40 olcum = 3 cerceve, pencere 2 cerceve */
    for (size_t i = 0U; i < CURRENT_COUNT; i++) {
        currents[i] = (iec104_m_me_tf_1_t){ .ioa = IOA_CURRENT_FIRST + (uint32_t)i, .value = (float)i,
                                            .timestamp = stamp };
    }

    is_pass = check(!send_currents() && (current_offset == 32U), "M_ME_TF_1: pencere doldu, 32 olcum gitti") &&
              is_pass;
    scada_ack(2U);
    is_pass = check(send_currents(), "M_ME_TF_1: onaydan sonra kalan 8 olcum gitti") && is_pass;
    scada_ack(1U);

    /* Kayit teslimi: onay gelene kadar kuyrukta kalir */
    event_queue[0] = (iec104_m_sp_tb_1_t){ .ioa = IOA_EVENT, .value = true, .timestamp = stamp };
    event_count    = 1U;
    process_event_queue();
    process_event_queue();
    is_pass = check(event_count == 1U, "kayit gonderildi, onay yok: kuyrukta") && is_pass;
    scada_ack(1U);
    process_event_queue();
    is_pass = check(event_count == 0U, "kayit onaylandi: kuyruktan cikti") && is_pass;

    /* Kodlanamayan kayit: gonderilmis sayilmaz, uygulama kararini kendi verir */
    event_queue[0] = (iec104_m_sp_tb_1_t){ .ioa = 0x01000000U, .value = true, .timestamp = stamp };
    event_count    = 1U;

    const size_t frames_before = sent_frame_count;

    process_event_queue();
    is_pass = check((sent_frame_count == frames_before) && (dropped_event_count == 1U) && (event_count == 0U),
                    "kodlanamayan kayit: cerceve yok, uygulama atti") && is_pass;

    /* Genel sorgu: ACT_CON, iki veri cercevesi, ACT_TERM */
    const uint8_t qoi_station[] = { IEC104_FRAME_QOI_STATION };
    const size_t  before_query  = sent_frame_count;

    scada_command(IEC104_ASDU_TYPE_C_IC_NA_1, 0U, qoi_station, 1U);
    for (size_t turn = 0U; turn < 4U; turn++) {
        scada_ack(1U);
    }

    /* Dort I cercevesi ve SCADA'nin komutunu onaylayan bir S cercevesi (w=1). */
    is_pass = check((sent_frame_count - before_query) == 5U, "genel sorgu: 4 I cercevesi") && is_pass;

    /* Tek komut: role */
    const uint8_t sco_on[] = { 0x01U };

    scada_command(IEC104_ASDU_TYPE_C_SC_NA_1, IOA_RELAY, sco_on, 1U);
    scada_ack(2U);                                              /* ACT_CON ve ACT_TERM */
    is_pass = check(relay_state, "C_SC_NA_1: role cekildi") && is_pass;

    /* Saat esitleme: 2026-12-12 21:30:00.000 */
    const uint8_t time_body[] = { 0x00U, 0x00U, 30U, 21U, 12U, 12U, 26U };

    scada_command(IEC104_ASDU_TYPE_C_CS_NA_1, 0U, time_body, 7U);
    scada_ack(1U);
    is_pass = check(is_clock_set, "C_CS_NA_1: saat ayarlandi") && is_pass;

    /* STOPDT oturum kapanisi degildir: onay STOPDT sirasinda gelir, kayit STARTDT sonrasi yeniden gonderilmez */
    event_queue[0] = (iec104_m_sp_tb_1_t){ .ioa = IOA_EVENT, .value = true, .timestamp = stamp };
    event_count    = 1U;
    process_event_queue();
    scada_u_frame(0x13U);                                       /* STOPDT_ACT */
    process_event_queue();
    is_pass = check((event_count == 1U) && is_event_sent, "STOPDT: kayit gonderilmis olarak bekliyor") && is_pass;
    scada_ack(1U);
    process_event_queue();
    is_pass = check(event_count == 0U, "STOPDT sirasinda onay geldi: kuyruktan cikti") && is_pass;
    scada_u_frame(0x07U);                                       /* STARTDT_ACT */

    const size_t after_startdt = sent_frame_count;

    process_event_queue();
    is_pass = check(sent_frame_count == after_startdt, "STARTDT sonrasi kayit yeniden gonderilmedi") && is_pass;

    /* Baglanti kopmasi: onay gelmeyen kayit yeni baglantida yeniden gonderilir */
    event_queue[0] = (iec104_m_sp_tb_1_t){ .ioa = IOA_EVENT, .value = false, .timestamp = stamp };
    event_count    = 1U;
    process_event_queue();
    handle_tcp_closed();                                        /* TCP baglantisi koptu */
    process_event_queue();
    is_pass = check((event_count == 1U) && !is_event_sent, "baglanti koptu: kayit kuyrukta") && is_pass;

    if (!iec104_open()) {
        return 1;
    }

    scada_start();
    scada_ack(1U);
    process_event_queue();
    scada_ack(1U);
    process_event_queue();
    is_pass = check(event_count == 0U, "yeni baglanti: kayit gonderildi ve onaylandi") && is_pass;

    return is_pass ? 0 : (int)failed_step;
}

/*** end of file ***/
