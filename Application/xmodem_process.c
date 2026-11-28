/*
 * xmodem_process.c
 *
 *  Created on: Apr 28, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */
#include "xmodem_process.h"
#include "xmodem.h"
#include "bsp.h"
#include "boot.h"
#include "spi_flash_organization.h"
#include "w25qxx.h"
#include "app_ipc.h"
#include "shell.h"
#include "console_logger.h"
#include "elog.h"
#include "periodic_reset.h"
#include "contiki.h"
#include "contiki_process.h"
#include <string.h>

#define XMODEM_CAN_BYTE           0x18U
#define XMODEM_INACTIVITY_TIMEOUT_MS  (10U * 60U * 1000U) /* 10 minutes */
#define XMODEM_START_TIMEOUT_MS       (1U * 60U * 1000U)  /* 1 minute */

#define FIRMWARE_FLASH_AREA_SIZE  SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_FIRMWARE_A)

static const char * get_download_area_name(uint32_t addr)
{
	if (addr == SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_FIRMWARE_A))
	{
		return "Firmware_A";
	}
	else if (addr == SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_FIRMWARE_B))
	{
		return "Firmware_B";
	}
	else
	{
		return "Unknown";
	}
}

static uint8_t  s_rx_buff[4096];
static uint16_t s_rx_buff_index = 0U;
static uint32_t s_write_addr = 0U;
static bool     s_transfer_overflow = false;
static bool     s_write_failed = false;

/* Sector erase can take hundreds of ms and blocks every other process,
 * so the watchdog has to be fed around it. */
static bool flash_write_chunk(uint32_t addr, const void *data, uint32_t len)
{
	bsp_kick_wdt();

	int res = w25qxx_erase_sector(addr);
	if(res != W25QXX_RES_OK)
	{
		CSLOG_ERR("XMODEM: sector erase failed at 0x%06X (%d)\r\n", (unsigned)addr, res);
		return false;
	}

	bsp_kick_wdt();

	res = w25qxx_write_sector(addr, data, len);
	if(res != W25QXX_RES_OK)
	{
		CSLOG_ERR("XMODEM: sector write failed at 0x%06X (%d)\r\n", (unsigned)addr, res);
		return false;
	}

	return true;
}

static volatile bool s_xmodem_active = false;
static volatile bool s_transfer_started = false;
static volatile uint32_t s_last_activity_tick = 0U;
static bool s_download_complete = false;
static bool s_download_success = false;
/** Total payload bytes of the completed download (0 while inactive). */
static uint32_t s_total_bytes_received = 0U;
static bool s_cslog_was_enabled = false;

/*
 * Xmodem event handler
 *
 * XMODEM_EVT_FILE_DOWNLOAD_STARTED and XMODEM_EVT_FILE_DOWNLOAD_CANCELED events
 * are called in UART ISR context, do not do heavy tasks here!
 */
static void xmodem_event_handler(uint8_t evt, const void *data, uint32_t size)
{

	/* Any event counts as activity */
	s_last_activity_tick = bsp_get_tick();

	switch(evt)
	{
	case XMODEM_EVT_FILE_DOWNLOAD_STARTED:
		/* ISR context -- keep minimal */
		s_transfer_started = true;
		s_total_bytes_received = 0U;
		s_write_addr = 0U;
		s_transfer_overflow = false;
		break;

	case XMODEM_EVT_FILE_DOWNLOAD_CANCELED:
		/* ISR context -- keep minimal */
		s_total_bytes_received = 0U;
		s_write_addr = 0U;
		s_rx_buff_index = 0U;
		s_transfer_overflow = false;
		break;

	case XMODEM_EVT_FILE_DOWNLOAD_COMPLETE:
		CSLOG("Download Complete: Size: %lu\r\n", s_total_bytes_received);

		if (s_transfer_overflow)
		{
			CSLOG("ERROR: Transfer was aborted due to size overflow.\r\n");
			s_rx_buff_index = 0U;
			s_download_success = false;
			s_download_complete = true;
			break;
		}

		/* Hic veri gelmeden EOT = bos "basarili" indirme + reboot
		 * dongusune dusmemek icin reddet (O9.5). */
		if (s_total_bytes_received == 0U)
		{
			CSLOG_ERR("ERROR: EOT without any data - not a valid download.\r\n");
			s_rx_buff_index = 0U;
			s_download_success = false;
			s_download_complete = true;
			break;
		}

		if(s_rx_buff_index > 0U)
		{
			if(s_total_bytes_received < FIRMWARE_FLASH_AREA_SIZE)
			{
				if(!flash_write_chunk(s_write_addr, s_rx_buff, s_rx_buff_index))
				{
					s_write_failed = true;
				}
				s_write_addr += 4096U;
			}
			s_rx_buff_index = 0U;
		}

		s_download_success = !s_write_failed;
		s_download_complete = true;

		break;

	case XMODEM_EVT_FILE_CHUNK_RECEIVED:
		if(s_total_bytes_received == 0U)
		{
			s_write_addr = boot_get_download_address();
			s_rx_buff_index = 0U;
			s_transfer_overflow = false;
			s_write_failed = false;
		}

		/* Abort if firmware exceeds max size. */
		if (s_transfer_overflow)
		{
			break;  /* Silently drop -- CAN already sent. */
		}

		if ((s_total_bytes_received + size) > FIRMWARE_FLASH_AREA_SIZE)
		{
			CSLOG("ERROR: Transfer exceeds max firmware size (%u bytes). "
			      "Aborting.\r\n", (unsigned)FIRMWARE_FLASH_AREA_SIZE);
			s_transfer_overflow = true;
			for (uint32_t can = 0U; can < 4U; can++)
			{
				bsp_putchr((int)XMODEM_CAN_BYTE);
			}
			break;
		}

		if(size + s_rx_buff_index <= sizeof(s_rx_buff))
		{
			memcpy(&s_rx_buff[s_rx_buff_index], data, size);
			s_rx_buff_index += (uint16_t)size;

			if(s_rx_buff_index >= sizeof(s_rx_buff))
			{
				if(s_total_bytes_received < FIRMWARE_FLASH_AREA_SIZE)
				{
					if(!flash_write_chunk(s_write_addr, s_rx_buff, s_rx_buff_index))
					{
						s_write_failed = true;
					}
					s_write_addr += 4096U;
				}
				s_rx_buff_index = 0U;
			}
		}
		else
		{
			CSLOG("Xmodem buffer overflow ! Size: %lu  Buff Index: %u\r\n", size, s_rx_buff_index);
		}

		s_total_bytes_received += size;
		CSLOG("Xmodem Chunk Received: Size: [%lu] Total: [%lu] Addr: [0x%08lX]\r\n",
		      size, s_total_bytes_received, s_write_addr + s_total_bytes_received);
		break;

	default:
		break;
	}
}



/*
 * Xmodem poll process
 *
 * Active only while an XMODEM transfer session is running. Polls the xmodem
 * state machine every 10 ms. Started by xmodem_start_mode() and stopped by
 * xmodem_stop_mode() (on manual stop, cancel or timeout). As a safety net it
 * also self-terminates if the active flag is cleared by any other path.
 */
PROCESS(xmodem_poll_process, "xmodem-poll");
PROCESS_THREAD(xmodem_poll_process, ev, data)
{
	(void)ev;
	(void)data;

	static struct etimer poll_timer;

	PROCESS_BEGIN();

	etimer_set(&poll_timer, CLOCK_SECOND / 100U); /* 10 ms poll period */

	while (s_xmodem_active)
	{
		PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&poll_timer));
		etimer_reset(&poll_timer);

		xmodem_timer_process();
		xmodem_poll();
	}

	PROCESS_END();
}

bool xmodem_is_mode_active(void)
{
	return s_xmodem_active;
}

void xmodem_on_uart_rx(uint8_t data)
{
	s_last_activity_tick = bsp_get_tick();
	xmodem_rx_isr(data);
}

static void xmodem_stop_mode(void)
{
	s_xmodem_active = false;
	s_transfer_started = false;

	process_exit(&xmodem_poll_process);

	/* Restore cslog to previous state */
	if (s_cslog_was_enabled)
	{
		console_logger_set_enabled(true, false);
	}

	CSLOG("XMODEM mode deactivated.\r\n");
}

static void xmodem_start_mode(void)
{
	periodic_reset_defer_for_update();
	CSLOG("XMODEM mode activated. Waiting for file transfer...\r\n");
	uint32_t dl_addr = boot_get_download_address();
	CSLOG("Target area: %s (0x%06X)\r\n", get_download_area_name(dl_addr), (unsigned)dl_addr);
	CSLOG("Start timeout: 1 min, inactivity timeout: 10 min.\r\n");

	elog_log_fw_update(ELOG_FW_SRC_XMODEM, ELOG_FW_RESULT_START, 0U);

	/* Save and disable cslog */
	s_cslog_was_enabled = console_logger_is_enabled();
	console_logger_set_enabled(false, false);

	s_xmodem_active = true;
	s_transfer_started = false;
	s_download_complete = false;
	s_download_success = false;
	s_write_failed = false;
	s_last_activity_tick = bsp_get_tick();

	/* Start the 10 ms poll process for this transfer session */
	if (!process_is_running(&xmodem_poll_process))
	{
		process_start(&xmodem_poll_process, NULL);
	}
}

PROCESS(xmodem_watchdog_process, "xmodem-wd");
PROCESS_THREAD(xmodem_watchdog_process, ev, data)
{
    (void)data;
    (void)ev;

	static struct etimer timer;

	PROCESS_BEGIN();

	etimer_set(&timer, CLOCK_SECOND);

	while (1)
	{
		PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
		etimer_reset(&timer);

		if (!s_xmodem_active)
		{
			continue;
		}

		/* Check for completed download */
		if (s_download_complete)
		{
			if (s_download_success)
			{
				/* BL-21: bind the update request to the image identity
				 * actually stored in the download section.  If the header
				 * cannot be read the transfer was garbage -- do not ask
				 * the bootloader to install it.
				 * Contiki protothread: must be static -- the 2 s flush
				 * wait below yields and clobbers plain stack locals. */
				static uint32_t fw_crc = 0U;
				static uint32_t fw_size = 0U;

				if (app_ipc_read_download_image_id(&fw_crc, &fw_size) != 0)
				{
					elog_log_fw_update(ELOG_FW_SRC_XMODEM, ELOG_FW_RESULT_FAIL, 0U);
					/* Log AFTER stop_mode: the console is disabled during
					 * xmodem mode, so logging before it swallows the line. */
					xmodem_stop_mode();
					CSLOG_ERR("Downloaded image header invalid - not requesting update.\r\n");
					continue;
				}

				CSLOG("Firmware download successful (crc=0x%08lX, size=%lu). Requesting update & reset...\r\n",
				      (unsigned long)fw_crc, (unsigned long)fw_size);
				elog_log_fw_update(ELOG_FW_SRC_XMODEM, ELOG_FW_RESULT_OK,
					   s_total_bytes_received);
				/* Small delay for log to flush */
				etimer_set(&timer, CLOCK_SECOND * 2);
				PROCESS_WAIT_EVENT_UNTIL(etimer_expired(&timer));
				elog_log_fw_update(ELOG_FW_SRC_XMODEM, ELOG_FW_RESULT_START, 0U);
				const int result = app_ipc_request_update(fw_crc, fw_size, true);
				if (result != APP_IPC_OK)
				{
					elog_log_fw_update(ELOG_FW_SRC_XMODEM, ELOG_FW_RESULT_FAIL, 0U);
					xmodem_stop_mode();
					CSLOG_ERR("XMODEM: Guncelleme istegi IPC sektorune kaydedilemedi (%d).\r\n", result);
				}
			}
			else
			{
				CSLOG_ERR("Firmware download failed.\r\n");
				elog_log_fw_update(ELOG_FW_SRC_XMODEM, ELOG_FW_RESULT_FAIL, 0U);
				xmodem_stop_mode();
			}
			continue;
		}

		/* Check inactivity timeout */
		if (!s_transfer_started)
		{
			/* Transfer hasn't started yet — use 1 minute start timeout */
			if ((bsp_get_tick() - s_last_activity_tick) >= XMODEM_START_TIMEOUT_MS)
			{
				CSLOG_ERR("XMODEM start timeout (1 min). No transfer initiated. Aborting.\r\n");
				xmodem_stop_mode();
			}
		}
		else
		{
			/* Transfer in progress — use 10 minute inactivity timeout */
			if ((bsp_get_tick() - s_last_activity_tick) >= XMODEM_INACTIVITY_TIMEOUT_MS)
			{
				CSLOG_ERR("XMODEM inactivity timeout (10 min). Aborting.\r\n");
				xmodem_stop_mode();
			}
		}
	}

	PROCESS_END();
}

bool xmodem_is_active(void)
{
	return s_xmodem_active;
}
static int xmodem_shell_handler(int argc, char *argv[])
{
	if (argc < 2)
	{
		SHELL_LOG("XMODEM mode: %s\r\n", s_xmodem_active ? "ACTIVE" : "inactive");
		return 0;
	}

	if (strcmp(argv[1], "start") == 0)
	{
		if (shell_get_session_level() < SHELL_LVL_SUPER_USER)
		{
			SHELL_CLOG(XCOLOR_RED, "Permission denied. Requires superuser.\r\n");
			return -1;
		}

		if (s_xmodem_active)
		{
			SHELL_LOG("XMODEM mode already active.\r\n");
			return 0;
		}

		xmodem_start_mode();
		return 0;
	}

	if (strcmp(argv[1], "stop") == 0)
	{
		if (shell_get_session_level() < SHELL_LVL_SUPER_USER)
		{
			SHELL_CLOG(XCOLOR_RED, "Permission denied. Requires superuser.\r\n");
			return -1;
		}

		if (!s_xmodem_active)
		{
			SHELL_LOG("XMODEM mode is not active.\r\n");
			return 0;
		}

		xmodem_stop_mode();
		return 0;
	}

	if (strcmp(argv[1], "status") == 0)
	{
		uint32_t dl_addr = boot_get_download_address();
		SHELL_LOG("XMODEM mode: %s\r\n", s_xmodem_active ? "ACTIVE" : "inactive");
		SHELL_LOG("Target area: %s (0x%06X)\r\n", get_download_area_name(dl_addr), (unsigned)dl_addr);
		return 0;
	}

	SHELL_LOG("Unknown argument: %s\r\n", argv[1]);
	return -1;
}

void xmodem_app_init(void)
{
	xmodem_init((xmodem_config_t){
		.event_callback = xmodem_event_handler,
		.write_byte = bsp_putchr
	});

	process_start(&xmodem_watchdog_process, NULL);

	shell_register_command(&(shell_cmd_t){
		.cmd   = "xmodem",
		.desc  = "XMODEM file transfer\r\n"
		         "\txmodem         - show status\r\n"
		         "\txmodem status  - show status\r\n"
		         "\txmodem start   - enter xmodem mode (superuser)\r\n"
		         "\txmodem stop    - exit xmodem mode (superuser)",
		.level = SHELL_LVL_USER,
		.func  = xmodem_shell_handler
	});
}

/*** end of file ***/
