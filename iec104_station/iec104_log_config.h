/*
 * iec104_log_config.h
 *
 *  Created on: Dec 12, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC 104 kutuphanesinin loglarini modemin konsol log modulune (IEC104 modulu) baglar. iec104_log.h bu basligi
 * include yolunda bulunca ekler.
 */

#ifndef IEC104_LOG_CONFIG_H
#define IEC104_LOG_CONFIG_H

/* Modul secimi console_logger_config.h eklenmeden once yapilmalidir. */
#define CSLOG_MODULE LOG_MOD_IEC104

#include "console_logger_config.h"

#define IEC104_LOG(...)         CSLOG(__VA_ARGS__)
#define IEC104_LOG_WARN(...)    CSLOG_WARN(__VA_ARGS__)
#define IEC104_LOG_ERR(...)     CSLOG_ERR(__VA_ARGS__)

#endif /* IEC104_LOG_CONFIG_H */

/*** end of file ***/
