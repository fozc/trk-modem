/*
 * console_port.h
 *
 *  Created on: Dec 18, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Konsolun hangi seri porttan calisacagini secen derleme anahtari.
 */

#ifndef BSP_CONSOLE_PORT_H_
#define BSP_CONSOLE_PORT_H_

#include "rf_hil_transport.h"

/* Test tezgahi derlemesi: 1 ise shell giris ve cikisi LPUART1 yerine
 * Modbus RS-485 hattina (UART4) tasinir ve Modbus slave baslatilmaz.
 * LPUART1'e bagli USB-UART karti ters besledigi icin guc kesintisi
 * testlerinde konsola bu yoldan erisilir. Uretim derlemesinde 0 kalir. */
#ifndef CONSOLE_OVER_MODBUS_PORT
#define CONSOLE_OVER_MODBUS_PORT 0
#endif

#if CONSOLE_OVER_MODBUS_PORT && RF_SCP_OVER_MODBUS_PORT
#error "CONSOLE_OVER_MODBUS_PORT ve RF_SCP_OVER_MODBUS_PORT ayni anda UART4'u kullanamaz"
#endif

#endif /* BSP_CONSOLE_PORT_H_ */

/*** end of file ***/
