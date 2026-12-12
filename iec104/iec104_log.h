/*
 * iec104_log.h
 *
 *  Created on: Dec 12, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kutuphanenin log cikisi. Kutuphane yalniz buradaki uc makroyu kullanir; baska log bagimliligi yoktur.
 */

#ifndef IEC104_LOG_H
#define IEC104_LOG_H

/*
 * Varsayilan: loglar kapalidir. Makrolar derlemede tamamen kalkar; argumanlari hesaplanmaz, kod uretilmez.
 *
 * Log almak icin uygulama include yoluna "iec104_log_config.h" adinda bir baslik koyar ve icinde printf bicimli
 * IEC104_LOG(...) makrosunu tanimlar. Tek makro yeterlidir; uyari ve hata duzeyleri ayrilmak istenirse
 * IEC104_LOG_WARN(...) ve IEC104_LOG_ERR(...) de tanimlanir. Ornek:
 *
 *     #include <stdio.h>
 *     #define IEC104_LOG(...)    (void)printf(__VA_ARGS__)
 *
 * Baslik __has_include ile aranir. Bu operatoru tanimayan derleyicide baslik, IEC104_LOG_CONFIG derleme
 * tanimi verildiginde eklenir.
 */
#if defined(__has_include)
#   if __has_include("iec104_log_config.h")
#       include "iec104_log_config.h"
#   endif
#elif defined(IEC104_LOG_CONFIG)
#   include "iec104_log_config.h"
#else
/* Log baglama basligi yok: loglar kapali. */
#endif

#ifndef IEC104_LOG
#   define IEC104_LOG(...)    ((void)0)
#endif

#ifndef IEC104_LOG_WARN
#   define IEC104_LOG_WARN(...)    IEC104_LOG(__VA_ARGS__)
#endif

#ifndef IEC104_LOG_ERR
#   define IEC104_LOG_ERR(...)    IEC104_LOG(__VA_ARGS__)
#endif

#endif /* IEC104_LOG_H */

/*** end of file ***/
