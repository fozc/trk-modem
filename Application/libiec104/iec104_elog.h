/**
 * @file  iec104_elog.h
 * @brief IEC-104 diagnostic event log (connection-level events only).
 * Author: Fatih Ozcan
 *         fatihozcan@gmail.com
 *
 * Mirrors the elog architecture (same envelope, same append-only ring
 * storage engine) but records ONLY IEC-104 related events into its own
 * flash area, so protocol diagnostics stay separate from system-level
 * records. Storage is fixed: W25QXX SPI flash, area defined in
 * spi_flash_organization.h (IEC104_LOG_* macros).
 *
 * Payload contracts and log levels are defined HERE and nowhere else;
 * callers report plain event parameters through the iec104_elog_* functions.
 */
#ifndef LIBIEC104_IEC104_ELOG_H_
#define LIBIEC104_IEC104_ELOG_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ======================================================================
 *  Entry envelope (same layout as elog)
 * ====================================================================== */

typedef enum
{
    IEC104_ELOG_LEVEL_INFO = 0,
    IEC104_ELOG_LEVEL_WARN = 1,
} iec104_elog_level_t;

/** Event codes. */
typedef enum
{
    IEC104_ELOG_CONN = 1,   /* info: up=1(1) reason=1(1) peer_ip(4 BE) */
    IEC104_ELOG_DISC = 2,   /* info: up=0(1) disc reason(1) reserved(2)   */
} iec104_elog_code_t;

typedef struct
{
    uint32_t timestamp;
    uint16_t entry_id;
    uint8_t level;
    uint8_t code;
    uint8_t info[16];
}__attribute__((packed)) iec104_elog_entry_t;

/* ======================================================================
 *  API
 * ====================================================================== */

/** Initialize the ring storage. Call once at boot. */
void iec104_elog_init(void);

/**
 * @brief Record an established IEC-104 connection.
 *
 * info: up=1(1) reason=1 client connected(1) peer_ip(4, big-endian)
 *
 * Repeated connections are suppressed for 5 s to limit ring churn.
 *
 * @param peer_ip  Remote SCADA IP (network byte order as read from GSM).
 */
void iec104_elog_connected(uint32_t peer_ip);

/** Disconnect reason stored in iec104_elog_disconnected() records.
 *  Value 0 matches the historical "closed by remote" records. */
typedef enum
{
    IEC104_ELOG_DISC_CLOSED_BY_REMOTE = 0, /**< Remote end closed the link     */
    IEC104_ELOG_DISC_NO_CARRIER,           /**< Modem URC: connection dropped  */
    IEC104_ELOG_DISC_CONN_TIMEOUT,         /**< First-data / idle / AT timeout */
    IEC104_ELOG_DISC_LOCAL_CLOSE,          /**< Local close (protocol/modem)   */
    IEC104_ELOG_DISC_SOCKET_CLOSED,        /**< Socket state dropped to 0      */
    IEC104_ELOG_DISC_UNKNOWN,              /**< No reason recorded             */
    /* Append only: historical records retain their numeric meaning. */
    IEC104_ELOG_DISC_ACK_TIMEOUT,
    IEC104_ELOG_DISC_TESTFR_TIMEOUT,
    IEC104_ELOG_DISC_REPLY_TIMEOUT,
    IEC104_ELOG_DISC_INIT_TIMEOUT,
    IEC104_ELOG_DISC_INVALID_ACK,
    IEC104_ELOG_DISC_SEQUENCE_ERROR,
    IEC104_ELOG_DISC_INVALID_FRAME,
    IEC104_ELOG_DISC_RX_OVERFLOW,
    IEC104_ELOG_DISC_NOT_STARTED,
    IEC104_ELOG_DISC_REPLY_OVERLOAD
} iec104_elog_disc_reason_t;

/**
 * @brief Record a lost IEC-104 connection.
 *
 * info: up=0(1) disc reason(1) reserved(2)
 *
 * Identical disconnect reasons are suppressed for 5 s. A different
 * reason is recorded immediately; suppressed repeats do not extend the window.
 */
void iec104_elog_disconnected(iec104_elog_disc_reason_t reason);

/** Copy up to count entries (newest first), skipping skip_newest newest.
 *  Returns 0 on success; *out_count reports entries copied. */
int iec104_elog_read_recent(uint32_t skip_newest, uint32_t count,
                            iec104_elog_entry_t *entries, uint32_t *out_count);

/** Erase all entries and re-init the ring. Returns true only when every
 *  sector erase succeeded and the re-scan re-initialized the ring; any
 *  failure is reported on the active terminal (SHELL_LOG). */
bool iec104_elog_clear(void);

/* ---- capacity semantics (same contract as elog.h) ---------------------
 * next_seq     - sequence the NEXT record will carry (wraps at 65535;
 *                equals the total written only before the first wrap)
 * stored_count - records currently readable (exact; O(ring) scan)
 * capacity     - max preservable records (full ring holds every sector)
 * ---------------------------------------------------------------------- */
/* Basarida true; seq alinamazsa false doner ve *seq kullanilmamalidir. */
bool iec104_elog_get_next_seq(uint16_t *seq);
uint32_t iec104_elog_get_stored_count(void);
uint16_t iec104_elog_get_capacity(void);

/** Decode an entry's info payload into readable text (static buffer). */
const char *iec104_elog_info_to_text(const iec104_elog_entry_t *entry);

/** Format a timestamp as "YYYY-MM-DD HH:MM:SS" (static buffer). */
const char *iec104_elog_ts_to_text(uint32_t unix_ts);

/** Register the "iec104elog" shell command (dump/clear/info). */
void iec104_elog_shell_init(void);

#ifdef __cplusplus
}
#endif

#endif /* LIBIEC104_IEC104_ELOG_H_ */
