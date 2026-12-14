/**
 * @file iec104.c
 * @brief Legacy IEC104 slave protocol and product data publication.
 * Created on: Jul 26, 2025
 * Author: Fatih Ozcan
 *         fatihozcan@gmail.com
 */
#define CSLOG_MODULE LOG_MOD_IEC104
#include "iec104.h"
#include "cp56time2a.h"
#include <string.h>
#include "breaker.h"
#include "time_service.h"
#include "bsp.h"
#include "rtc.h"
#include "iec104_util.h"
#include "fault_log.h"
#include "iec104_config.h"

static const uint8_t supported_command_types[] = {
    C_SC_NA_1,
    C_IC_NA_1, // 100, Interrogation Command
	C_CS_NA_1, // 103, clock synchronization command
	C_RP_NA_1, // 105, reset process command
    C_TS_TA_1 // 107, application test: echo TSC and CP56Time2a
};

/* Bir SRECV yigini (1024 B) ile bekleyen en buyuk parcali APDU (254 B) ayni
 * anda sigmalidir; aksi halde TCP segment sinirinda kare kaybi olur. */
#define IEC104_RX_BUFFER_SIZE 1280U

static uint8_t iec104_rx_buffer[IEC104_RX_BUFFER_SIZE] = {0};
static uint16_t iec104_rx_buffer_len = 0;

static iec104_io_t iec_io = {0};
static iec104_close_reason_t close_reason;

static iec104_package_t package = {0};
static bool package_ready = false;
 
static uint16_t receive_sn = 0; //receive_squence_number, scadadan alinan paket sayisi, 15-bit
static uint16_t send_sn = 0;    //send_squence_number, rtu'nun gonderdigi paket sayisi, 15-bit
static uint16_t ack_sn = 0;    // Scada'nin onayladigi son paket numarasi, 15-bit
/* ACK parsing, event submission and tick run in cooperative process
 * context. No ISR accesses this transaction. */
static struct
{
    uint16_t record_id;
    uint16_t end_sn;
    iec104_event_ack_fn_t on_ack;
    uint8_t pending_frame[sizeof(apci_header_t) + sizeof(asdu_header_t) +
                          2U * sizeof(m_sp_tb_1_t)];
    uint8_t pending_len;
} event_ack;
_Static_assert(sizeof(event_ack.pending_frame) == 34U,
               "Trailing fault frame wire size");
 
// Gonderilen I-frame paketlere Onay almadan maksimum gonderilecek mesaj sayisi. Doldugunda t1 sure sonunda tekrar gonderim yapilir.
 static uint16_t k_counter = 0; // Henuz SCADA'dan ACK alinmamis I-frame sayisi
//Alinan I-frame paketlere onay gondermeden alinabilecek  maksimum mesaj sayisi. Doldugunda hemen onay gonderilmeli. Eger sayi t2 suresine kadar dolmaz ise t2 suresi sonunda onay gonderilmeli
static uint16_t w_counter = 0; // Henuz ACK gondermedigimiz alinan I-frame sayisi
 
static uint32_t t0_timer = 0;
/* K is uint8_t (up to 255). Indexing by the low sequence byte also
 * works across the 15-bit N(S) wrap. Store timestamps, never frame copies.
 * Owned by the cooperative protocol context; no ISR accesses this table. */
#define IEC104_ACK_TIME_SLOTS 256U
static uint32_t sent_at[IEC104_ACK_TIME_SLOTS];
static uint32_t protocol_tick;
static uint32_t t2_timer = 0;
static uint32_t t3_timer = 0;

/* TESTFR_ACT gonderiminden bu yana gecen sure. Ayri tutulur: t3 her gelen
 * kareyle sifirlanir ve CON zaman asimini asla tetiklemezdi. */
static uint32_t testfr_timer = 0;

static uint32_t periodical_send_interval = 0;

typedef enum
{
    PERIODIC_CURRENT,
    PERIODIC_ENERGY,
    PERIODIC_LOAD,
    PERIODIC_RF,
    PERIODIC_KIND_COUNT,
    /* GI-only family; periodic output still contains the first four. */
    LIVE_TRIP_FAILED = PERIODIC_KIND_COUNT
} periodic_kind_t;

#define PERIODIC_IDLE (MAX_POWER_LINE_COUNT * PERIODIC_KIND_COUNT)
_Static_assert(UINT8_MAX >= PERIODIC_IDLE, "Periodic cursor must fit");
/* Cooperative protocol context; no ISR accesses this cursor. */
static uint8_t periodic_next = PERIODIC_IDLE;
/* Resume the current RF/alarm snapshot after transport/window rejection. */
static uint8_t rf_snapshot_next;
static uint8_t battery_previous;
static bool battery_sent;

/* Secim ve DIN olaylari IEC104 oturumuna aittir. */
typedef struct
{
    bool selected;
    bool on;
    uint8_t originator;
    uint32_t selected_at;
} relay_selection_t;

_Static_assert(IEC104_RELAY_COUNT == 2U, "IEC104 relay lookup expects two channels");
static relay_selection_t relay_selection[IEC104_RELAY_COUNT];

/* One bounded command reply; a second blocked request closes the session. */
static struct
{
    uint8_t frame[sizeof(iec104_package_t)];
    uint16_t length;
    uint32_t queued_at;
    bool request_reboot;
    /* Kuyruktaki ACT_CON gidince ayni kare ACT_TERM olarak yeniden beklenir. */
    bool has_termination;
} command_reply;
 
static cp56time2a_t last_clock_sync_time = {0};
static iec104_config_t config = {0};
static iec104_local_io_config_t local_io = IEC104_LOCAL_IO_DEFAULTS;

static bool wait_for_testfr_con = false; /* TESTFR_CON paketi bekleniyor mu? */
static bool session_started;
static bool initialization_pending;
static bool link_active = false; /* SCADA ile STARTDT suresci tamamlandi mi? */
/* STOPDT_CON waits for outstanding I-frame acknowledgements. */
static bool stopdt_pending = false;

/* Islenen son komutun OA'si; onaylar ve sorgulama cevaplari bununla doner. */
static uint8_t response_originator_address = 0;

/* One interrogation, owned by the cooperative protocol/application paths. */
typedef enum
{
    INTERROGATION_IDLE,
    INTERROGATION_CONFIRM,
    INTERROGATION_DATA,
    INTERROGATION_TERMINATE
} interrogation_stage_t;

static struct
{
    interrogation_stage_t stage;
    uint8_t qoi;
    uint8_t originator_address;
    uint8_t next;
} interrogation;

static void poll_interrogation(void);
static void poll_stopdt(void);
static void poll_command_reply(void);
static bool send_command_reply(const uint8_t *data, uint16_t length, bool request_reboot);
static void poll_event_record(void);
static bool send_battery_warning(cause_of_transmission_t cause);
static bool configured_ioa_overlaps(bool (*overlaps)(uint32_t first, uint32_t length), bool active_lines_only);
static bool relay_or_din_ioa_in_range(uint32_t first, uint32_t length);

static void iec104_send_periodic_update(void);
bool iec104_send_phase_currents(cause_of_transmission_t cause);
bool iec104_send_energy_states(cause_of_transmission_t cause);
bool iec104_send_load_current_states(cause_of_transmission_t cause);
bool iec104_send_rf_communication_states(cause_of_transmission_t cause);
/* Feeder+phase filtreli alternatifler (henuz kullanilmiyor) */
void iec104_send_phase_currents_for(uint8_t feeder_id, uint8_t phase, cause_of_transmission_t cause);
void iec104_send_energy_states_for(uint8_t feeder_id, uint8_t phase, cause_of_transmission_t cause);
void iec104_send_load_current_states_for(uint8_t feeder_id, uint8_t phase, cause_of_transmission_t cause);
void iec104_send_rf_communication_states_for(uint8_t feeder_id, uint8_t phase, cause_of_transmission_t cause);

void iec104_tick(void)
{
	if (!session_started){
		return;
	}

	if(w_counter > 0){
		t2_timer++;
	}
    t3_timer++;

    if(wait_for_testfr_con){
        testfr_timer++;
    }

    protocol_tick++;

    if (periodical_send_interval < config.periodical_send_interval)
    {
        periodical_send_interval++;
    }

}

static inline bool iec104_is_i_format(const iec104_package_t *packet) {
    return (packet->frame.apci.control_field[0] & 0x01) == 0;
}

static inline bool iec104_is_s_format(const iec104_package_t *packet) {
    return (packet->frame.apci.control_field[0] & 0x03) == 0x01;
}

static inline bool iec104_is_u_format(const iec104_package_t *packet) {
    return (packet->frame.apci.control_field[0] & 0x03) == 0x03;
}

static void notify_event(iec104_event_t evt)
{
    if(NULL != iec_io.on_event)
    {
        iec_io.on_event(evt);
    }
}

void iec104_set_sbo_state(bool is_active)
{
	config.is_sbo_active = is_active;
}

bool iec104_get_sbo_state(void)
{
	return config.is_sbo_active;
}

bool iec104_is_link_active(void)
{
	return link_active;
}
 
static bool iec104_send(const uint8_t *data, size_t length)
{
	const iec104_package_t * pkt = (const iec104_package_t *)data;
	const bool is_i_frame = iec104_is_i_format(pkt);

	/* STOPDT sonrasi yeni kullanici verisi kuyruga alinmaz. Kuyrukta bekleyen
	 * kareler akmaya devam eder; atilmalari N(S) ucurumu birakirdi. */
	if(is_i_frame && !link_active)
	{
		CSLOG_WARN("Link is not active, I-frame not queued\r\n");
		return false;
	}

	if(is_i_frame && (k_counter >= config.k_max))
	{
		CSLOG_ERR("Window full, cannot send more I-frames\r\n");
		return false;
	}

	if(NULL == iec_io.send)
	{
		CSLOG_ERR("No transport bound, frame dropped\r\n");
		return false;
	}

	/* Sayaclar yalnizca kare gercekten tasiyiciya teslim edildiginde ilerler;
	 * aksi halde master, hic gonderilmemis bir N(S) bekler. */
	if(iec_io.send(data, (uint16_t)length) != 0)
	{
		CSLOG_ERR("Transport rejected frame (%u bytes)\r\n", (unsigned)length);
		return false;
	}

	if(is_i_frame)
	{
        sent_at[send_sn % IEC104_ACK_TIME_SLOTS] = protocol_tick;
		k_counter++;
		send_sn = (send_sn + 1) & 0x7FFF; // 15-bit maskeleme

		// I-Frame gondererek karsi tarafi onaylamis olduk
		w_counter = 0;
		t2_timer = 0;
	}

	return true;
}

/* Sayac tasimayan APCI-only kareler (U/S formatinda sabit diziler) icin. */
static bool iec104_send_raw(const uint8_t *data, uint16_t length)
{
	if(NULL == iec_io.send)
	{
		CSLOG_ERR("No transport bound, frame dropped\r\n");
		return false;
	}

	if(iec_io.send(data, length) != 0)
	{
		CSLOG_ERR("Transport rejected U-frame (%u bytes)\r\n", (unsigned)length);
		return false;
	}

	return true;
}

static int send_package(const uint8_t *data, uint16_t length)
{
    CSLOG("Data sended (%d bytes): ", length);
    for (uint16_t i = 0; i < length; i++) {
        CSLOG_NODT("%02X ", data[i]);
    }
    CSLOG_NODT("\r\n");

    return 0;
}

void iec104_set_originator_address(uint8_t address)
{
    config.originator_address = address;
}

void iec104_set_common_address(uint16_t address)
{
    config.common_address = address;
}

/* Wire fields retain their existing low-bit encoding explicitly. */
static inline i_format_control_t make_iframe_control(uint16_t send_seq, uint16_t receive_seq)
{
    return (i_format_control_t){
        .format = 0x00, // I-Format
        .send_seq = send_seq & 0x7FFFU,
        .format2 = 0x00, // I-Format
        .receive_seq = receive_seq & 0x7FFFU
    };
}

/**
 * @brief Close a failed protocol session without consuming durable events.
 */
static void close_protocol_session(iec104_close_reason_t reason)
{
    /* TCP kapanisi asenkron tamamlanir. Ilk nedeni sonraki RX hatalariyla
     * ezme; soket sahibi nedeni okuduktan sonra iec104_reset() temizler. */
    const iec104_close_reason_t first_reason = close_reason == IEC104_CLOSE_NONE ? reason : close_reason;
    iec104_reset();
    close_reason = first_reason;
    notify_event(IEC104_EVT_REQUEST_SOCKET_CLOSE);
}

iec104_close_reason_t iec104_get_close_reason(void)
{
    return close_reason;
}

/**
 * @brief Submit a command reply now, or retain one frame until K/TX permits.
 * @param data Complete response APDU; copied before returning if blocked.
 * @param length APDU length, bounded by the validated request or fixed reply size.
 * @param request_reboot Request application reboot after transport acceptance.
 * @return True if accepted or retained; false if another reply already occupies the slot.
 * @note A queued reply has no assigned N(S); control fields are rebuilt on retry.
 *       Reboot is requested only after the positive confirmation is accepted.
 */
static bool send_command_reply(const uint8_t *data, uint16_t length, bool request_reboot)
{
    if (command_reply.length != 0U)
    {
        close_protocol_session(IEC104_CLOSE_REPLY_OVERLOAD);
        return false;
    }
    if (iec104_send(data, length))
    {
        if (request_reboot)
        {
            notify_event(IEC104_EVT_REBOOT_REQUESTED);
        }
        return true;
    }
    (void)memcpy(command_reply.frame, data, length);
    command_reply.length = length;
    command_reply.queued_at = protocol_tick;
    command_reply.request_reboot = request_reboot;
    return true;
}

static void poll_command_reply(void)
{
    if (command_reply.length == 0U)
    {
        return;
    }
    if ((protocol_tick - command_reply.queued_at) >= config.t1_max)
    {
        close_protocol_session(IEC104_CLOSE_REPLY_TIMEOUT);
        return;
    }
    if (!link_active)
    {
        return;
    }
    const i_format_control_t control = make_iframe_control(send_sn, receive_sn);
    (void)memcpy(&command_reply.frame[2], &control, sizeof(control));
    if (!iec104_send(command_reply.frame, command_reply.length))
    {
        return;
    }

    if (command_reply.has_termination)
    {
        /* Bit alani yerlesimine dayanmamak icin COT paket yapisi uzerinden yazilir. */
        iec104_package_t termination = {0};
        (void)memcpy(termination.data, command_reply.frame, command_reply.length);
        termination.frame.asdu_header.cot.cause = COT_ACTIVATION_TERM;
        (void)memcpy(command_reply.frame, termination.data, command_reply.length);
        command_reply.has_termination = false;
        command_reply.queued_at = protocol_tick;
        return;
    }

    const bool request_reboot = command_reply.request_reboot;
    command_reply.length = 0U;
    if (request_reboot) {
        notify_event(IEC104_EVT_REBOOT_REQUESTED);
    }
}

/* Quality flag bit positions: BL(4), SB(5), NT(6), IV(7). */
static inline siq_t make_siq(uint8_t value, uint8_t quality)
{
    return (siq_t){
        .spi         = (uint8_t)(value & 0x01U),
        .blocked     = (uint8_t)((quality >> 4) & 0x01U),
        .substituted = (uint8_t)((quality >> 5) & 0x01U),
        .not_topical = (uint8_t)((quality >> 6) & 0x01U),
        .invalid     = ((quality >> 7) & 0x01U)
    };
}

static inline diq_t make_diq(uint8_t value, uint8_t quality)
{
    return (diq_t){
        .dpi         = (uint8_t)(value & 0x03U),
        .blocked     = (uint8_t)((quality >> 4) & 0x01U),
        .substituted = (uint8_t)((quality >> 5) & 0x01U),
        .not_topical = (uint8_t)((quality >> 6) & 0x01U),
        .invalid     = ((quality >> 7) & 0x01U)
    };
}

static inline asdu_header_t make_asdu_header(uint8_t type_id, cot_t cot, uint16_t own_originator_address, uint16_t common_address,
                                             uint8_t vsq_number_of_objects, uint8_t vsq_sq_bit)
{
    /* Komut onaylari ve sorgulama cevaplari, istegi yapan master'in OA'si
     * ile doner (IEC 60870-5-101 7.2.3: onay dogru master'a yonlenmeli);
     * kendiliginden gonderimlerde istasyonun kendi OA'si kullanilir. */
    const uint8_t originator_address = (COT_SPONTANEOUS == cot.cause)
                                     ? (uint8_t)own_originator_address
                                     : response_originator_address;

    return (asdu_header_t){
        .type_id = type_id,
        .cot = cot,
        .originator_address =
            ((INTERROGATION_IDLE != interrogation.stage) &&
             (cot.cause == interrogation.qoi)) ?
            interrogation.originator_address : originator_address,
        .common_asdu_address = common_address,
        .vsq = {
            .number_of_objects = vsq_number_of_objects & 0x7FU, // 1: single object, != 1: multiple objects
            .sq_bit = vsq_sq_bit & 0x01U // 1: Single object, 0: multiple objects, sq=1 ise IOA'lar arsisik tek IOA gonderilir, sq=0 ise her obje icin ayri IOA var
        }
    };
}

void iec104_init(const iec104_io_t *io_cfg, const iec104_config_t *iec104_config)
{
    local_io = (iec104_local_io_config_t)IEC104_LOCAL_IO_DEFAULTS;
	if(io_cfg){
		iec_io = *io_cfg;
	}else{
		iec_io.send = send_package;
	}

    if(iec104_config == NULL){
    	CSLOG_WARN("Error: iec104_config is NULL, using default config\r\n");
        config = (iec104_config_t){
            .periodical_send_interval = 0U, /* Disabled without configuration. */
            .t0_max = 30,  //  [1-255 sec, def:30s] Baglanti kurma zaman asimi, RTU'da onemsiz(?) [1-255 saniye]
            .t1_max = 45,  //  [1-255 sec, def:15s] Onay zaman asimi. RTU I-frame gonderdikten sonra baslar, sure sonuna kadar scada'dan onay gelmesi lazim, gelmezse paket kaybolmus denilir, tekrar gonderim yapilir. Belirli sayida tekrar gonderimden sonra  ack alamaz ise bagantiyi koparir
            .t2_max = 30,  //  [1-255 sec, def:10s] Bir istasyonun (RTU veya SCADA) aldigi I-frame paketlerine onay gondermek icin bekleyebilecegi maks sure
            .t3_max = IEC104_T3_DEFAULT_SECONDS,
            .k_max = 64,   //  [1-32767,   def:12 ] Send-window-limit: Max number of unacknowledged I format frames
            .w_max = 32,    // [1-32767,    def:8  ] W, alim penceresi siniri: Max number of unacknowledged I format frames to be received
            .sbo_execute_timeout = 30, // seconds. Time between SBO select and execute command
            .is_sbo_active = 0, // 0: Not active, 1: Active
            .originator_address = 1,
            .common_address = 1,
        };
    }else{
         config = *iec104_config;
    }
   

    if ((IEC104_T3_MIN_SECONDS > config.t3_max) ||
        (IEC104_T3_MAX_SECONDS < config.t3_max))
    {
        config.t3_max = IEC104_T3_DEFAULT_SECONDS;
    }

    // k > w secilmeli
    k_counter = 0;
    protocol_tick = 0U;

    w_counter = 0;
    t2_timer = 0;

    iec104_reset();

    //Tum strcut yapilarinin boyutlarini kontrol et, compile time hatasi ver
	_Static_assert (sizeof(apci_header_t) == 6, "APCI Header size is not 6 bytes " );
	_Static_assert(sizeof(asdu_header_t) == 6, "ASDU Header size is not 7 bytes");
	_Static_assert(sizeof(cot_t) == 1, "Cause of Transmission size is not 1 byte");
	_Static_assert(sizeof(vsq_t) == 1, "Variable Structure Qualifier size is not 1 byte");
    _Static_assert(sizeof(ioa_3byte_t) == 3, "Information Object Address size is not 3 bytes");
	_Static_assert(sizeof(i_format_control_t) == 4, "I-Format Control size is not 4 bytes");
    _Static_assert(sizeof(s_format_control_t) == 4, "S-Format Control size is not 4 bytes");
    _Static_assert(sizeof(u_format_control_t) == 4, "U-Format Control size is not 4 bytes");
    _Static_assert(sizeof(iec104_package_t) == 255, "IEC104 Package size is not 255 bytes ");
 
    //Object yapilarinin boyutlarini kontrol et, compile time hatasi ver
    _Static_assert(sizeof(siq_t) == 1, "Single Point Information with Quality descriptor size is not 1 bytes");
    _Static_assert(sizeof(diq_t) == 1, "Double Point Information with Quality descriptor size is not 1 bytes");
    _Static_assert(sizeof(cp56time2a_t) == 7, "CP56Time2a size is not 7 bytes");
    _Static_assert(sizeof(m_ei_na_1_t) == 4, "M_EI_NA_1 size is not 4 bytes");
    _Static_assert(sizeof(m_sp_na_1_t) == 4, "M_SP_NA_1 size is not 4 bytes");
    _Static_assert(sizeof(m_dp_tb_1_t) == 11, "M_DP_TB_1 size is not 11 bytes");
    _Static_assert(sizeof(m_me_tf_1_t) == 15, "M_ME_TF_1 size is not 15 bytes");
    _Static_assert(sizeof(c_sc_na_1_t) == 4, "C_SC_NA_1 size is not 4 bytes");
}
 

void iec104_send_end_of_initialization(void)
{
    iec104_package_t pkt;

    const size_t pkt_length = sizeof(apci_header_t) + sizeof(asdu_header_t) + sizeof(m_ei_na_1_t);
    memset(&pkt, 0, pkt_length); // +2 for start byte and length byte

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    _Static_assert(sizeof(apci_header_t) + sizeof(asdu_header_t)
                   + sizeof(m_ei_na_1_t) - 2U <= UINT8_MAX,
                   "Initialization APDU length must fit in one byte");
    pkt.frame.apci.apdu_length = (uint8_t)(pkt_length - 2U);
    pkt.frame.apci.i_frame.format = 0x00; // I-Format
    pkt.frame.apci.i_frame.send_seq = send_sn & 0x7FFFU;
    pkt.frame.apci.i_frame.format2 = 0x00;
    pkt.frame.apci.i_frame.receive_seq = receive_sn & 0x7FFFU;

    pkt.frame.asdu_header.type_id = M_EI_NA_1; // End of Initialization
    pkt.frame.asdu_header.cot.cause = COT_INITIALIZED;
    pkt.frame.asdu_header.cot.pn_bit = 0;
    pkt.frame.asdu_header.cot.test_bit = 0;

    pkt.frame.asdu_header.originator_address = config.originator_address;
    pkt.frame.asdu_header.common_asdu_address = config.common_address;
    pkt.frame.asdu_header.vsq.number_of_objects = 1; // Single object
    pkt.frame.asdu_header.vsq.sq_bit = 0;

    pkt.frame.m_ei_na_1.ioa.ioa_high = 0x00; // Information Object Address (genelde 0)
    pkt.frame.m_ei_na_1.ioa.ioa_mid = 0x00; 
    pkt.frame.m_ei_na_1.ioa.ioa_low = 0x00;
    pkt.frame.m_ei_na_1.coi.initialization_cause = 0; // Cause of Initialization (0=Normal, 1=Restart, etc.)

    initialization_pending = !iec104_send(pkt.data, pkt_length);
}

static bool send_interrogation_response(iec104_qoi_t qoi,
    cause_of_transmission_t cause, uint8_t is_negative,
    uint8_t originator_address)
{
    iec104_package_t pkt;

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = 14; // ASDU header + 1 object
    pkt.frame.apci.i_frame.format = 0x00; // I-Format
    pkt.frame.apci.i_frame.send_seq = send_sn & 0x7FFFU;
    pkt.frame.apci.i_frame.format2 = 0x00;
    pkt.frame.apci.i_frame.receive_seq = receive_sn & 0x7FFFU;

    pkt.frame.asdu_header.type_id = C_IC_NA_1; // Interrogation Command
    pkt.frame.asdu_header.cot.cause = (uint8_t)cause & 0x3FU;
    pkt.frame.asdu_header.cot.pn_bit = is_negative & 0x01U;       // 0=Positive, 1=Negative
    pkt.frame.asdu_header.cot.test_bit = 0;

    pkt.frame.asdu_header.originator_address = originator_address;
    pkt.frame.asdu_header.common_asdu_address = config.common_address;
    pkt.frame.asdu_header.vsq.number_of_objects = 1; // Single object
    pkt.frame.asdu_header.vsq.sq_bit = 0;

    pkt.frame.c_ic_na_1_command.ioa.ioa_high = 0x00; // Information Object Address (genelde 0)
    pkt.frame.c_ic_na_1_command.ioa.ioa_mid = 0x00; 
    pkt.frame.c_ic_na_1_command.ioa.ioa_low = 0x00; 
    pkt.frame.c_ic_na_1_command.qoi = (uint8_t)qoi; // Qualifier of Interrogation (20=Station, 21=Group1, etc.)

    return (is_negative != 0U) ? send_command_reply(pkt.data, 16U, false) : iec104_send(pkt.data, 16U);
}

bool iec104_send_general_interrogation_con(iec104_qoi_t qoi,
                                          uint8_t is_negative)
{
    const uint8_t originator =
        ((0U == is_negative) &&
         (INTERROGATION_IDLE != interrogation.stage) &&
         ((uint8_t)qoi == interrogation.qoi)) ?
        interrogation.originator_address : response_originator_address;
    return send_interrogation_response(qoi, COT_ACTIVATION_CON,
                                        is_negative, originator);
}

bool iec104_send_general_interrogation_term(iec104_qoi_t qoi,
                                           uint8_t is_negative)
{
    const bool pending = (INTERROGATION_IDLE != interrogation.stage) &&
                         ((uint8_t)qoi == interrogation.qoi);
    const bool accepted = send_interrogation_response(qoi,
        COT_ACTIVATION_TERM, is_negative, pending ?
        interrogation.originator_address : response_originator_address);
    if (accepted && pending)
    {
        interrogation.stage = INTERROGATION_IDLE;
    }
    return accepted;
}

void iec104_interrogation_send_m_sp_tb_1_objects(const ioa_3byte_t *ioas, const siq_t *states)
{
    iec104_package_t pkt;

    const size_t type_id_length = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + sizeof(m_sp_tb_1_t)*3;

    memset(&pkt, 0, type_id_length);

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = sizeof(m_sp_tb_1_t)*3 + 10; // ASDU header + 1 object
    pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header = make_asdu_header(M_SP_TB_1, (cot_t){.cause = COT_INTERROGATED_STATION, .pn_bit = 0, .test_bit = 0}, config.originator_address, config.common_address, 3, 0);

    m_sp_tb_1_t *m_sp_tb_1 = (m_sp_tb_1_t *)&pkt.data[DATA_START_IDX];

#ifdef IEC104_TEST
    cp56time2a_t timestamp = cp56time2a_make(29295, 17, 15, 14, 4, 8, 25);
#else
    //TODO: timestamp RF'den gelen paket ile eslenebilir
    cp56time2a_t timestamp = cp56time2a_now();
#endif

    for (int i = 0; i < 3; i++) {

        m_sp_tb_1[i].ioa = ioas[i];
        m_sp_tb_1[i].siq = states[i];
        m_sp_tb_1[i].timestamp = timestamp;
    }

    iec104_send((uint8_t *)&pkt, type_id_length + 2); // +2 for start char and length byte
}

void iec104_interrogation_send_m_me_tf_1_objects(const ioa_3byte_t *ioas, const float *values, const qds_t *quality)
{
    iec104_package_t pkt;

    const size_t type_id_length = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + sizeof(m_me_tf_1_t)*3;

    memset(&pkt, 0, type_id_length);

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = sizeof(m_me_tf_1_t)*3 + 10; // ASDU header + 1 object
    pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header = make_asdu_header(M_ME_TF_1, (cot_t){.cause = COT_INTERROGATED_STATION, .pn_bit = 0, .test_bit = 0}, config.originator_address, config.common_address, 3, 0);

    m_me_tf_1_t *m_me_tf_1 = (m_me_tf_1_t *)&pkt.data[DATA_START_IDX];
#ifdef IEC104_TEST
    cp56time2a_t timestamp = cp56time2a_make(43665, 18, 15, 14, 4, 8, 25);
#else
    cp56time2a_t timestamp = cp56time2a_now();
#endif
    for (int i = 0; i < 3; i++) {
        m_me_tf_1[i].ioa = ioas[i];
        m_me_tf_1[i].value = values[i]; // Normalized value
        m_me_tf_1[i].quality = quality[i]; // Quality descriptor
        m_me_tf_1[i].timestamp = timestamp;
    }

    iec104_send((uint8_t *)&pkt, type_id_length + 2); // +2 for start char and length byte
}

void iec104_interrogation_send_c_sc_na_1_object(ioa_3byte_t ioa, uint8_t state, qualifier_of_command_t qualifier, se_bit_t se_bit)
{
    iec104_package_t pkt;

    const size_t type_id_length = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + sizeof(c_sc_na_1_t);

    memset(&pkt, 0, type_id_length);

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = sizeof(c_sc_na_1_t) + 10; // ASDU header + 1 object
    pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header = make_asdu_header(C_SC_NA_1, (cot_t){.cause = COT_INTERROGATED_STATION, .pn_bit = 0, .test_bit = 0}, config.originator_address, config.common_address, 1, 1);

    c_sc_na_1_t *c_sc_na_1 = (c_sc_na_1_t *)&pkt.data[DATA_START_IDX];

    c_sc_na_1->ioa = ioa;
    c_sc_na_1->sco.scs = state & 0x01U; // Single Command State
    c_sc_na_1->sco.qu = qualifier; // Qualifier of Command State
    c_sc_na_1->sco.reserved = 0;
    c_sc_na_1->sco.se_bit = se_bit; // SE Bit

    iec104_send((uint8_t *)&pkt, type_id_length + 2); // +2 for start char and length byte
}

/* Kisa devre yapilmaz: bir alan eksik kalsa da kalanlar yayilmalidir. */
bool iec104_interrogation_send_group1(void)
{
    CSLOG("Sending all objects for interrogation group 1...\r\n");

    bool complete = iec104_send_phase_currents(COT_INTERROGATED_GROUP1);

    return complete;
}

bool iec104_interrogation_send_group2(void)
{
    CSLOG("Sending all objects for interrogation group 2...\r\n");

    bool complete = iec104_send_energy_states(COT_INTERROGATED_GROUP2);
    complete = iec104_send_load_current_states(COT_INTERROGATED_GROUP2) && complete;
    complete = iec104_send_rf_communication_states(COT_INTERROGATED_GROUP2) && complete;

    return complete;
}

void iec104_interrogation_send_group3(void)
{
    CSLOG("Sending all objects for temporary faults [interrogation group 3]...\r\n");

    notify_event(IEC104_EVT_SEND_TEMP_FAULTS);
}

void iec104_interrogation_send_group4(void)
{
	CSLOG("Sending all objects for temporary faults [interrogation group 4]...\r\n");

    notify_event(IEC104_EVT_SEND_PERM_FAULTS);

}

bool iec104_interrogation_send_all_objects(void)
{
	//Cevaplar COT_INTERROGATED_STATION 20 ile gonderilir, 21 grup sorgulama olur sa duruma bakalim!
    CSLOG("Sending all objects for interrogation...\r\n");

    bool complete = iec104_send_phase_currents(COT_INTERROGATED_STATION);

    complete = iec104_send_energy_states(COT_INTERROGATED_STATION) && complete;
    complete = iec104_send_load_current_states(COT_INTERROGATED_STATION) && complete;
    complete = iec104_send_rf_communication_states(COT_INTERROGATED_STATION) && complete;

    return complete;
}

void iec104_interrogation_handler(const iec104_package_t *pkt)
{
    const uint8_t qoi = pkt->frame.c_ic_na_1_command.qoi;
    if ((qoi >= QOI_STATION) && (qoi <= QOI_GROUP_4))
    {
        if (INTERROGATION_IDLE != interrogation.stage)
        {
            (void)iec104_send_general_interrogation_con(
                (iec104_qoi_t)qoi, 1U);
            return;
        }
        interrogation.qoi = qoi;
        interrogation.originator_address = response_originator_address;
        interrogation.next = (QOI_GROUP_2 == qoi) ?
                             MAX_POWER_LINE_COUNT : 0U;
        interrogation.stage = INTERROGATION_CONFIRM;
        if (QOI_GROUP_3 == qoi)
        {
            iec104_interrogation_send_group3();
        }
        else if (QOI_GROUP_4 == qoi)
        {
            iec104_interrogation_send_group4();
        }
        else
        {
            /* Live groups are emitted by poll_interrogation(). */
        }
    }
    else
    {
        (void)iec104_send_general_interrogation_con(
            pkt->frame.c_ic_na_1_command.qoi, 1U);
    }
}

#ifdef C_SC_NA_1_ENABLED
void iec104_c_sc_na_1_45_command_handler(const iec104_package_t *pkt)
{
    if (pkt == NULL) {
        CSLOG("Invalid packet\r\n");
        return;
    }
    int result = 0;

    // Process the C_SC_NA_1_45 command
    CSLOG("Processing C_SC_NA_1_45 command\r\n");
    CSLOG("Command Type [%s], Command State [%s]\r\n", pkt->frame.c_sc_na_1.sco.se_bit ? "SELECT" : "EXECUTE",
        pkt->frame.c_sc_na_1.sco.scs == 0 ? "OFF" : (pkt->frame.c_sc_na_1.sco.scs == 1 ? "ON" : "UNKNOWN"));

    if(!breaker_is_ioa_valid(pkt->frame.c_sc_na_1.ioa)){
        CSLOG("C_SC_NA_1 Handler: Invalid IOA %u\r\n", iec104_ioa_3byte_to_uint32(pkt->frame.c_sc_na_1.ioa));
        // Wrong IOA
        iec104_send_C_SC_NA_1((cot_t){.cause = UkIOA, .pn_bit = 1, .test_bit = 0}, 
            pkt->frame.c_sc_na_1.ioa, pkt->frame.c_sc_na_1.sco.scs, pkt->frame.c_sc_na_1.sco.qu, pkt->frame.c_sc_na_1.sco.se_bit);            
        return;
    }


    if(iec104_get_sbo_state()) 
    {    
        // Select
        if(pkt->frame.c_sc_na_1.sco.se_bit)
        {
            breaker_set_power_line_sbo_state(pkt->frame.c_sc_na_1.ioa, (sbo_state_t){.state = SBO_SELECTED, .value = pkt->frame.c_sc_na_1.sco.scs, .select_time = millis()});
            // Successfully selected, send ACK
            iec104_send_C_SC_NA_1((cot_t){.cause = COT_ACTIVATION_CON, .pn_bit = 0, .test_bit = 0}, 
                pkt->frame.c_sc_na_1.ioa, pkt->frame.c_sc_na_1.sco.scs, pkt->frame.c_sc_na_1.sco.qu, pkt->frame.c_sc_na_1.sco.se_bit);

            //TODO: Log    
            return;
        }
        else
        {
            sbo_state_t sbo = breaker_get_power_line_sbo_state(pkt->frame.c_sc_na_1.ioa);

            if(!pkt->frame.c_sc_na_1.sco.se_bit && !time_has_elapsed(sbo.select_time, (SBO_SELECT_TIMEOUT*1000)) && sbo.state == SBO_SELECTED && sbo.value == pkt->frame.c_sc_na_1.sco.scs) // Execute
            {
                result = iec_io.c_sc_na_1_cb(pkt->frame.c_sc_na_1.ioa, pkt->frame.c_sc_na_1.sco.scs); 

                breaker_set_power_line_sbo_state(pkt->frame.c_sc_na_1.ioa, (sbo_state_t){0});
                // Successfully executed command
                iec104_send_C_SC_NA_1((cot_t){.cause = COT_ACTIVATION_CON, .pn_bit = 0, .test_bit = 0}, 
                    pkt->frame.c_sc_na_1.ioa, pkt->frame.c_sc_na_1.sco.scs, pkt->frame.c_sc_na_1.sco.qu, pkt->frame.c_sc_na_1.sco.se_bit);
                iec104_send_C_SC_NA_1((cot_t){.cause = COT_ACTIVATION_TERM, .pn_bit = 0, .test_bit = 0}, 
                    pkt->frame.c_sc_na_1.ioa, pkt->frame.c_sc_na_1.sco.scs, pkt->frame.c_sc_na_1.sco.qu, pkt->frame.c_sc_na_1.sco.se_bit);  

                //TODO: Log
            }
            else
            {
                CSLOG("C_SC_NA_1 Handler: SBO not selected or value mismatch, cannot execute\r\n");
                iec104_send_C_SC_NA_1((cot_t){.cause = COT_ACTIVATION_TERM, .pn_bit = 1, .test_bit = 0}, 
                    pkt->frame.c_sc_na_1.ioa, pkt->frame.c_sc_na_1.sco.scs, pkt->frame.c_sc_na_1.sco.qu, pkt->frame.c_sc_na_1.sco.se_bit);                 
            }            
        } 

        return;
    }

    // Direct Execute
    if(!pkt->frame.c_sc_na_1.sco.se_bit)
    {
        result = iec_io.c_sc_na_1_cb(pkt->frame.c_sc_na_1.ioa, pkt->frame.c_sc_na_1.sco.scs);

        if (result == 0) 
        {
            // Successfully executed command
            iec104_send_C_SC_NA_1((cot_t){.cause = COT_ACTIVATION_CON, .pn_bit = 0, .test_bit = 0}, 
                pkt->frame.c_sc_na_1.ioa, pkt->frame.c_sc_na_1.sco.scs, pkt->frame.c_sc_na_1.sco.qu, pkt->frame.c_sc_na_1.sco.se_bit);
            iec104_send_C_SC_NA_1((cot_t){.cause = COT_ACTIVATION_TERM, .pn_bit = 0, .test_bit = 0}, 
                pkt->frame.c_sc_na_1.ioa, pkt->frame.c_sc_na_1.sco.scs, pkt->frame.c_sc_na_1.sco.qu, pkt->frame.c_sc_na_1.sco.se_bit);            
        } 
        //TODO: Log
    }
    else
    {
        CSLOG("C_SC_NA_1 Handler SE_BIT is SELECT !!\r\n");
        //TODO: SE_BIT SELECT ise ne gonderecegiz?

        iec104_send_C_SC_NA_1((cot_t){.cause = COT_ACTIVATION_CON, .pn_bit = 1, .test_bit = 0}, 
            pkt->frame.c_sc_na_1.ioa, pkt->frame.c_sc_na_1.sco.scs, pkt->frame.c_sc_na_1.sco.qu, pkt->frame.c_sc_na_1.sco.se_bit); 
        //TODO: Log
    }
}
#endif

cp56time2a_t iec104_get_last_clock_sync_time(void)
{
    return last_clock_sync_time;
}

static bool apply_clock_time(const cp56time2a_t *timestamp)
{
    if (!cp56time2a_is_valid(timestamp))
    {
        return false;
    }
    /* Decode CP56Time2a and apply to software RTC, hardware RTC and epoch. */
    const bsp_rtc_t decoded = cp56time2a_to_rtc(timestamp);
    const rtc_t new_time = {
        .millisec = decoded.millisec,
        .second   = decoded.second,
        .minute   = decoded.minute,
        .hour     = decoded.hour,
        .day      = decoded.day,
        .month    = decoded.month,
        .year     = decoded.year,
    };
    return rtc_sync_with_source(&new_time, RTC_SOURCE_IEC104);
}

void iec104_c_cs_na_1_command_handler(const iec104_package_t *pkt)
{
    if (pkt == NULL) {
        CSLOG("Invalid packet\r\n");
        return;
    }

    const cp56time2a_t *timestamp = &pkt->frame.c_cs_na_1.timestamp;

    CSLOG("Processing C_CS_NA_1 command\r\n");
    cp56time2a_print(timestamp);

    const bool is_valid_time = apply_clock_time(timestamp);
    const uint16_t frame_length = (uint16_t)(pkt->frame.apci.apdu_length + 2); // +2 for start char and length byte

    iec104_package_t pkt_response;

    memcpy(pkt_response.data, pkt->data, frame_length);

    /* Kontrol alani master'dan kopyalanamaz: kendi sira numaralarimizla kurulur. */
    pkt_response.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt_response.frame.asdu_header.cot.cause = COT_ACTIVATION_CON;
    pkt_response.frame.asdu_header.cot.pn_bit = (uint8_t)(is_valid_time ? 0U : 1U);

    (void)send_command_reply(pkt_response.data, frame_length, false);

    if(!is_valid_time){
        CSLOG("Invalid timestamp received!\r\n");
        return;
    }

    last_clock_sync_time = pkt->frame.c_cs_na_1.timestamp;
}

void iec104_c_rp_na_1_command_handler(const iec104_package_t *pkt)
{
	if (pkt == NULL) {
		CSLOG("Invalid packet\r\n");
		return;
	}
	/* IEC 60870-5-101 komut iletim proseduru: onay istegin aynisidir.
	 * Gelen kare kopyalanir; govde (IOA + QRP) oldugu gibi kalir, APCI
	 * guncel N(S)/N(R) ile yeniden kurulur ve yalnizca COT=7 ile
	 * P/N biti sonuca gore set edilir. */
	iec104_package_t act_con;
	const uint16_t frame_length = (uint16_t)(pkt->frame.apci.apdu_length + 2); // +2 for start char and length byte
	const uint32_t ioa = iec104_ioa_3byte_to_uint32(pkt->frame.c_rp_na_1.ioa);
	const uint32_t conf_ioa =
	    iec104_ioa_3byte_to_uint32(iec104_config_get_ioa_modem_reset());
	const uint8_t qrp_value = pkt->frame.c_rp_na_1.qrp;

	memcpy(act_con.data, pkt->data, frame_length);

	/* Onay her durumda kendi sira numaralarimizla gider; master'in kontrol
	 * alanini oldugu gibi yansitmak N(S)/N(R) desenkronu yaratir. */
	act_con.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
	act_con.frame.asdu_header.cot.cause = COT_ACTIVATION_CON;
	act_con.frame.asdu_header.cot.pn_bit = 0;
	/* Preserve the request test flag in every confirmation. */

	CSLOG("Processing C_RP_NA_1 command: IOA %u, QRP %u\r\n",
	      (unsigned)ioa, (unsigned)qrp_value);

	/* Standart C_RP_NA_1 icin IOA=0 zorunlu kilar; projeye ozel
	 * konfigure edilebilir IOA de kabul edilir. */
	if ((0U != ioa) && (ioa != conf_ioa))
	{
		CSLOG_WARN("C_RP_NA_1: invalid IOA %u (expected 0 or %u)\r\n",
		           (unsigned)ioa, (unsigned)conf_ioa);
		act_con.frame.asdu_header.cot.pn_bit = 1; // Olumsuz onay
		(void)send_command_reply(act_con.data, frame_length, false);
		return;
	}

	switch (qrp_value)
	{
		case IEC104_QRP_GENERAL_RESET:
			CSLOG("C_RP_NA_1: general reset - ACT_CON gonderiliyor, reboot isteniyor\r\n");
			/* 1) ACT_CON (COT=7) kuyruga yazilir
			 * 2) uygulama katmani reboot olayini alir ve onay TX
			 *    kuyrugundan cikip hatta gitmesi icin gecikmeli
			 *    fiziksel reset tetikler (katmanlama: kutuphane
			 *    dogrudan NVIC'e dokunmaz) */
            (void)send_command_reply(act_con.data, frame_length, true);
			break;

		case IEC104_QRP_RESET_PENDING_EVENTS:
			CSLOG_WARN("C_RP_NA_1: pending event reset not supported\r\n");
            /* Preserve pending deliveries and the archive. */
            act_con.frame.asdu_header.cot.pn_bit = 1U;
			(void)send_command_reply(act_con.data, frame_length, false);
			break;

		case IEC104_QRP_NOT_USED:
		default:
			/* Tanimsiz QRP: olumsuz onay (P/N=1) */
			act_con.frame.asdu_header.cot.pn_bit = 1;
			(void)send_command_reply(act_con.data, frame_length, false);
			break;
	}
}


void iec104_send_test_frame(void)
{
    static const uint8_t test_frame[] = {0x68, 0x04, (IEC104_TESTFR_ACT << 2) | 0x03, 0x00, 0x00, 0x00};

    /* Gonderilemeyen TESTFR icin CON beklenmez; bir sonraki t3 dolumunda yinelenir. */
    if(iec104_send_raw(test_frame, sizeof(test_frame)))
    {
        wait_for_testfr_con = true;
        testfr_timer = 0;
    }
}

void iec104_process_u_frame(const u_format_control_t *uframe)
{
    static const uint8_t startdt_act_con[] = {0x68, 0x04, (IEC104_STARTDT_CON << 2) | 0x03, 0x00, 0x00, 0x00};
    static const uint8_t testfr_act_con[] = {0x68, 0x04,  (IEC104_TESTFR_CON << 2) | 0x03, 0x00, 0x00, 0x00};

    if (uframe == NULL) {
    	CSLOG_WARN("Invalid U-Frame packet\r\n");
        return;
    }

    CSLOG("Processing U-Frame: Function Code: 0x%02X\r\n", uframe->function_code);

    switch (uframe->function_code)
    {
    case IEC104_STARTDT_ACT:
        CSLOG("  StartDT Act received, sending StartDT Con\r\n");
        if (iec104_send_raw(startdt_act_con, sizeof(startdt_act_con)) &&
            !link_active)
        {
            /* STARTDT starts transfer within the existing TCP session.
             * Sequence numbers, pending ACKs and RX bytes survive. */
            link_active = true;
            stopdt_pending = false;
            if (((iec_io.set_relay != NULL) || (iec_io.get_din_states != NULL)) &&
                configured_ioa_overlaps(relay_or_din_ioa_in_range, true))
            {
                CSLOG_ERR("IEC104: reserved relay/DIN IOA range overlaps configured points\r\n");
            }
            if (!session_started)
            {
                session_started = true;
                initialization_pending = true;
            }
            if (initialization_pending)
            {
                iec104_send_end_of_initialization();
            }
            notify_event(IEC104_EVT_LINK_ACTIVATED);
        }
        break;
    case IEC104_STOPDT_ACT:
        CSLOG("  StopDT Act received, stopping data transfer\r\n");
        /* Stop new user data; finish pending ACKs before STOPDT_CON. */
        link_active = false;
        (void)memset(relay_selection, 0, sizeof(relay_selection));
        stopdt_pending = true;
        poll_stopdt();
        break;
    case IEC104_TESTFR_ACT:
        CSLOG("  TestFR Act received, sending TestFR Con\r\n");
        (void)iec104_send_raw(testfr_act_con, sizeof(testfr_act_con));
        break;
    case IEC104_TESTFR_CON:
        CSLOG("  TestFR Con received, link is alive.\r\n");
        wait_for_testfr_con = false;
        testfr_timer = 0;
        t3_timer = 0;
        break;

    default:
    	CSLOG_ERR("Unkown U frame function code : 0x%02X \r\n", uframe->function_code);
        break;
    }
}

/*
    IEC104_STOPDT_ACT
        
*/
void iec104_send_stopdt_con(void)
{
    const uint8_t stopdt_act[] = {0x68, 0x04, (IEC104_STOPDT_CON << 2) | 0x03, 0x00, 0x00, 0x00};
    (void)iec104_send_raw(stopdt_act, sizeof(stopdt_act));
}

void iec104_send_stopdt_act(void)
{
    const uint8_t stopdt_con[] = {0x68, 0x04, (IEC104_STOPDT_ACT << 2) | 0x03, 0x00, 0x00, 0x00};
    (void)iec104_send_raw(stopdt_con, sizeof(stopdt_con));
}

bool iec104_send_s_frame(uint16_t receive_seq)
{
	receive_seq &= 0x7FFF; // 15-bits

	iec104_package_t pkt;

	pkt.frame.apci.start_char = IEC104_START_BYTE;
	pkt.frame.apci.apdu_length = 4;
	pkt.frame.apci.s_frame.format = 0x01;
    pkt.frame.apci.s_frame.reserved = 0x00;
    pkt.frame.apci.s_frame.format2 = 0x00;
	pkt.frame.apci.s_frame.receive_seq = receive_seq & 0x7FFFU;

	return iec104_send(pkt.data, 6);
}

static void poll_stopdt(void)
{
    static const uint8_t confirmation[] =
        {0x68U, 4U, (IEC104_STOPDT_CON << 2) | 0x03U, 0U, 0U, 0U};
    if (w_counter > 0U)
    {
        if (!iec104_send_s_frame(receive_sn))
        {
            return;
        }
        w_counter = 0U;
        t2_timer = 0U;
    }
    if ((0U == k_counter) &&
        iec104_send_raw(confirmation, sizeof(confirmation)))
    {
        stopdt_pending = false;
    }
}

bool on_ack_received(uint16_t nr)
{
    nr &= 0x7FFF;
    // 15-bit modulo aritmetigine gore kac paketin onaylandigini hesapla
    uint16_t num_acked = (nr - ack_sn) & 0x7FFF;

    CSLOG("-> On-ACK Received k-counter[%d] ack-sn[%d] w-counter[%d] send-sn[%d]\r\n", k_counter, ack_sn, w_counter, send_sn);

    if (num_acked > 0)
    {
        if (num_acked <= k_counter)
        {
            const uint16_t event_distance =
                (uint16_t)(((uint32_t)event_ack.end_sn -
                            (uint32_t)ack_sn) & 0x7FFFU);
            k_counter -= num_acked;
            ack_sn = nr;

            if ((NULL != event_ack.on_ack) &&
                (0U == event_ack.pending_len) &&
                (0U < event_distance) && (num_acked >= event_distance))
            {
                const iec104_event_ack_fn_t callback = event_ack.on_ack;
                const uint16_t record_id = event_ack.record_id;
                event_ack.on_ack = NULL;
                callback(record_id);
            }
        }
        else
        {
            /* Eger num_acked hem 0'dan buyuk, hem k_counter'dan buyuk, hem de eski paket uzayinda degilse;
             * Master bizim henuz gondermedigimiz bir paketi onaylamaya calisiyordur. Bu gercek bir protokoldur. */
            CSLOG_ERR("Sequence number error: ack_sn=%d, nr=%d, num_acked=%d, k_counter=%d\r\n",
                       ack_sn, nr, num_acked, k_counter);

            // Gercek sira hatasinda soketi guvenli moda cekmek mantiklidir
            close_protocol_session(IEC104_CLOSE_INVALID_ACK);
            return false;
        }
    }

    return true;
}

void iec104_process_s_frame(const s_format_control_t *sframe)
{
    CSLOG("Processing S-Frame: Receive Sequence Number: %d\r\n", sframe->receive_seq);

    (void)on_ack_received(sframe->receive_seq);
}

void iec104_send_negative_ack(const iec104_package_t *original_pkt, uint8_t cause)
{
	if (original_pkt == NULL) {
		return;
	}

    // apdu_length + 2 bize Start_Byte ve Length_Byte dahil TAM paketin boyutunu verir.
    uint16_t frame_length = original_pkt->frame.apci.apdu_length + 2;
    iec104_package_t pkt;

   memcpy(&pkt, original_pkt, frame_length);

    pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header.cot.cause = cause & 0x3FU;
    pkt.frame.asdu_header.cot.pn_bit = 1; // Negatif onay

    (void)send_command_reply(pkt.data, frame_length, false);
}

static uint8_t get_type_id_length(uint8_t TypeId)
{
	uint8_t ret = 0;
	const td_asdu_length *item;

	item = asdu_length;
	while (item->value)
	{
		if (item->value == TypeId)
		{
			ret = item->length;
			break;
		}
		item++;
	}

	return ret;
}

/* Kontrol yonundeki komut ASDU'lari; bunlarin COT'u dogrulanmalidir. */
static bool is_command_asdu(uint8_t type_id)
{
    return (C_SC_NA_1 == type_id) || (C_DC_NA_1 == type_id) ||
           (C_IC_NA_1 == type_id) || (C_CS_NA_1 == type_id) ||
           (C_RP_NA_1 == type_id) || (type_id == C_TS_TA_1);
}

static void handle_relay_command(iec104_package_t *request)
{
    const uint16_t length = (uint16_t)request->frame.apci.apdu_length + 2U;
    if (length != (DATA_START_IDX + sizeof(c_sc_na_1_t)))
    {
        iec104_send_negative_ack(request, UkTypeId);
        return;
    }

    const c_sc_na_1_t *object = &request->frame.c_sc_na_1;
    const uint32_t ioa = iec104_ioa_3byte_to_uint32(object->ioa);
    const bool relay_one = ioa == local_io.relay[0];
    if ((!relay_one && (ioa != local_io.relay[1])) ||
        configured_ioa_overlaps(relay_or_din_ioa_in_range, true))
    {
        iec104_send_negative_ack(request, UkIOA);
        return;
    }

    /* Kisa ve uzun darbe komutlari bu cikista desteklenmez. */
    const sco_t sco = object->sco;
    if ((sco.reserved != 0U) || ((sco.qu != QOC_NO_PULSE_DEF) && (sco.qu != QOC_PERSISTENT_OUTPUT)))
    {
        iec104_send_negative_ack(request, COT_ACTIVATION_CON);
        return;
    }

    const uint8_t channel = (uint8_t)(relay_one ? 0U : 1U);
    relay_selection_t *selection = &relay_selection[channel];
    const uint8_t originator = request->frame.asdu_header.originator_address;
    const bool on = sco.scs != 0U;
    const uint32_t now = millis();
    bool accepted = true;
    if (config.is_sbo_active == 0U)
    {
        /* SBO kapali: dogrudan komut. Secim istegi olumlu yanit almaz. */
        accepted = (sco.se_bit != SE_SELECT) && iec_io.set_relay(channel, on);
    }
    else if (sco.se_bit == SE_SELECT)
    {
        *selection = (relay_selection_t){.selected = true, .on = on,
                                         .originator = originator, .selected_at = now};
    }
    else
    {
        const uint32_t timeout = config.sbo_execute_timeout != 0U ? config.sbo_execute_timeout : SBO_SELECT_TIMEOUT;
        if ((now - selection->selected_at) >= timeout * 1000U)
        {
            selection->selected = false;
        }
        accepted = selection->selected && (selection->on == on) && (selection->originator == originator);
        if (accepted)
        {
            selection->selected = false;
            accepted = iec_io.set_relay(channel, on);
        }
    }

    request->frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    request->frame.asdu_header.cot.cause = COT_ACTIVATION_CON;
    request->frame.asdu_header.cot.pn_bit = !accepted;
    (void)send_command_reply(request->data, length, false);
    if (!accepted || (sco.se_bit == SE_SELECT)) {
        return;
    }

    /* Execute kabul edildi: role komutu relay_process icin kuyruga alindi;
     * cikis koruma aciksa once Flash'a kaydedildi. Fiziksel cikis henuz
     * uygulanmamis olabilir. Komut ACT_TERM ile tamamlanir. ACT_CON kuyrukta
     * bekliyorsa ACT_TERM onun ardindan ayni kareden uretilir. */
    if (command_reply.length != 0U)
    {
        command_reply.has_termination = true;
        return;
    }

    request->frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    request->frame.asdu_header.cot.cause = COT_ACTIVATION_TERM;
    (void)send_command_reply(request->data, length, false);
}

void iec104_process_i_frame(const i_format_control_t *iframe)
{
    if (iframe == NULL) {
        CSLOG_WARN("Invalid I-Frame pointer\r\n");
        return;
    }

    CSLOG("Processing I-Frame: Send Sequence Number: %d, Receive Sequence Number: %d\r\n",
           iframe->send_seq, iframe->receive_seq);

    /*
     * SCADA'nin gonderdigi Paket Sira Numarasi N(S) ile bizim bekledigimiz receive_sn
     * birebir eslesmelidir. Eslesmiyorsa paket kaybi veya sira kaymasi (desync) vardir.
     */
    if (iframe->send_seq != receive_sn) {
        CSLOG_ERR("Sequence desync detected! Expected N(S)=%d, Got %d\r\n", receive_sn, iframe->send_seq);

        close_protocol_session(IEC104_CLOSE_SEQUENCE_ERROR);
        return;
    }

    // Gelen veri dogrulandigi icin bir sonraki paket beklenti numaramizi 15-bit modunda artiriyoruz
    receive_sn = (receive_sn + 1) & 0x7FFF;

    CSLOG("Received IEC-104 package:\r\n");
    CSLOG("  Start Char: 0x%02X\r\n", package.frame.apci.start_char);
    CSLOG("  APDU Length: %d\r\n", package.frame.apci.apdu_length);
    CSLOG("  Control Field: ");
    for (size_t i = 0; i < sizeof(package.frame.apci.control_field); i++) {
        CSLOG_NODT("%02X ", package.frame.apci.control_field[i]);
    }
    CSLOG("\r\n");
    CSLOG("  Type ID: %d (%s - %s)\r\n", package.frame.asdu_header.type_id,
           val_to_str(package.frame.asdu_header.type_id, asdu_types_str),
           val_to_str(package.frame.asdu_header.type_id, asdu_types_desc_str));
    CSLOG("  VSQ: Number of Objects: %d, SQ Bit: %d\r\n",
           package.frame.asdu_header.vsq.number_of_objects,
           package.frame.asdu_header.vsq.sq_bit);
    CSLOG("  COT: Cause: %d - (%s), P/N Bit: %d, T Bit: %d\r\n",
           package.frame.asdu_header.cot.cause,
              val_to_str(package.frame.asdu_header.cot.cause, causetx_desc_str),
           package.frame.asdu_header.cot.pn_bit,
           package.frame.asdu_header.cot.test_bit);
    CSLOG("  Originator Address: %d\r\n", package.frame.asdu_header.originator_address);
    CSLOG("  Common ASDU Address: %d\r\n", package.frame.asdu_header.common_asdu_address);

    /* Sira hatasinda iec104_reset() 'package' yapisini sifirlar; asagidaki
     * ASDU islemesi artik bos bir kare uzerinde calisirdi. */
    if (!on_ack_received(iframe->receive_seq))
    {
        return;
    }

    if(++w_counter >= config.w_max){
        if(iec104_send_s_frame(receive_sn)){
            w_counter = 0;
            t2_timer = 0; // Hatali t1_timer atamasi t2_timer olarak duzeltildi.
        }
    }

    poll_command_reply();
    if (!link_active)
    {
        return;
    }
    if (command_reply.length != 0U)
    {
        close_protocol_session(IEC104_CLOSE_REPLY_OVERLOAD);
        return;
    }

    // ASDU Tip Destegi
    bool is_supported = false;
    const uint8_t type_id = package.frame.asdu_header.type_id;
    for (size_t i = 0; i < sizeof(supported_command_types) / sizeof(supported_command_types[0]); i++)
    {
        if (supported_command_types[i] == type_id) {
            is_supported = true;
            break;
        }
    }

    if (!is_supported || ((type_id == C_SC_NA_1) && (iec_io.set_relay == NULL)))
    {
        CSLOG_WARN("Unsupported ASDU type: %d\r\n", package.frame.asdu_header.type_id);

        uint16_t frame_length = package.frame.apci.apdu_length + 2;
        package.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);

        // ASDU
        package.frame.asdu_header.cot.cause = UkTypeId;
        package.frame.asdu_header.cot.pn_bit = 1; // Negatif onay

        (void)send_command_reply(package.data, frame_length, false);
        return;
    }

    if ((package.frame.asdu_header.common_asdu_address == UINT16_MAX) &&
        ((type_id == C_IC_NA_1) || (type_id == C_CS_NA_1) || (type_id == C_RP_NA_1)))
    {
        /* Genel adrese gelen komutun yanitinda istasyon adresi kullanilir. */
        package.frame.asdu_header.common_asdu_address = config.common_address;
    }
    else if ((package.frame.asdu_header.common_asdu_address == UINT16_MAX) ||
             (package.frame.asdu_header.common_asdu_address != config.common_address))
    {
        CSLOG_WARN("Common ASDU Address mismatch: expected %d, got %d\r\n", config.common_address, package.frame.asdu_header.common_asdu_address);

        uint16_t frame_length = package.frame.apci.apdu_length + 2;

        // APCI
        package.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);

        package.frame.asdu_header.cot.cause = UkComAdrASDU; // Unknown Common Address of ASDU
        package.frame.asdu_header.cot.pn_bit = 1;           // Negative Confirmation (P/N = 1)

        (void)send_command_reply(package.data, frame_length, false);
        return;
    }
    else
    {
        /* Komut dogrudan bu istasyona adreslendi. */
    }

    /* Bu noktadan sonraki tum cevaplar (onay, sorgulama verisi) bu komutu
     * gonderen master'a yonlenmeli. */
    response_originator_address = package.frame.asdu_header.originator_address;

   /*
    * [PAKET BUTUNLUGU]:
    * Gelen paketin APDU uzunlugu, bildirilen ASDU Type ID'sinin gerektirdigi
    * tam veri boyutuyla karsilastiriliyor.
    *
    * Eger gelen paket, beyan edilen tip icin gereken veriden daha kisa ise
    * bu durum paket parcalanmasi veya bozunumu (malformed packet) olarak
    * kabul edilir. Bu kontrol olmadan, handler'in okudugu alanlar 'package'
    * icinde bir onceki kareden kalan bayatlarla doldurulur (ornegin bozuk
    * bir zaman damgasiyla RTC senkronu).
    *
    * Desteklenen tipler tek nesneli komutlardir; paket sonundaki fazla
    * baytlar da ayni sekilde bozuk paket sayilir. Aksi halde ornegin
    * sonu cop bayt iceren bir C_RP_NA_1 cihazi yeniden baslatir.
    *
    * Hata durumunda NEGATIVE ACK (UkTypeId) gonderilerek SCADA'ya
    * paketin reddedildigi bildirilmektedir.
    *
    * NOTE: Alternatif yontem, uzunlugu tutmayan pakette yanit vermeden TCP
    * oturumunu kapatmaktir. Oturum acik kalsin ve SCADA reddi gorsun diye
    * olumsuz yanit (COT=44) secilmistir; SCADA tarafi bu yanitla sorun
    * yasarsa oturumu kapatma yontemine gecilebilir.
    */

    // 1. Beklenen minimum veri uzunlugunu al (tablo IOA haric obje boyutunu verir)
    uint8_t min_data_len = get_type_id_length(package.frame.asdu_header.type_id);

    /* 2. Gelen paket uzunlugu tam olarak beklenen degere esit olmalidir
     * (kontrol alani 4 bayt + ASDU basligi 6 bayt = 10 bayt, + 3 bayt IOA). */
    const uint16_t expected_apdu_length = (uint16_t)(10U + sizeof(ioa_3byte_t) + min_data_len);

    if (package.frame.apci.apdu_length != expected_apdu_length) {
        CSLOG_ERR("Malformed packet: Type %d needs apdu_length %d, but got %d\r\n",
                   package.frame.asdu_header.type_id,
                   expected_apdu_length,
                   package.frame.apci.apdu_length);

        iec104_send_negative_ack(&package, UkTypeId);
        return;
    }

    /* Control-direction commands require ACT(6), including clock sync.
     * A C_CS_NA_1 SPONT(3) is not an instruction to set the slave clock.
     * Reject before dispatch so RTC and last accepted time stay unchanged. */
    if (is_command_asdu(package.frame.asdu_header.type_id) &&
        (package.frame.asdu_header.cot.cause != COT_ACTIVATION))
    {
        CSLOG_WARN("Unsupported COT %d for command type %d\r\n",
                   package.frame.asdu_header.cot.cause,
                   package.frame.asdu_header.type_id);

        iec104_send_negative_ack(&package, UkCauseTx);
        return;
    }

    if (is_command_asdu(package.frame.asdu_header.type_id) &&
        ((package.frame.asdu_header.cot.test_bit != 0U) || (package.frame.asdu_header.cot.pn_bit != 0U)))
    {
        iec104_send_negative_ack(&package, COT_ACTIVATION_CON);
        return;
    }

    if (((C_IC_NA_1 == type_id) || (C_CS_NA_1 == type_id) || (type_id == C_TS_TA_1)) &&
        (0U != iec104_ioa_3byte_to_uint32(
            package.frame.c_ic_na_1_command.ioa)))
    {
        iec104_send_negative_ack(&package, UkIOA);
        return;
    }

    switch(package.frame.asdu_header.type_id)
    {
        case C_IC_NA_1: // Interrogation Command
            CSLOG("Received C_IC_NA_1 Interrogation Command\r\n");
            iec104_interrogation_handler(&package);
        break;
        case C_SC_NA_1:
            handle_relay_command(&package);
            break;
        case C_CS_NA_1: // Clock Synchronization Command
            CSLOG("Received C_CS_NA_1 Clock Synchronization Command\r\n");
            iec104_c_cs_na_1_command_handler(&package);
            break;
        case C_RP_NA_1: // Reset Process Command
			CSLOG("Received C_RP_NA_1 Reset Process Command\r\n");
			iec104_c_rp_na_1_command_handler(&package);
			break;

        case C_TS_TA_1:
            /* TSC[2] ve CP56Time2a[7] aynen korunur; bu bir RTC ayarlama istegi degildir.
             * Hazir yanit mevcut tek slotta K/TX acilana kadar bekleyebilir. */
            package.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
            package.frame.asdu_header.cot.cause = COT_ACTIVATION_CON;
            (void)send_command_reply(package.data, (uint16_t)(package.frame.apci.apdu_length + 2U), false);
            break;

        default:
            CSLOG("Received ASDU Type: %d (%s - %s)\r\n", package.frame.asdu_header.type_id,
                   val_to_str(package.frame.asdu_header.type_id, asdu_types_str),
                   val_to_str(package.frame.asdu_header.type_id, asdu_types_desc_str));
            break;
    }
}

void iec104_reset(void)
{
    close_reason = IEC104_CLOSE_NONE;
	/* Socket/session reset never acknowledges outstanding event data. */
	event_ack.on_ack = NULL;
    event_ack.pending_len = 0U;
    session_started = false;
    initialization_pending = false;
    command_reply.length = 0U;
    command_reply.has_termination = false;
    (void)memset(relay_selection, 0, sizeof(relay_selection));
	link_active = false;
    stopdt_pending = false;

    wait_for_testfr_con = false;

    response_originator_address = 0;
    testfr_timer = 0;

    receive_sn = 0;
    send_sn = 0;

    // k > w secilmeli
    k_counter = 0;
    w_counter = 0;

    ack_sn = 0;

    t0_timer = 0;
    protocol_tick = 0U;
    t2_timer = 0;
    t3_timer = 0;

    periodical_send_interval = 0U;
    periodic_next = PERIODIC_IDLE;
    interrogation.stage = INTERROGATION_IDLE;
    rf_snapshot_next = 0U;
    battery_sent = false;

    package_ready = false;
    memset(&package, 0, sizeof(package));

    memset(iec104_rx_buffer, 0, sizeof(iec104_rx_buffer));
    iec104_rx_buffer_len = 0;
 }

uint16_t iec104_get_receive_sn(void)
{
    return receive_sn;
}

uint16_t iec104_get_send_sn(void)
{
    return send_sn;
}

uint16_t iec104_get_t3_timeout(void)
{
    return config.t3_max;
}

uint16_t iec104_get_listen_port(void)
{
    return config.scada_port;
}

bool iec104_apply_config(const iec104_config_t *new_config)
{
    if (link_active || (NULL == new_config) ||
        (IEC104_T3_MIN_SECONDS > new_config->t3_max) ||
        (IEC104_T3_MAX_SECONDS < new_config->t3_max))
    {
        return false;
    }
    config = *new_config;
    periodical_send_interval = 0U;
    periodic_next = PERIODIC_IDLE;
    return true;
}

bool iec104_apply_local_io(const iec104_local_io_config_t *settings)
{
    if (link_active || (settings == NULL))
    {
        return false;
    }
    local_io = *settings;
    return true;
}

uint16_t iec104_get_w(void)
{
    return w_counter;
}

uint16_t iec104_get_k(void)
{
    return k_counter;
}

uint16_t iec104_get_acksn(void)
{
    return ack_sn;
}

void iec_set_receive_sn(uint16_t sn)
{
    if(sn < 0x7FFF) {
        receive_sn = sn;
    } else {
        CSLOG("Invalid receive sequence number: %d\r\n", sn);
    }
}

void iec_set_send_sn(uint16_t sn)
{
    if(sn < 0x7FFF) {
        send_sn = sn;
    } else {
        CSLOG("Invalid send sequence number: %d\r\n", sn);
    }
}

void iec104_data_received(const uint8_t *data, uint16_t length)
{
    if(data == NULL || length == 0) {
        CSLOG("IEC104 Received invalid data\r\n");
        return;
    }

    if (((uint32_t)iec104_rx_buffer_len + length) > IEC104_RX_BUFFER_SIZE)
    {
        close_protocol_session(IEC104_CLOSE_RX_OVERFLOW);
        return;
    }

	memcpy(&iec104_rx_buffer[iec104_rx_buffer_len], data, length);
	iec104_rx_buffer_len += length;

	package_ready = true;
}

/* Do not inspect an ASDU until its complete header is present. The
 * supported control procedures each carry exactly one object. */
static bool is_valid_frame_header(const iec104_package_t *packet)
{
    if (!iec104_is_i_format(packet))
    {
        return (4U == packet->frame.apci.apdu_length);
    }
    if (packet->frame.apci.apdu_length < 10U)
    {
        return false;
    }
    if (packet->frame.asdu_header.type_id == C_TS_TA_1)
    {
        /* APCI control[4] + ASDU header[6] + IOA[3] + TSC[2] + CP56[7] = 22. */
        return (packet->frame.apci.apdu_length == 22U) &&
               (packet->frame.asdu_header.vsq.number_of_objects == 1U) &&
               (packet->frame.asdu_header.vsq.sq_bit == 0U);
    }
    if (is_command_asdu(packet->frame.asdu_header.type_id))
    {
        return (1U == packet->frame.asdu_header.vsq.number_of_objects);
    }
    return true;
}

void iec104_process_package(void)
{
    uint16_t idx = 0;

    /* Validate the prefix as soon as it arrives. A valid incomplete APDU
     * stays buffered; an invalid prefix never starts a new scan in TCP data. */
    while(idx < iec104_rx_buffer_len)
    {
        // Start byte ara
        if(iec104_rx_buffer[idx] != IEC104_START_BYTE)
        {
            close_protocol_session(IEC104_CLOSE_INVALID_FRAME);
            return;
        }

        if ((idx + 2U) > iec104_rx_buffer_len)
        {
            break;
        }
        uint8_t apdu_length = iec104_rx_buffer[idx + 1];

        // APDU length validation (4-253 arasi olmali)
        if(apdu_length < 4 || apdu_length > 253)
        {
            CSLOG("Invalid APDU length: %d\r\n", apdu_length);
            close_protocol_session(IEC104_CLOSE_INVALID_FRAME);
            return;
        }

        uint16_t frame_length = apdu_length + 2; // +2 for start byte and length byte

        // Tam frame var mi kontrol et
        if(idx + frame_length > iec104_rx_buffer_len)
        {
            // Eksik paket, daha fazla veri bekle
            CSLOG("Incomplete frame, waiting for more data. Have: %d, Need: %d\r\n", 
                  iec104_rx_buffer_len - idx, frame_length);
            break;
        }

        if(frame_length > sizeof(iec104_package_t))
        {
            CSLOG("Frame too large: %d > %d\r\n", frame_length, (int)sizeof(iec104_package_t));
            idx += frame_length;
            continue;
        }

        CSLOG("[SCADA -> RTU][%d bytes]: [", frame_length);
        for (uint16_t i = 0; i < frame_length; i++) {
        	CSLOG_NODT("%02X ", iec104_rx_buffer[idx + i]);
        }
        CSLOG_NODT("]\r\n");


        memcpy(&package, &iec104_rx_buffer[idx], frame_length);
        if (!is_valid_frame_header(&package))
        {
            close_protocol_session(IEC104_CLOSE_INVALID_FRAME);
            return;
        }

        // Format tipine gore dallanma ve STARTDT (link_active) Dogrulamasi
                if(iec104_is_u_format(&package))
                {
                    t3_timer = 0U;
                    /* U-Frame paketleri (Orn: STARTDT_ACT) hat aktiflesmeden once gelebilen yegane kontrol paketleridir */
                    iec104_process_u_frame(&package.frame.apci.u_frame);
                }
                else if(iec104_is_s_format(&package))
                {
                    /* Pending STOPDT still accepts outstanding ACKs. */
                    if (link_active || stopdt_pending)
                    {
                        t3_timer = 0U;
                        iec104_process_s_frame(&package.frame.apci.s_frame);
                    }
                    else
                    {
                        close_protocol_session(IEC104_CLOSE_NOT_STARTED);
                        return;
                    }
                }
                else if(iec104_is_i_format(&package))
                {
                    /* Standart Geregi Kati Koruma: STARTDT sureci bitmeden gelen I-Frame veri paketleri islenemez */
                    if (link_active)
                    {
                        t3_timer = 0U;
                        iec104_process_i_frame(&package.frame.apci.i_frame);
                    }
                    else
                    {
                        close_protocol_session(IEC104_CLOSE_NOT_STARTED);
                        return;
                    }
                }
                else
                {
                    CSLOG("Unknown or damaged package!\r\n");
                }

        /* Handler iec104_reset() cagirmis olabilir: arabellek ve 'package'
         * sifirlandi, eski idx ile ilerlemek anlamsiz. */
        if(0U == iec104_rx_buffer_len)
        {
            package_ready = false;
            return;
        }

        idx += frame_length;
    }

    /* idx == 0 iken arabellegin basinda henuz tamamlanmamis bir kare vardir;
     * silinirse sonraki TCP parcasi karenin ortasindan baslar ve desync olur. */
    if(idx > 0)
    {
        if(idx < iec104_rx_buffer_len)
        {
            uint16_t remaining = iec104_rx_buffer_len - idx;
            memmove(iec104_rx_buffer, &iec104_rx_buffer[idx], remaining);
            iec104_rx_buffer_len = remaining;
            CSLOG("Remaining %d bytes in buffer\r\n", remaining);
        }
        else
        {
            iec104_rx_buffer_len = 0;
        }
    }

    /* Arabellekte kalan baytlar tanimi geregi eksik bir karedir; yeni veri
     * gelmeden tekrar ayristirmanin anlami yok. */
    package_ready = false;
}

void libiec104_poll(void)
{
    /* Once dolmus T1'i kontrol et: gec ACK kaydi teslim edildi saymamali,
     * gec TESTFR_CON ise suresi dolmus oturumu canli hale getirmemelidir. */
    if (session_started && (k_counter != 0U) &&
        ((protocol_tick - sent_at[ack_sn % IEC104_ACK_TIME_SLOTS]) >= config.t1_max))
    {
        close_protocol_session(IEC104_CLOSE_ACK_TIMEOUT);
        return;
    }
    if (session_started && wait_for_testfr_con && (testfr_timer >= config.t1_max))
    {
        close_protocol_session(IEC104_CLOSE_TESTFR_TIMEOUT);
        return;
    }
	if(package_ready)
	{
		iec104_process_package();
	}

	if (!session_started) {
		return;
	}

	if((w_counter >= config.w_max) || ((w_counter > 0) && (t2_timer >= config.t2_max)))
	{
        CSLOG("Sending ACK: %d\r\n", receive_sn);
		if(iec104_send_s_frame(receive_sn)){
			t2_timer = 0;
			w_counter = 0;
		}
	}

    if (!wait_for_testfr_con && (t3_timer >= (uint32_t)config.t3_max + IEC104_TEST_DELAY_SECONDS))
    {
        /* Hat bosta (idle) ise TESTFR gonder */
        CSLOG_WARN("T3 timer expired, sending TESTFR\r\n");
        t3_timer = 0;
        iec104_send_test_frame();
    }
    else
    {
        /* Hat bosta degil, bekleyen onay yok: yapilacak bir sey yok. */
    }


    if (stopdt_pending)
    {
        poll_stopdt();
    }
    if (initialization_pending && (protocol_tick >= config.t1_max))
    {
        close_protocol_session(IEC104_CLOSE_INIT_TIMEOUT);
        return;
    }
    if (link_active && initialization_pending)
    {
        iec104_send_end_of_initialization();
    }
    poll_command_reply();
    if (link_active && (command_reply.length == 0U) && !initialization_pending)
    {
        poll_event_record();
        poll_interrogation();
        if (INTERROGATION_IDLE == interrogation.stage)
        {
            (void)send_battery_warning(COT_SPONTANEOUS);
        }
    }
    if (link_active && (command_reply.length == 0U) && !initialization_pending &&
        (INTERROGATION_IDLE == interrogation.stage) &&
        (0U != config.periodical_send_interval) &&
        ((PERIODIC_IDLE != periodic_next) ||
         (periodical_send_interval >= config.periodical_send_interval)))
    {
        iec104_send_periodic_update();
    }
}

void iec104_send_M_SP_TB_1_spontan(ioa_3byte_t ioa, uint8_t value, uint8_t quality)
{
    iec104_package_t pkt;

    const size_t type_id_length = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + sizeof(m_sp_tb_1_t);

//    CSLOG("sizeof(apci_header_t): %zu\r\n", sizeof(apci_header_t));
//    CSLOG("sizeof(asdu_header_t): %zu\r\n", sizeof(asdu_header_t));
//    CSLOG("sizeof(m_dp_tb_1_object_t): %zu\r\n", sizeof(m_dp_tb_1_object_t));
//    CSLOG("TypeId: %d, Length: %zu\r\n", M_DP_TB_1, type_id_length);

    memset(&pkt, 0, type_id_length);

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = sizeof(m_sp_tb_1_t) + 10; // Object size + ASDU header + 1 object
    pkt.frame.apci.i_frame.format = 0x00; // I-Format
    pkt.frame.apci.i_frame.send_seq = send_sn & 0x7FFFU;
    pkt.frame.apci.i_frame.format2 = 0x00;
    pkt.frame.apci.i_frame.receive_seq = receive_sn & 0x7FFFU;
    pkt.frame.asdu_header.type_id = M_SP_TB_1; // Single Point Information
    pkt.frame.asdu_header.vsq.sq_bit = 0;
    pkt.frame.asdu_header.vsq.number_of_objects = 1; // 1 object 
    pkt.frame.asdu_header.cot.cause = COT_SPONTANEOUS;
    pkt.frame.asdu_header.cot.pn_bit = 0;
    pkt.frame.asdu_header.cot.test_bit = 0;
    pkt.frame.asdu_header.originator_address = config.originator_address;
    pkt.frame.asdu_header.common_asdu_address = config.common_address;

    // Single Point Information Object
    m_sp_tb_1_t *m_sp_tb_1 = (m_sp_tb_1_t *)&pkt.data[DATA_START_IDX];

    m_sp_tb_1->ioa = ioa;
    m_sp_tb_1->siq = make_siq(value, quality);

#ifdef IEC104_TEST   
    m_sp_tb_1->timestamp = cp56time2a_make(44073, 25, 21, 1, 5, 8, 25); 
#else
    m_sp_tb_1->timestamp = cp56time2a_now();
#endif

    iec104_send((uint8_t *)&pkt, type_id_length + 2); // +2 for start char and length byte
}


/* 31	Double-point information with time tag CP56Time2a */
void iec104_send_M_DP_TB_1_spontan(ioa_3byte_t ioa,  uint8_t value, uint8_t quality)
{
    iec104_package_t pkt;

    const size_t type_id_length = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + sizeof(m_dp_tb_1_t);

//    CSLOG("sizeof(apci_header_t): %zu\r\n", sizeof(apci_header_t));
//    CSLOG("sizeof(asdu_header_t): %zu\r\n", sizeof(asdu_header_t));
//    CSLOG("sizeof(m_dp_tb_1_object_t): %zu\r\n", sizeof(m_dp_tb_1_object_t));
//    CSLOG("TypeId: %d, Length: %zu\r\n", M_DP_TB_1, type_id_length);
    
    memset(&pkt, 0, type_id_length);

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = sizeof(m_dp_tb_1_t) + 10; // ASDU header + 1 object
    pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header.type_id = M_DP_TB_1; // Double Point Information with Time Tag
    pkt.frame.asdu_header.vsq.sq_bit = 0;
    pkt.frame.asdu_header.vsq.number_of_objects = 1; // 1 object 
    pkt.frame.asdu_header.cot.cause = COT_SPONTANEOUS;
    pkt.frame.asdu_header.cot.pn_bit = 0;
    pkt.frame.asdu_header.cot.test_bit = 0;
    pkt.frame.asdu_header.originator_address = config.originator_address;
    pkt.frame.asdu_header.common_asdu_address = config.common_address;
    // Double Point Information Object

    pkt.frame.m_dp_tb_1.ioa = ioa;
    pkt.frame.m_dp_tb_1.diq = make_diq(value, quality);
    pkt.frame.m_dp_tb_1.timestamp = cp56time2a_now();

   

    iec104_send((uint8_t *)&pkt, type_id_length + 2); // +2 for start char and length byte
}



void iec104_send_M_ME_TF_1(cot_t cot, ioa_3byte_t ioa, float value, qds_t quality)
{
    iec104_package_t pkt;

    const size_t type_id_length = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + sizeof(m_me_tf_1_t);

    memset(&pkt, 0, type_id_length);

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = sizeof(m_me_tf_1_t) + 10; // ASDU header + 1 object
    pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header = make_asdu_header(M_ME_TF_1, cot, config.originator_address, config.common_address, 1, 0); // Measured Value with Time Tag

    // Measured Value Object
    m_me_tf_1_t *m_me_tf_1 = (m_me_tf_1_t *)&pkt.data[DATA_START_IDX];

    m_me_tf_1->ioa = ioa;
    m_me_tf_1->value = value;
    m_me_tf_1->quality = quality;

#ifdef IEC104_TEST
    m_me_tf_1->timestamp = cp56time2a_make(19892, 2, 10, 3, 0, 8, 25);
#else
    m_me_tf_1->timestamp = cp56time2a_now();
#endif

    iec104_send((uint8_t *)&pkt, type_id_length + 2); // +2 for start char and length byte
}

/* ---------------------------------------------------------------
 * Olay gunlugu replay yayimcisi
 * Tek fault_log_t kaydini, kaydin KENDI CP56Time2a damgasiyla ve
 * COT_SPONTANEOUS ile canli ariza noktalarina gonderir: olay aninda
 * gonderilemeyen spontane bildirimin sonradan tekrar gonderilmesi
 * (store-and-forward, sartname 2.2.4.2). Iki ASDU: M_ME_TF_1 (akim +
 * sure) ve M_SP_TB_1 (kalici ariza + enerji + yuk akimi).
 *
 * Donus degeri semantigi (replay kilitlenmemesi icin kritik):
 *   false - yalnizca tasiyica/gonderme eksikligi (link kapali, k-
 *           pencere dolu, TX kuyrugu dolu): kayit yeniden denenecek
 *   true  - kayit islenmis sayilir (gonderildi VEYA yapisal olarak
 *           gecersiz oldugu icin atlandi); gecersiz kayit icin false
 *           donulurse read_newest_unsent hep ayni kaydi verir, replay
 *           kilitlenir
 *
 * in_use KONTROLU BILINCLI YOK: fider sonradan kapatilmis olsa bile
 * kayit gercek bir olaydir ve IOA varsayilani gecerlidir (nvram tum
 * hatlara IOA atar); IKM tanimadigi IOA'lari yok sayar. Kayitli veri
 * yapilandirma durumuna bakilmaksizin gider (sertname 2.2.4.2).
 *
 * Tracked delivery retains the second frame until accepted and only
 * completes after its master ACK. The untracked API requires two slots.
 * --------------------------------------------------------------- */
static ioa_3byte_t fault_record_ioa(const fault_log_t *record, uint8_t field)
{
    const uint32_t feeder = record->info.feeder;
    const uint8_t phase = record->info.phase;
    const bool permanent = (FAULT_LOG_TYPE_PERMANENT == record->info.type);
    switch (field)
    {
        case TEMPORARY_FAULT_FIELD_AKIM:
            return permanent ?
                iec104_get_feeder_permanent_fault_ariza_akimi_ioa(
                    feeder, phase, 0U) :
                iec104_get_feeder_temporary_fault_ariza_akimi_ioa(
                    feeder, phase, 0U);
        case TEMPORARY_FAULT_FIELD_SURE:
            return permanent ?
                iec104_get_feeder_permanent_fault_ariza_suresi_ioa(
                    feeder, phase, 0U) :
                iec104_get_feeder_temporary_fault_ariza_suresi_ioa(
                    feeder, phase, 0U);
        case TEMPORARY_FAULT_FIELD_ENERJI:
            return permanent ?
                iec104_get_feeder_permanent_fault_enerji_varyok_ioa(
                    feeder, phase, 0U) :
                iec104_get_feeder_temporary_fault_enerji_varyok_ioa(
                    feeder, phase, 0U);
        case TEMPORARY_FAULT_FIELD_YUK_AKIMI:
            return permanent ?
                iec104_get_feeder_permanent_fault_yuk_akimi_varyok_ioa(
                    feeder, phase, 0U) :
                iec104_get_feeder_temporary_fault_yuk_akimi_varyok_ioa(
                    feeder, phase, 0U);
        default:
            return iec104_make_ioa_3byte(0U);
    }
}

static bool send_fault_record_me(const fault_log_t *record)
{
    /* ASDU 1 - M_ME_TF_1: ariza akimi + ariza suresi (2 obje) */
    iec104_package_t pkt;
    const size_t me_len = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t)
                          + (sizeof(m_me_tf_1_t) * 2U);

    memset(&pkt, 0, me_len + 2U);

    pkt.frame.apci.start_char  = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = (uint8_t)((sizeof(m_me_tf_1_t) * 2U) + 10U);
    pkt.frame.apci.i_frame     = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header      = make_asdu_header(M_ME_TF_1,
        (cot_t){.cause = COT_SPONTANEOUS, .pn_bit = 0, .test_bit = 0},
        config.originator_address, config.common_address, 2U, 0U);

    m_me_tf_1_t *me = (m_me_tf_1_t *)&pkt.data[DATA_START_IDX];

    me[0].ioa       = fault_record_ioa(record, TEMPORARY_FAULT_FIELD_AKIM);
    me[0].value     = fault_log_current_amps(record);
    me[0].quality   = (qds_t){0};
    me[0].timestamp = record->tm;

    me[1].ioa       = fault_record_ioa(record, TEMPORARY_FAULT_FIELD_SURE);
    me[1].value     = (float)record->fault_duration_ms;
    me[1].quality   = (qds_t){0};
    me[1].timestamp = record->tm;

    return iec104_send(pkt.data, me_len + 2U);
}

static bool send_fault_record_sp(const fault_log_t *record, bool tracked)
{
    /* ASDU 2 - M_SP_TB_1: history energy and load state (2 objects). */
    iec104_package_t pkt;
    const size_t sp_len = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t)
                          + (sizeof(m_sp_tb_1_t) * 2U);

    memset(&pkt, 0, sp_len + 2U);

    pkt.frame.apci.start_char  = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = (uint8_t)((sizeof(m_sp_tb_1_t) * 2U) + 10U);
    pkt.frame.apci.i_frame     = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header      = make_asdu_header(M_SP_TB_1,
        (cot_t){.cause = COT_SPONTANEOUS, .pn_bit = 0, .test_bit = 0},
        config.originator_address, config.common_address, 2U, 0U);

    m_sp_tb_1_t *sp = (m_sp_tb_1_t *)&pkt.data[DATA_START_IDX];

    sp[0].ioa = fault_record_ioa(record, TEMPORARY_FAULT_FIELD_ENERJI);
    sp[0].siq = make_siq(record->info.power_status, 0U);
    sp[0].timestamp = record->tm;
    sp[1].ioa = fault_record_ioa(record, TEMPORARY_FAULT_FIELD_YUK_AKIMI);
    sp[1].siq = make_siq(record->info.nominal_current_status, 0U);
    sp[1].timestamp = record->tm;

    if (iec104_send(pkt.data, sp_len + 2U))
    {
        return true;
    }
    if (tracked)
    {
        /* The caller's record may be on the stack. Retain only the
         * remaining 34-byte frame, never a pointer to caller storage. */
        (void)memcpy(event_ack.pending_frame, pkt.data, sp_len + 2U);
        event_ack.pending_len = (uint8_t)(sp_len + 2U);
        return true;
    }
    return false;
}

static bool emit_fault_record(const fault_log_t *record, bool tracked)
{
    if (NULL == record)
    {
        return false;
    }

    if (!link_active)
    {
        return false;
    }

    if (record->info.feeder >= MAX_POWER_LINE_COUNT)
    {
        CSLOG_WARN("evtlog replay: gecersiz fider %u, kayit atlandi\r\n",
                   (unsigned)record->info.feeder);
        return true;
    }

    if (record->info.phase >= PHASE_MAX)
    {
        CSLOG_WARN("evtlog replay: gecersiz faz %u, kayit atlandi\r\n",
                   (unsigned)record->info.phase);
        return true;
    }

    const iec104_line_config_t *line = iec104_get_line_config(record->info.feeder);

    if (NULL == line)
    {
        CSLOG_WARN("evtlog replay: fider %u alinamadi, kayit atlandi\r\n",
                   (unsigned)record->info.feeder);
        return true;
    }

    const uint16_t required = tracked ? 1U : 2U;
    if ((k_counter + required) > config.k_max)
    {
        return false;
    }


    return send_fault_record_me(record) &&
           send_fault_record_sp(record, tracked);
}

bool iec104_emit_evtlog_record(const fault_log_t *record)
{
    return emit_fault_record(record, false);
}

static bool emit_alarm_record(const iec104_alarm_record_t *record)
{
    if (!link_active || (k_counter >= config.k_max))
    {
        return false;
    }
    if ((MAX_POWER_LINE_COUNT <= record->feeder) ||
        (PHASE_MAX <= record->phase) || (1U < record->active))
    {
        return true;
    }
    const iec104_line_config_t *line = iec104_get_line_config(record->feeder);
    if ((NULL == line) ||
        (0U == iec104_ioa_3byte_to_uint32(line->trip_failed[record->phase])))
    {
        return false;
    }
    iec104_package_t packet = {0};
    const size_t length = sizeof(apci_header_t) +
        sizeof(asdu_header_t) + sizeof(m_sp_tb_1_t);
    packet.frame.apci.start_char = IEC104_START_BYTE;
    packet.frame.apci.apdu_length = (uint8_t)(length - 2U);
    packet.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    packet.frame.asdu_header = make_asdu_header(M_SP_TB_1,
        (cot_t){.cause = COT_SPONTANEOUS}, config.originator_address,
        config.common_address, 1U, 0U);
    m_sp_tb_1_t *object = (m_sp_tb_1_t *)&packet.data[DATA_START_IDX];
    object->ioa = line->trip_failed[record->phase];
    object->siq = (siq_t){.spi = (0U != record->active),
                         .invalid = record->time.iv_bit};
    object->timestamp = record->time;
    return iec104_send((const uint8_t *)&packet, length);
}

static bool ioa_in_range(uint32_t ioa, uint32_t first, uint32_t length)
{
    return (ioa >= first) && ((ioa - first) < length);
}

static bool relay_or_din_ioa_in_range(uint32_t first, uint32_t length)
{
    if (first == 0U)
    {
        return false;
    }
    if (ioa_in_range(local_io.relay[0], first, length) || ioa_in_range(local_io.relay[1], first, length))
    {
        return true;
    }
    for (size_t i = 0U; i < IEC104_DIN_COUNT; i++)
    {
        if (ioa_in_range(local_io.din[i], first, length))
        {
            return true;
        }
    }
    return false;
}

static bool configured_ioa_overlaps(bool (*overlaps)(uint32_t first, uint32_t length), bool active_lines_only)
{
    if (overlaps(iec104_ioa_3byte_to_uint32(config.ioa_aku_uyarisi), 1U) ||
        overlaps(iec104_ioa_3byte_to_uint32(config.ioa_modem_reset), 1U))
    {
        return true;
    }
    const uint32_t span = TEMPORARY_FAULT_COUNT * TEMPORARY_FAULT_FIELDS_PER_RECORD * PHASE_MAX;
    for (uint32_t line_index = 0U; line_index < MAX_POWER_LINE_COUNT; line_index++)
    {
        const iec104_line_config_t *line = iec104_get_line_config(line_index);
        if ((line == NULL) || (active_lines_only && (line->in_use == 0U)))
        {
            continue;
        }
        const ioa_3byte_t *points[] = {line->anlik_akim, line->trip_failed,
            line->enerji_varyok, line->yuk_akimi_varyok, line->rf_haberlesme_varyok};
        for (size_t field = 0U; field < sizeof(points) / sizeof(points[0]); field++)
        {
            for (size_t phase = 0U; phase < PHASE_MAX; phase++)
            {
                if (overlaps(iec104_ioa_3byte_to_uint32(points[field][phase]), 1U))
                {
                    return true;
                }
            }
        }
        const uint32_t temporary = iec104_ioa_3byte_to_uint32(line->temporary_fault);
        const uint32_t permanent = iec104_ioa_3byte_to_uint32(line->permanent_fault);
        if (overlaps(temporary + line_index * span, span) ||
            overlaps(permanent + line_index * span, span))
        {
            return true;
        }
    }
    return false;
}

bool iec104_alarm_ack_range_available(void)
{
    return !configured_ioa_overlaps(iec104_alarm_ack_range_overlaps, false);
}

static bool emit_alarm_ack_record(const iec104_alarm_ack_record_t *record)
{
    if (!link_active || (k_counter >= config.k_max) || !iec104_alarm_ack_range_available())
    {
        return false;
    }
    if ((record->feeder >= MAX_POWER_LINE_COUNT) || (record->phase >= PHASE_MAX))
    {
        return false;
    }
    iec104_package_t packet = {0};
    const size_t length = sizeof(apci_header_t) + sizeof(asdu_header_t) + sizeof(m_sp_tb_1_t);
    packet.frame.apci.start_char = IEC104_START_BYTE;
    packet.frame.apci.apdu_length = (uint8_t)(length - 2U);
    packet.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    packet.frame.asdu_header = make_asdu_header(M_SP_TB_1,
        (cot_t){.cause = COT_SPONTANEOUS}, config.originator_address, config.common_address, 1U, 0U);
    m_sp_tb_1_t *object = (m_sp_tb_1_t *)&packet.data[DATA_START_IDX];
    object->ioa = iec104_make_ioa_3byte(IEC104_ALARM_ACK_IOA_FIRST + (uint32_t)record->feeder * 3U + record->phase);
    object->siq = (siq_t){.spi = 1U, .invalid = record->time.iv_bit};
    object->timestamp = record->time;
    return iec104_send((const uint8_t *)&packet, length);
}

static bool emit_din_record(const iec104_din_record_t *record)
{
    if (!link_active || initialization_pending || (command_reply.length != 0U) ||
        (interrogation.stage != INTERROGATION_IDLE) || (record->channel >= IEC104_DIN_COUNT) ||
        configured_ioa_overlaps(relay_or_din_ioa_in_range, true))
    {
        return false;
    }
    iec104_package_t packet = {0};
    const size_t length = DATA_START_IDX + sizeof(m_sp_tb_1_t);
    packet.frame.apci.start_char = IEC104_START_BYTE;
    packet.frame.apci.apdu_length = (uint8_t)(length - 2U);
    packet.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    packet.frame.asdu_header = make_asdu_header(M_SP_TB_1, (cot_t){.cause = COT_SPONTANEOUS},
                                               config.originator_address, config.common_address, 1U, 0U);
    const m_sp_tb_1_t point = {.ioa = iec104_make_ioa_3byte(local_io.din[record->channel]),
                               .siq = {.spi = (record->active != 0U)}, .timestamp = record->time};
    (void)memcpy(&packet.data[DATA_START_IDX], &point, sizeof(point));
    return iec104_send(packet.data, length);
}

bool iec104_emit_event_record(const iec104_event_record_t *record)
{
    if (NULL == record)
    {
        return false;
    }
    switch (record->kind)
    {
        case IEC104_EVENT_FAULT:
            return iec104_emit_evtlog_record(&record->payload.fault);
        case IEC104_EVENT_TRIP_FAILURE:
            return emit_alarm_record(&record->payload.alarm);
        case IEC104_EVENT_TRIP_FAILURE_ACK:
            return emit_alarm_ack_record(&record->payload.alarm_ack);
        case IEC104_EVENT_DIN_CHANGE:
            return emit_din_record(&record->payload.din);
        default:
            return true;
    }
}

bool iec104_event_ack_pending(void)
{
    return NULL != event_ack.on_ack;
}

bool iec104_emit_event_record_tracked(const iec104_event_record_t *record,
                                     uint16_t record_id,
                                     iec104_event_ack_fn_t on_ack)
{
    if ((NULL == record) || (NULL == on_ack) || iec104_event_ack_pending())
    {
        return false;
    }
    const uint16_t before = send_sn;
    const bool accepted = (IEC104_EVENT_FAULT == record->kind) ?
        emit_fault_record(&record->payload.fault, true) :
        iec104_emit_event_record(record);
    if (!accepted)
    {
        return false;
    }
    if ((before == send_sn) || (ack_sn == send_sn))
    {
        on_ack(record_id);
        return true;
    }
    event_ack.record_id = record_id;
    event_ack.end_sn = send_sn;
    event_ack.on_ack = on_ack;
    return true;
}

void iec104_send_C_SC_NA_1(cot_t cot, ioa_3byte_t ioa, sco_command_state_t scs, qualifier_of_command_t qu, se_bit_t se_bit)
{
    iec104_package_t pkt;

    const size_t type_id_length = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + sizeof(c_sc_na_1_t);

    memset(&pkt, 0, type_id_length);

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = sizeof(c_sc_na_1_t) + 10; // ASDU header + 1 object
    pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header = make_asdu_header(C_SC_NA_1, cot,  config.originator_address, config.common_address, 1, 0); // Single Command

    // Single Command Object
    c_sc_na_1_t *c_sc_na_1 = (c_sc_na_1_t *)&pkt.data[DATA_START_IDX];

    c_sc_na_1->ioa = ioa;
    c_sc_na_1->sco.scs = scs;
    c_sc_na_1->sco.reserved = 0; // Reserved bit
    c_sc_na_1->sco.qu = qu; // Qualifier of Command
    c_sc_na_1->sco.se_bit = se_bit; // S/E bit

    iec104_send((uint8_t *)&pkt, type_id_length + 2); // +2 for start char and length byte
}

void iec104_send_C_DC_NA_1(cot_t cot, ioa_3byte_t ioa, dco_command_state_t dcs, qualifier_of_command_t qu, se_bit_t se_bit)
{
    iec104_package_t pkt;
    const size_t type_id_length = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + sizeof(c_dc_na_1_t);
    memset(&pkt, 0, type_id_length);
    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = sizeof(c_dc_na_1_t) + 10; // ASDU header + 1 object
    pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header = make_asdu_header(C_DC_NA_1, cot, config.originator_address, config.common_address, 1, 0); // Double Command
    // Double Command Object
    c_dc_na_1_t *c_dc_na_1 = (c_dc_na_1_t *)&pkt.data[DATA_START_IDX];
    c_dc_na_1->ioa = ioa;
    c_dc_na_1->dco.dcs = dcs;
    c_dc_na_1->dco.qu = qu;
    c_dc_na_1->dco.se_bit = se_bit;
    

    iec104_send((uint8_t *)&pkt, type_id_length + 2); // +2 for start char and length byte
}





























//---------->>> APPLICATON <<<------------
//---------->>> APPLICATON <<<------------
//---------->>> APPLICATON <<<------------
//---------->>> APPLICATON <<<------------
//---------->>> APPLICATON <<<------------
//---------->>> APPLICATON <<<------------
//---------->>> APPLICATON <<<------------
//---------->>> APPLICATON <<<------------
//---------->>> APPLICATON <<<------------


#if 0
void iec104_send_phase_currents(const ioa_3byte_t *ioas, const float *currents, qds_t *quality)
{
    iec104_package_t pkt;

    const size_t type_id_length = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + sizeof(m_me_tf_1_t)*3;

    memset(&pkt, 0, type_id_length);

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = sizeof(m_me_tf_1_t)*3 + 10; // ASDU header + 3 object
    pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header = make_asdu_header(M_ME_TF_1, (cot_t){.cause = COT_SPONTANEOUS, .pn_bit = 0, .test_bit = 0}, config.originator_address, config.common_address, 3, 0); // Measured Value with Time Tag

    // Measured Value Object
    m_me_tf_1_t *m_me_tf_1 = (m_me_tf_1_t *)&pkt.data[DATA_START_IDX];

#ifdef IEC104_TEST
    cp56time2a_t timestamp = cp56time2a_make(43665, 18, 15, 14, 4, 8, 25);
#else
    cp56time2a_t timestamp = cp56time2a_now();
#endif

    for (int i = 0; i < 3; i++) 
    {
        m_me_tf_1[i].ioa = ioas[i];
        m_me_tf_1[i].value = currents[i];
        m_me_tf_1[i].quality = quality[i];
        m_me_tf_1[i].timestamp = timestamp;
    }

    iec104_send((uint8_t *)&pkt, type_id_length + 2); // +2 for start char and length byte
}
 
void iec104_send_currents(const breaker_t *breaker)
{
    if(breaker == NULL) {
        CSLOG("Invalid breaker data\r\n");
        return;
    }

    for(int i = 0; i < MAX_POWER_LINE_COUNT; i++ )
    {
        if(breaker->line[i].iec104.in_use)
        {
            float currents[3];
            qds_t quality[3];

            for(int j = PHASE_R; j < PHASE_MAX; j++)
            {
            	if(iec_io.read_m_me_tf_1(breaker->line[i].iec104.anlik_akim[j], &currents[j], &quality[j]) != 0)
            	{
					CSLOG("Failed to read current for line %d, phase %d\r\n", i, j);
					currents[j] = 0.0f; // Default value on read failure
					quality[j].invalid = 1; // Mark quality as invalid
            	}
			}

            CSLOG("Sending Currents for line %d: I1: %.2f, I2: %.2f, I3: %.2f\r\n",
                   i, currents[0], currents[1], currents[2]);

            iec104_send_phase_currents(breaker->line[i].iec104.m_me_tf_1_ioa, currents, quality);
        }
    }
}

static void send_breaker_states(const ioa_3byte_t *ioas, const siq_t *siqs)
{
    iec104_package_t pkt;

    const size_t type_id_length = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + sizeof(m_sp_tb_1_t)*3;

    memset(&pkt, 0, type_id_length);

    pkt.frame.apci.start_char = IEC104_START_BYTE;
    pkt.frame.apci.apdu_length = sizeof(m_sp_tb_1_t)*3 + 10; // ASDU header + 3 object
    pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    pkt.frame.asdu_header = make_asdu_header(M_SP_TB_1, (cot_t){.cause = COT_SPONTANEOUS, .pn_bit = 0, .test_bit = 0}, config.originator_address, config.common_address, 3, 0);

    m_sp_tb_1_t *m_sp_tb_1 = (m_sp_tb_1_t *)&pkt.data[DATA_START_IDX];

#ifdef IEC104_TEST
    cp56time2a_t timestamp = cp56time2a_make(29295, 17, 15, 14, 4, 8, 25);
#else
    cp56time2a_t timestamp = cp56time2a_now();
#endif

    for (int i = 0; i < 3; i++) {
        m_sp_tb_1[i].ioa = ioas[i];
        m_sp_tb_1[i].siq = siqs[i]; // Single Point Information with Quality descriptor
        m_sp_tb_1[i].timestamp = timestamp;
    }

    iec104_send((uint8_t *)&pkt, type_id_length + 2); // +2 for start char and length byte
}

void iec104_send_breaker_states(const breaker_t *breaker)
{
    if(breaker == NULL) {
        CSLOG("Invalid breaker data\r\n");
        return;
    }

    for(int i = 0; i < MAX_POWER_LINE_COUNT; i++ )
    {
        if(breaker->line[i].iec104.in_use)
        {
            siq_t siq[3] = {0};

            for(int j = PHASE_R; j < PHASE_MAX; j++)
            {
				if(iec_io.read_m_sp_tb_1(breaker->line[i].iec104.m_sp_tb_1_ioa[PHASE_R], &siq[0]))
				{
					CSLOG("Failed to read breaker state for line %d, phase %d\r\n", i, j);
					siq[j].invalid = 1; // Mark quality as invalid
				}
            }

            CSLOG("Sending breaker states for line %d: R: %d, S: %d, T: %d\r\n",
                   i, siq[0], siq[1], siq[2]);

            send_breaker_states(breaker->line[i].iec104.m_sp_tb_1_ioa, siq);
        }
    }
}
#endif
 

/* GI 20 keeps the value/quality prefix and omits each CP56Time2a tail. */
static bool send_live_snapshot(iec104_package_t *pkt, size_t length)
{
    if (COT_INTERROGATED_STATION == pkt->frame.asdu_header.cot.cause)
    {
        size_t source_size;
        size_t object_size;

        _Static_assert(offsetof(m_me_tf_1_t, timestamp) ==
                       sizeof(m_me_nc_1_t), "Measured value prefix size");
        _Static_assert(offsetof(m_sp_tb_1_t, timestamp) ==
                       sizeof(m_sp_na_1_t), "Single point prefix size");

        switch (pkt->frame.asdu_header.type_id)
        {
            case M_ME_TF_1:
                source_size = sizeof(m_me_tf_1_t);
                object_size = sizeof(m_me_nc_1_t);
                pkt->frame.asdu_header.type_id = M_ME_NC_1;
                break;

            case M_SP_TB_1:
                source_size = sizeof(m_sp_tb_1_t);
                object_size = sizeof(m_sp_na_1_t);
                pkt->frame.asdu_header.type_id = M_SP_NA_1;
                break;

            default:
                return false;
        }

        const size_t count = pkt->frame.asdu_header.vsq.number_of_objects;
        for (size_t index = 0U; count > index; index++)
        {
            memmove(&pkt->data[DATA_START_IDX + index * object_size],
                    &pkt->data[DATA_START_IDX + index * source_size],
                    object_size);
        }
        length = DATA_START_IDX + count * object_size;
        pkt->frame.apci.apdu_length = (uint8_t)(length - 2U);
    }

    return iec104_send(pkt->data, length);
}

bool iec104_send_phase_currents(cause_of_transmission_t cause)
{
    CSLOG("Sending phase currents\r\n");

    uint8_t active_powerline_count = breaker_get_active_powerline_count();

    if (active_powerline_count == 0)
    {
        CSLOG("No active power lines, skipping\r\n");
        return true;
    }
    // Max APDU(255) - 1StartByte - 1LengthByte - 4APCI - 6ASDU header --> 243 byte for objects, payload maks
    // IEC 104 APDU max 253 byte, ASDU header 10 byte
    // Max obje sayisi: (253 - 10) / sizeof(m_me_tf_1_t)
    const uint8_t max_objs_per_packet = (253 - 10) / sizeof(m_me_tf_1_t);

    // (maks 8 hat * 3 faz = 24 obje)
    m_me_tf_1_t objects[MAX_POWER_LINE_COUNT * 3];
    uint8_t obj_count = 0;

    for (uint32_t power_line = 0U; power_line < MAX_POWER_LINE_COUNT; power_line++)
    {
        const iec104_line_config_t *line = iec104_get_line_config(power_line);

        if (line == NULL || !line->in_use) {
            continue;
        }

        for (uint8_t phase = 0U; phase < 3; phase++)
        {
            float value;
            qds_t quality;
            cp56time2a_t timestamp;

            iec_io.get_anlik_akim(power_line, phase, &value, &quality, &timestamp);

            objects[obj_count].ioa = line->anlik_akim[phase];
            objects[obj_count].value = value;
            objects[obj_count].quality = quality;
            objects[obj_count].timestamp = timestamp;
            obj_count++;
        }
    }

    // Paketlere bol ve gonder
    uint8_t sent = 0;
    while (sent < obj_count)
    {
        uint8_t batch = obj_count - sent;
        if (batch > max_objs_per_packet) {
            batch = max_objs_per_packet;
        }

        iec104_package_t pkt;
        const uint8_t apdu_len = (uint8_t)((sizeof(m_me_tf_1_t) * batch) + 10U); // ASDU header + batch * object size
        const size_t total_len = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + (sizeof(m_me_tf_1_t) * batch); // Start char ve length byte APDU uzunluguna dahil edilmez

        memset(&pkt, 0, total_len);

        pkt.frame.apci.start_char = IEC104_START_BYTE;
        pkt.frame.apci.apdu_length = apdu_len;
        pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
        pkt.frame.asdu_header = make_asdu_header(M_ME_TF_1,
            (cot_t){.cause = cause, .pn_bit = 0, .test_bit = 0},
            config.originator_address, config.common_address, batch, 0);

        memcpy(&pkt.data[DATA_START_IDX], &objects[sent], sizeof(m_me_tf_1_t) * batch);

        CSLOG("Sending phase currents: %d objects (sent: %d/%d)\r\n", batch, sent + batch, obj_count);
        if (!send_live_snapshot(&pkt, total_len + 2U)) {
            break;
        }

        sent += batch;
    }

    return (sent >= obj_count);
}




bool iec104_send_energy_states(cause_of_transmission_t cause)
{
    CSLOG("Sending energy states\r\n");

    uint8_t active_powerline_count = breaker_get_active_powerline_count();

    if (active_powerline_count == 0)
    {
        CSLOG("No active power lines, skipping\r\n");
        return true;
    }

    // IEC 104 APDU max 253 byte, ASDU header 10 byte
    // Max obje sayisi: (253 - 10) / sizeof(m_sp_tb_1_t)
    const uint8_t max_objs_per_packet = (253 - 10) / sizeof(m_sp_tb_1_t);

    // (maks 8 hat * 3 faz = 24 obje)
    m_sp_tb_1_t objects[MAX_POWER_LINE_COUNT * 3];
    uint8_t obj_count = 0;

    for (uint32_t power_line = 0U; power_line < MAX_POWER_LINE_COUNT; power_line++)
    {
        const iec104_line_config_t *line = iec104_get_line_config(power_line);

        if (line == NULL || !line->in_use) {
            continue;
        }

        for (uint8_t phase = 0U; phase < 3; phase++)
        {
        	siq_t siq;
            cp56time2a_t timestamp;

            iec_io.get_enerji_varyok(power_line, phase, &siq, &timestamp);

            objects[obj_count].ioa = line->enerji_varyok[phase];
            objects[obj_count].siq = siq;
            objects[obj_count].timestamp = timestamp;
            obj_count++;
        }
    }

    // Paketlere bol ve gonder
    uint8_t sent = 0;
    while (sent < obj_count)
    {
        uint8_t batch = obj_count - sent;
        if (batch > max_objs_per_packet) {
            batch = max_objs_per_packet;
        }

        iec104_package_t pkt;
        const uint8_t apdu_len = (uint8_t)((sizeof(m_sp_tb_1_t) * batch) + 10U); // ASDU header + batch * object size
        const size_t total_len = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + (sizeof(m_sp_tb_1_t) * batch); // Start char ve length byte APDU uzunluguna dahil edilmez

        memset(&pkt, 0, total_len);

        pkt.frame.apci.start_char = IEC104_START_BYTE;
        pkt.frame.apci.apdu_length = apdu_len;
        pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
        pkt.frame.asdu_header = make_asdu_header(M_SP_TB_1,
            (cot_t){.cause = cause, .pn_bit = 0, .test_bit = 0},
            config.originator_address, config.common_address, batch, 0);

        memcpy(&pkt.data[DATA_START_IDX], &objects[sent], sizeof(m_sp_tb_1_t) * batch);

        CSLOG("Sending energy states: %d objects (sent: %d/%d)\r\n", batch, sent + batch, obj_count);
        if (!send_live_snapshot(&pkt, total_len + 2U)) {
            break;
        }

        sent += batch;
    }

    return (sent >= obj_count);
}

bool iec104_send_load_current_states(cause_of_transmission_t cause)
{
    CSLOG("Sending load current states\r\n");

    uint8_t active_powerline_count = breaker_get_active_powerline_count();

    if (active_powerline_count == 0)
    {
        CSLOG("No active power lines, skipping\r\n");
        return true;
    }

/*
    |<-- Sabit Header -->|<----------- APCI ----------->|<-------------- ASDU Header ------------->|<------------------- ASDU Veri (Information Objects) -------------->|
    +-------+------------+----+----+----+----+----------+----+-----+-----+------------+------------+-----------+-----------+     +-----------+---------------------------+
    | START |   LENGTH   | I1 | I2 | I3 | I4 | TYPE ID  |VSQ | COT | COT | ASDU ADDR  | ASDU ADDR  |  OBJE 1   |  OBJE 2   | ... |  OBJE 22  | BOS / ARTIK ALAN          |
    | (0x68)| (Max 253)  |    |    |    |    | (M_SP_TB)|(22)| (L) | (H) |    (L)     |    (H)     | (11 Byte) | (11 Byte) |     | (11 Byte) | (Max 1 Byte)              |
    +-------+------------+----+----+----+----+----------+----+-----+-----+------------+------------+-----------+-----------+     +-----------+---------------------------+
    | 1 Byte|   1 Byte   |      4 Byte       |  1 Byte  | 1B |  1B |  1B |   1 Byte   |   1 Byte   | <------- 11 Byte ------>     <-- 11 B -->| 243 - (22*11) = 1 Byte   |
    +-------+------------+-------------------+----------+----+-----+-----+------------+------------+-----------------------+     +-----------+---------------------------+
            |                                |<---------------------------------------  Length (Toplam 253 Byte)  ------------------------------------------------------>|
            |<--------------------------------------------------------- APDU (Toplam 255 Byte) ------------------------------------------------------------------------->|
*/
    // Toplam APDU uzunluk siniri (Start byte haric)
    const uint8_t MAX_APDU_LEN = 253;
    // Protokol Overhead (APCI 4 byte + ASDU Header 6 byte)
    const uint8_t PROTOCOL_OVERHEAD = 10;
    // Kullanilabilir alan: 243 byte
    const uint8_t MAX_DATA_SPACE = MAX_APDU_LEN - PROTOCOL_OVERHEAD;
    const uint8_t max_objs_per_packet = MAX_DATA_SPACE / sizeof(m_sp_tb_1_t);

    // (maks 8 hat * 3 faz = 24 obje)
    m_sp_tb_1_t objects[MAX_POWER_LINE_COUNT * 3];
    uint8_t obj_count = 0;

    for (uint32_t power_line = 0U; power_line < MAX_POWER_LINE_COUNT; power_line++)
    {
        const iec104_line_config_t *line = iec104_get_line_config(power_line);

        if (line == NULL || !line->in_use) {
            continue;
        }

        for (uint8_t phase = 0U; phase < 3; phase++)
        {
        	siq_t siq;
            cp56time2a_t timestamp;

            iec_io.get_yuk_akimi_varyok(power_line, phase, &siq, &timestamp);

            objects[obj_count].ioa = line->yuk_akimi_varyok[phase];
            objects[obj_count].siq = siq;
            objects[obj_count].timestamp = timestamp;
            obj_count++;
        }
    }

    // Paketlere bol ve gonder
    uint8_t sent = 0;
    while (sent < obj_count)
    {
        uint8_t batch = obj_count - sent;
        if (batch > max_objs_per_packet) {
            batch = max_objs_per_packet;
        }

        iec104_package_t pkt = {0};
        uint8_t data_len = batch * sizeof(m_sp_tb_1_t);
        // APDU  = APCI_Kontrol(4) + ASDU_Header(6) + Veri (Max 253)  // Start char ve length byte APDU uzunluguna dahil edilmez
        uint8_t apdu_len = 4 + 6 + data_len;

        pkt.frame.apci.start_char = IEC104_START_BYTE;
        pkt.frame.apci.apdu_length = apdu_len;
        pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
        pkt.frame.asdu_header = make_asdu_header(M_SP_TB_1,
            (cot_t){.cause = cause, .pn_bit = 0, .test_bit = 0},
            config.originator_address, config.common_address, batch, 0);

        memcpy(&pkt.data[DATA_START_IDX], &objects[sent], sizeof(m_sp_tb_1_t) * batch);

        CSLOG("Sending load current states: %d objects (sent: %d/%d)\r\n", batch, sent + batch, obj_count);
        if (!send_live_snapshot(&pkt, (size_t)apdu_len + 2U)) {
            break;
        }

        sent += batch;
    }

    return (sent >= obj_count);
}

static bool send_rf_state_objects(cause_of_transmission_t cause,
                                  const m_sp_tb_1_t *objects, uint8_t obj_count)
{
    const uint8_t max_objs_per_packet = (253U - 10U) / sizeof(m_sp_tb_1_t);
    // Paketlere bol ve gonder
    uint8_t sent = rf_snapshot_next;
    while (sent < obj_count)
    {
        uint8_t batch = obj_count - sent;
        if (batch > max_objs_per_packet) {
            batch = max_objs_per_packet;
        }

        iec104_package_t pkt;
        const uint8_t apdu_len = (uint8_t)((sizeof(m_sp_tb_1_t) * batch) + 10U); // ASDU header + batch * object size
        const size_t total_len = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t) + (sizeof(m_sp_tb_1_t) * batch); // Start char ve length byte APDU uzunluguna dahil edilmez

        memset(&pkt, 0, total_len);

        pkt.frame.apci.start_char = IEC104_START_BYTE;
        pkt.frame.apci.apdu_length = apdu_len;
        pkt.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
        pkt.frame.asdu_header = make_asdu_header(M_SP_TB_1,
            (cot_t){.cause = cause, .pn_bit = 0, .test_bit = 0},
            config.originator_address, config.common_address, batch, 0);

        memcpy(&pkt.data[DATA_START_IDX], &objects[sent], sizeof(m_sp_tb_1_t) * batch);

        CSLOG("Sending RF communication states: %d objects (sent: %d/%d)\r\n", batch, sent + batch, obj_count);
        if (!send_live_snapshot(&pkt, total_len + 2U)) {
            break;
        }

        sent += batch;
        rf_snapshot_next = sent;
    }

    if (sent >= obj_count)
    {
        rf_snapshot_next = 0U;
        return true;
    }
    return false;
}

bool iec104_send_rf_communication_states(cause_of_transmission_t cause)
{
    CSLOG("Sending RF communication states\r\n");

    // IEC 104 APDU max 253 byte, ASDU header 10 byte
    // Max obje sayisi: (253 - 10) / sizeof(m_sp_tb_1_t)

    // (maks 8 hat * 3 faz = 24 obje)
    m_sp_tb_1_t objects[MAX_POWER_LINE_COUNT * 3U * 2U];
    uint8_t obj_count = 0;

    for (uint32_t power_line = 0U; power_line < MAX_POWER_LINE_COUNT; power_line++)
    {
        const iec104_line_config_t *line = iec104_get_line_config(power_line);

        if (line == NULL || !line->in_use) {
            continue;
        }

        for (uint8_t phase = 0U; phase < 3; phase++)
        {
        	siq_t siq;
            cp56time2a_t timestamp;

            iec_io.get_rf_haberlesme_varyok(power_line, phase, &siq, &timestamp);

            objects[obj_count].ioa = line->rf_haberlesme_varyok[phase];
            objects[obj_count].siq = siq;
            objects[obj_count].timestamp = timestamp;
            obj_count++;
            if (NULL != iec_io.get_trip_failed)
            {
                siq = (siq_t){.invalid = 1U};
                timestamp = (cp56time2a_t){.iv_bit = 1U};
                (void)iec_io.get_trip_failed(power_line, phase,
                                             &siq, &timestamp);
                objects[obj_count].ioa = line->trip_failed[phase];
                objects[obj_count].siq = siq;
                objects[obj_count].timestamp = timestamp;
                obj_count++;
            }
        }
    }

    return send_rf_state_objects(cause, objects, obj_count);
}


/* ---------------------------------------------------------------
 * Fault gonderim engine'leri
 * Tum 8 "iec104_send_feeder_xxx_faults_yyy" public fonksiyonu
 * bu 2 static engine uzerinden calisir.
 * --------------------------------------------------------------- */

typedef enum 
{
    FAULT_ME_FIELD_ARIZA_AKIMI,
    FAULT_ME_FIELD_ARIZA_SURESI,
} fault_me_field_t;

typedef enum 
{
    FAULT_SP_FIELD_YUK_AKIMI,
    FAULT_SP_FIELD_ENERJI_VARYOK,
} fault_sp_field_t;

/* Engine: M_ME_TF_1 (olculen float deger + timestamp)
 * resume_index kalinan nesne indisini tasir: kuyruk veya k-penceresi dolarsa
 * yayim durur ve false doner; cagiran bekleyip ayni durumla devam eder. */
static bool send_fault_me_tf_1(uint8_t feeder_id, phase_id_t phase, fault_log_type_t log_type, fault_me_field_t field,
    cause_of_transmission_t cause, uint8_t *resume_index)
{
    uint8_t max_objs_per_packet = (253 - 10) / sizeof(m_me_tf_1_t);
    if (max_objs_per_packet > TEMPORARY_FAULT_COUNT) {
        max_objs_per_packet = TEMPORARY_FAULT_COUNT;
    }

    m_me_tf_1_t objects[TEMPORARY_FAULT_COUNT * 3];
    uint8_t obj_count = 0;

    phase_id_t start_phase = (phase == PHASE_ALL) ? PHASE_L1 : phase;
    phase_id_t end_phase   = (phase == PHASE_ALL) ? PHASE_MAX : (phase_id_t)(phase + 1);

    for (phase_id_t phase_id = start_phase; phase_id < end_phase; phase_id++) 
    {
        uint8_t fault_count = (log_type == FAULT_LOG_TYPE_TEMPORARY)
            ? fault_log_get_temp_count(feeder_id, phase_id)
            : fault_log_get_perm_count(feeder_id, phase_id);

        fault_log_t log;
        for (uint8_t index = 0U; index < fault_count; index++)
        {
            if (!fault_log_read_nth(feeder_id, phase_id, log_type, index, &log)) {
                continue;
            }

            ioa_3byte_t ioa;
            if (log_type == FAULT_LOG_TYPE_TEMPORARY) 
            {
                ioa = (field == FAULT_ME_FIELD_ARIZA_AKIMI)
                    ? iec104_get_feeder_temporary_fault_ariza_akimi_ioa(feeder_id, phase_id, index)
                    : iec104_get_feeder_temporary_fault_ariza_suresi_ioa(feeder_id, phase_id, index);
            } 
            else 
            {
                ioa = (field == FAULT_ME_FIELD_ARIZA_AKIMI)
                    ? iec104_get_feeder_permanent_fault_ariza_akimi_ioa(feeder_id, phase_id, index)
                    : iec104_get_feeder_permanent_fault_ariza_suresi_ioa(feeder_id, phase_id, index);
            }

            objects[obj_count].ioa       = ioa;
            objects[obj_count].value     = (field == FAULT_ME_FIELD_ARIZA_AKIMI)
                                           ? fault_log_current_amps(&log)
                                           : (float)log.fault_duration_ms;
            objects[obj_count].quality   = (qds_t){0};
            objects[obj_count].timestamp = log.tm;
            obj_count++;
        }
    }

    uint8_t sent = (NULL != resume_index) ? *resume_index : 0U;
    while (sent < obj_count)
    {
        uint8_t batch = obj_count - sent;
        if (batch > max_objs_per_packet) { 
            batch = max_objs_per_packet; 
        }

        iec104_package_t pkt = {0};
        const uint8_t apdu_len  = (uint8_t)((sizeof(m_me_tf_1_t) * batch) + 10U);
        const size_t  total_len = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t)
                                  + (sizeof(m_me_tf_1_t) * batch);

        pkt.frame.apci.start_char  = IEC104_START_BYTE;
        pkt.frame.apci.apdu_length = apdu_len;
        pkt.frame.apci.i_frame     = make_iframe_control(send_sn, receive_sn);
        pkt.frame.asdu_header      = make_asdu_header(M_ME_TF_1,
            (cot_t){.cause = cause, .pn_bit = 0, .test_bit = 0},
            config.originator_address, config.common_address, batch, 0);

        memcpy(&pkt.data[DATA_START_IDX], &objects[sent], sizeof(m_me_tf_1_t) * batch);
        CSLOG("Sending fault ME_TF_1 (field=%d, type=%d): %d objs (sent %d/%d)\r\n",
              field, log_type, batch, sent + batch, obj_count);

        if (!iec104_send((uint8_t *)&pkt, total_len + 2))
        {
            break;
        }

        sent += batch;
    }

    if (NULL != resume_index)
    {
        *resume_index = sent;
    }

    return (sent >= obj_count);
}

/* Engine: M_SP_TB_1 (tek-bit durum + timestamp) */
static bool send_fault_sp_tb_1(uint8_t feeder_id, phase_id_t phase, fault_log_type_t log_type, fault_sp_field_t field,
    cause_of_transmission_t cause, uint8_t *resume_index)
{
    uint8_t max_objs_per_packet = (253 - 10) / sizeof(m_sp_tb_1_t);
    if (max_objs_per_packet > TEMPORARY_FAULT_COUNT) {
        max_objs_per_packet = TEMPORARY_FAULT_COUNT;
    }

    m_sp_tb_1_t objects[TEMPORARY_FAULT_COUNT * 3];
    uint8_t obj_count = 0;

    phase_id_t start_phase = (phase == PHASE_ALL) ? PHASE_L1 : phase;
    phase_id_t end_phase   = (phase == PHASE_ALL) ? PHASE_MAX : (phase_id_t)(phase + 1);

    for (phase_id_t phase_id = start_phase; phase_id < end_phase; phase_id++) 
    {
        uint8_t fault_count = (log_type == FAULT_LOG_TYPE_TEMPORARY)
            ? fault_log_get_temp_count(feeder_id, phase_id)
            : fault_log_get_perm_count(feeder_id, phase_id);

        fault_log_t log;
        for (uint8_t index = 0U; index < fault_count; index++)
        {
            if (!fault_log_read_nth(feeder_id, phase_id, log_type, index, &log)) {
                continue;
            }

            ioa_3byte_t ioa;
            if (log_type == FAULT_LOG_TYPE_TEMPORARY)
            {
                ioa = (field == FAULT_SP_FIELD_YUK_AKIMI)
                    ? iec104_get_feeder_temporary_fault_yuk_akimi_varyok_ioa(feeder_id, phase_id, index)
                    : iec104_get_feeder_temporary_fault_enerji_varyok_ioa(feeder_id, phase_id, index);
            } 
            else 
            {
                ioa = (field == FAULT_SP_FIELD_YUK_AKIMI)
                    ? iec104_get_feeder_permanent_fault_yuk_akimi_varyok_ioa(feeder_id, phase_id, index)
                    : iec104_get_feeder_permanent_fault_enerji_varyok_ioa(feeder_id, phase_id, index);
            }

            objects[obj_count].ioa       = ioa;
            objects[obj_count].siq       = (siq_t){.spi = (field == FAULT_SP_FIELD_YUK_AKIMI)
                                           ? log.info.nominal_current_status
                                           : log.info.power_status};
            objects[obj_count].timestamp = log.tm;
            obj_count++;
        }
    }

    uint8_t sent = (NULL != resume_index) ? *resume_index : 0U;
    while (sent < obj_count) 
    {
        uint8_t batch = obj_count - sent;
        if (batch > max_objs_per_packet) { 
            batch = max_objs_per_packet; 
        }

        iec104_package_t pkt = {0};
        const uint8_t apdu_len  = (uint8_t)((sizeof(m_sp_tb_1_t) * batch) + 10U);
        const size_t  total_len = (sizeof(apci_header_t) - 2) + sizeof(asdu_header_t)
                                  + (sizeof(m_sp_tb_1_t) * batch);

        pkt.frame.apci.start_char  = IEC104_START_BYTE;
        pkt.frame.apci.apdu_length = apdu_len;
        pkt.frame.apci.i_frame     = make_iframe_control(send_sn, receive_sn);
        pkt.frame.asdu_header      = make_asdu_header(M_SP_TB_1,
            (cot_t){.cause = cause, .pn_bit = 0, .test_bit = 0},
            config.originator_address, config.common_address, batch, 0);

        memcpy(&pkt.data[DATA_START_IDX], &objects[sent], sizeof(m_sp_tb_1_t) * batch);
        CSLOG("Sending fault SP_TB_1 (field=%d, type=%d): %d objs (sent %d/%d)\r\n",
              field, log_type, batch, sent + batch, obj_count);

        if (!iec104_send((uint8_t *)&pkt, total_len + 2))
        {
            break;
        }

        sent += batch;
    }

    if (NULL != resume_index)
    {
        *resume_index = sent;
    }

    return (sent >= obj_count);
}

/* ---------------------------------------------------------------
 * Public yayicilar - bir fider/faz icin dort alan sirayla
 * --------------------------------------------------------------- */
#define FAULT_EMIT_STEP_COUNT   4U

static bool emit_feeder_faults(uint8_t feeder_id, phase_id_t phase, fault_log_type_t log_type,
    cause_of_transmission_t cause, iec104_fault_emit_state_t *state)
{
    if (NULL == state)
    {
        return true;
    }

    while (state->step < FAULT_EMIT_STEP_COUNT)
    {
        bool step_done;

        switch (state->step)
        {
            case 0U:
                step_done = send_fault_me_tf_1(feeder_id, phase, log_type,
                    FAULT_ME_FIELD_ARIZA_AKIMI, cause, &state->obj_index);
                break;
            case 1U:
                step_done = send_fault_me_tf_1(feeder_id, phase, log_type,
                    FAULT_ME_FIELD_ARIZA_SURESI, cause, &state->obj_index);
                break;
            case 2U:
                step_done = send_fault_sp_tb_1(feeder_id, phase, log_type,
                    FAULT_SP_FIELD_YUK_AKIMI, cause, &state->obj_index);
                break;
            case 3U:
                step_done = send_fault_sp_tb_1(feeder_id, phase, log_type,
                    FAULT_SP_FIELD_ENERJI_VARYOK, cause, &state->obj_index);
                break;
            default:
                step_done = true;
                break;
        }

        if (!step_done)
        {
            return false;
        }

        state->step++;
        state->obj_index = 0U;
    }

    return true;
}

bool iec104_emit_feeder_temporary_faults(uint8_t feeder_id, phase_id_t phase,
    cause_of_transmission_t cause, iec104_fault_emit_state_t *state)
{
    return emit_feeder_faults(feeder_id, phase, FAULT_LOG_TYPE_TEMPORARY, cause, state);
}

bool iec104_emit_feeder_permanent_faults(uint8_t feeder_id, phase_id_t phase,
    cause_of_transmission_t cause, iec104_fault_emit_state_t *state)
{
    return emit_feeder_faults(feeder_id, phase, FAULT_LOG_TYPE_PERMANENT, cause, state);
}

/* ========================================================= */

static bool send_live_line(uint32_t line_index, periodic_kind_t kind,
                           cause_of_transmission_t cause)
{
    const iec104_line_config_t *line = iec104_get_line_config(line_index);
    if ((NULL == line) || !line->in_use)
    {
        return true;
    }
    if (k_counter >= config.k_max)
    {
        return false;
    }

    iec104_package_t packet = {0};
    const bool measured = (PERIODIC_CURRENT == kind);
    const size_t object_size = measured ? sizeof(m_me_tf_1_t) :
                                         sizeof(m_sp_tb_1_t);
    const size_t length = DATA_START_IDX + 3U * object_size;
    packet.frame.apci.start_char = IEC104_START_BYTE;
    packet.frame.apci.apdu_length = (uint8_t)(length - 2U);
    packet.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    packet.frame.asdu_header = make_asdu_header(
        measured ? M_ME_TF_1 : M_SP_TB_1,
        (cot_t){.cause = (uint8_t)cause & 0x3FU}, config.originator_address,
        config.common_address, 3U, 0U);
    if (COT_SPONTANEOUS != cause)
    {
        packet.frame.asdu_header.originator_address =
            interrogation.originator_address;
    }

    for (uint8_t phase = 0U; 3U > phase; phase++)
    {
        if (measured)
        {
            float value = 0.0F;
            m_me_tf_1_t object = {.ioa = line->anlik_akim[phase],
                .quality = {.invalid = 1U}, .timestamp = {.iv_bit = 1U}};
            if (NULL != iec_io.get_anlik_akim)
            {
                (void)iec_io.get_anlik_akim(line_index, phase, &value,
                    &object.quality, &object.timestamp);
            }
            object.value = value;
            (void)memcpy(&packet.data[DATA_START_IDX + phase * object_size],
                         &object, sizeof(object));
        }
        else
        {
            m_sp_tb_1_t object = {.siq = {.invalid = 1U},
                                  .timestamp = {.iv_bit = 1U}};
            switch (kind)
            {
                case PERIODIC_ENERGY:
                    object.ioa = line->enerji_varyok[phase];
                    if (NULL != iec_io.get_enerji_varyok)
                    {
                        (void)iec_io.get_enerji_varyok(line_index, phase,
                            &object.siq, &object.timestamp);
                    }
                    break;
                case PERIODIC_LOAD:
                    object.ioa = line->yuk_akimi_varyok[phase];
                    if (NULL != iec_io.get_yuk_akimi_varyok)
                    {
                        (void)iec_io.get_yuk_akimi_varyok(line_index, phase,
                            &object.siq, &object.timestamp);
                    }
                    break;
                case PERIODIC_RF:
                    object.ioa = line->rf_haberlesme_varyok[phase];
                    if (NULL != iec_io.get_rf_haberlesme_varyok)
                    {
                        (void)iec_io.get_rf_haberlesme_varyok(line_index,
                            phase, &object.siq, &object.timestamp);
                    }
                    break;
                case LIVE_TRIP_FAILED:
                    if (NULL == iec_io.get_trip_failed)
                    {
                        return true;
                    }
                    object.ioa = line->trip_failed[phase];
                    (void)iec_io.get_trip_failed(line_index, phase,
                        &object.siq, &object.timestamp);
                    break;
                default:
                    return false;
            }
            (void)memcpy(&packet.data[DATA_START_IDX + phase * object_size],
                         &object, sizeof(object));
        }
    }
    return send_live_snapshot(&packet, length);
}

static void iec104_send_periodic_update(void)
{
    if (PERIODIC_IDLE == periodic_next)
    {
        periodic_next = 0U;
    }
    while (PERIODIC_IDLE > periodic_next)
    {
        const uint32_t line_index = periodic_next % MAX_POWER_LINE_COUNT;
        const periodic_kind_t kind =
            (periodic_kind_t)(periodic_next / MAX_POWER_LINE_COUNT);
        if (!send_live_line(line_index, kind, COT_SPONTANEOUS))
        {
            return;
        }
        periodic_next++;
    }
    periodical_send_interval = 0U;
}

static void poll_event_record(void)
{
    if ((NULL != event_ack.on_ack) && (0U != event_ack.pending_len))
    {
        const i_format_control_t control =
            make_iframe_control(send_sn, receive_sn);
        (void)memcpy(&event_ack.pending_frame[2], &control, sizeof(control));
        if (iec104_send(event_ack.pending_frame, event_ack.pending_len))
        {
            event_ack.end_sn = send_sn;
            event_ack.pending_len = 0U;
        }
    }
}

bool iec104_send_din_states(cause_of_transmission_t cause)
{
    if ((cause == COT_SPONTANEOUS) && (initialization_pending || (command_reply.length != 0U) ||
        (interrogation.stage != INTERROGATION_IDLE)))
    {
        return false;
    }
    if ((iec_io.get_din_states == NULL) || configured_ioa_overlaps(relay_or_din_ioa_in_range, true))
    {
        return true;
    }
    iec104_package_t packet = {0};
    const size_t length = DATA_START_IDX + IEC104_DIN_COUNT * sizeof(m_sp_na_1_t);
    const uint8_t states = iec_io.get_din_states();
    packet.frame.apci.start_char = IEC104_START_BYTE;
    packet.frame.apci.apdu_length = (uint8_t)(length - 2U);
    packet.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    packet.frame.asdu_header = make_asdu_header(M_SP_NA_1, (cot_t){.cause = (uint8_t)cause & 0x3FU},
                                               config.originator_address, config.common_address, IEC104_DIN_COUNT, 0U);
    for (uint8_t channel = 0U; channel < IEC104_DIN_COUNT; channel++)
    {
        const m_sp_na_1_t point = {.ioa = iec104_make_ioa_3byte(local_io.din[channel]),
                                   .siq = {.spi = (states & (1U << channel)) != 0U}};
        (void)memcpy(&packet.data[DATA_START_IDX + channel * sizeof(point)], &point, sizeof(point));
    }
    return iec104_send(packet.data, length);
}

static bool send_battery_warning(cause_of_transmission_t cause)
{
    if (NULL == iec_io.get_battery_warning)
    {
        return true;
    }
    const ioa_3byte_t ioa = iec104_config_get_ioa_aku_uyarisi();
    if (0U == iec104_ioa_3byte_to_uint32(ioa))
    {
        return true;
    }
    m_sp_na_1_t object = {.ioa = ioa, .siq = {.invalid = 1U}};
    (void)iec_io.get_battery_warning(&object.siq);
    uint8_t siq_byte;
    (void)memcpy(&siq_byte, &object.siq, sizeof(siq_byte));
    if ((COT_SPONTANEOUS == cause) && battery_sent &&
        (siq_byte == battery_previous))
    {
        return true;
    }
    iec104_package_t packet = {0};
    packet.frame.apci.start_char = IEC104_START_BYTE;
    packet.frame.apci.apdu_length = 14U;
    packet.frame.apci.i_frame = make_iframe_control(send_sn, receive_sn);
    packet.frame.asdu_header = make_asdu_header(M_SP_NA_1,
        (cot_t){.cause = (uint8_t)cause & 0x3FU}, config.originator_address,
        config.common_address, 1U, 0U);
    (void)memcpy(&packet.data[DATA_START_IDX], &object, sizeof(object));
    if (!iec104_send(packet.data, 16U))
    {
        return false;
    }
    battery_previous = siq_byte;
    battery_sent = true;
    return true;
}

static void poll_interrogation(void)
{
    if ((INTERROGATION_IDLE == interrogation.stage) ||
        (interrogation.qoi >= QOI_GROUP_3))
    {
        return;
    }
    const iec104_qoi_t qoi = (iec104_qoi_t)interrogation.qoi;
    const uint8_t originator = interrogation.originator_address;
    if (INTERROGATION_CONFIRM == interrogation.stage)
    {
        if (!send_interrogation_response(qoi, COT_ACTIVATION_CON, 0U,
                                          originator))
        {
            return;
        }
        interrogation.stage = INTERROGATION_DATA;
    }
    const uint8_t limit = (QOI_GROUP_1 == qoi) ? MAX_POWER_LINE_COUNT :
        MAX_POWER_LINE_COUNT * (PERIODIC_KIND_COUNT + 1U);
    const cause_of_transmission_t cause = (cause_of_transmission_t)qoi;
    while ((INTERROGATION_DATA == interrogation.stage) &&
           (interrogation.next < limit))
    {
        const uint32_t line_index =
            interrogation.next % MAX_POWER_LINE_COUNT;
        const periodic_kind_t kind = (periodic_kind_t)
            (interrogation.next / MAX_POWER_LINE_COUNT);
        if (!send_live_line(line_index, kind, cause))
        {
            return;
        }
        interrogation.next++;
    }
    if ((INTERROGATION_DATA == interrogation.stage) &&
        (QOI_GROUP_1 != qoi) && (interrogation.next == limit))
    {
        if (!send_battery_warning(cause))
        {
            return;
        }
        interrogation.next++;
    }
    if ((INTERROGATION_DATA == interrogation.stage) &&
        (QOI_STATION == qoi) && !iec104_send_din_states(cause))
    {
        return;
    }
    interrogation.stage = INTERROGATION_TERMINATE;
    if (send_interrogation_response(qoi, COT_ACTIVATION_TERM, 0U,
                                    originator))
    {
        interrogation.stage = INTERROGATION_IDLE;
    }
}

/*** end of file ***/
