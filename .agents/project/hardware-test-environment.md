# Donanım test ortamı

**Amaç:** `hardware-test` skill'inin kullanacağı doğrulanmış cihaz ve
test ortamı bilgilerini toplamaktır.

**Kullanım yeri:** Bu projede hedef derleme, yükleme,
debug ve cihaz üzerindeki doğrulama işlemlerinde kullanılmalıdır.
Ayrıntılı adımlar, ölçütler ve sık hatalar
[doc/HW_TEST_VE_DEBUG_REHBERI.md](../../doc/HW_TEST_VE_DEBUG_REHBERI.md)
içindedir. Bu dosya yalnız özet değerleri tutar; çelişki olursa rehber
esas alınmalı ve bu dosya güncellenmelidir. Hazır Python cihaz testleri
için [test/system/README.md](../../test/system/README.md) okunmalıdır.

**Kaynak:** Eski proje `hardware-test` skill'i (2026-09-19
kabul oturumu) ve rehber v1.3 (20.10.2026 port doğrulaması).

**Kurallar:**

- `TODO` alanları tahminle veya port/ayar denenerek doldurulmamalıdır.
  İşlem için gerekli eksik bilgiler kullanıcıdan istenmelidir.
- Yükleme, reset, Flash yazma ve ayar değiştirme için kullanıcı yetkisi
  bulunmalıdır. Bu dosyanın doldurulması işlem yetkisi sayılmamalıdır.
- Dummy üreticiler, kapalı BMS reader ve kapsam dışı vendor/Contiki
  kararları test hazırlığı sırasında kendiliğinden değiştirilmemelidir
  (`project-overview.md` "Project decisions").

## Console

| Alan | Değer |
|------|-------|
| Konsol arayüzü ve portu | RTU konsolu **COM18** (20.10.2026 doğrulandı). Eski skill'deki COM16 değeri geçersizdir; çalıştırmadan önce `help`/kimlik çıktısıyla port doğrulanmalıdır. |
| Seri haberleşme ayarları | 230400 8N1 |
| MCU çevrebirimi ve bağlantı bilgisi | LPUART1 (PC0/PC1) |
| Konsol dışında kullanılan portlar | ST-Link VCP COM17 (konsol değildir, yalnız tanıma); AY konsolları COM15 ve COM16, 230400 baud (AY/EUI/faz eşleşmesi her koşuda doğrulanmalıdır); RS485 adaptörü COM10. COM9/COM14 tarihsel AY portlarıdır. |

## Debug probe and programmer

- Probe modeli ve bağlantısı: ST-Link, SWD.
- Programmer aracı, sürümü ve çalıştırılabilir dosya yolu:
  STM32CubeProgrammer 2.23.0, `C:\ST\STM32CubeProgrammer\bin\STM32_Programmer_CLI.exe`.
- Bağlantı ve reset seçenekleri: daima `-c port=SWD mode=UR reset=SWRST`.
  Bu sürümde `UnderReset` yazımı uyarı verip Normal moda düşer; `UR`
  kullanılmalıdır. Yazılım reseti: `... mode=UR reset=SWRST -rst`.
- Watchdog ve debug sırasında geçerli kısıtlar: kartta harici watchdog
  (EWDT) vardır; çekirdek durdurulunca beslenmez ve hedefi resetler.
  `mode=HotPlug` ile yazma "failed to erase memory" hatası verir.

## Toolchain

- Derleyici yolu ve sürümü: GNU Tools for STM32 14.3.rel1,
  `C:\ST\STM32CubeIDE_2.1.1\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3.rel1.win32_1.0.100.202602081740\tools\bin`.
- Gerekli ortam değişkenleri ve kurulum komutu: derlemeden önce Git Bash'te
  `export PATH="/c/ST/STM32CubeIDE_2.1.1/STM32CubeIDE/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3.rel1.win32_1.0.100.202602081740/tools/bin:$PATH"`.
  Python için `pyserial` kurulu olmalıdır.

## Build

- Çalışma dizini ve derleme komutu: depo kökünde `make -C Release -j8 all`.
- Cihaza uygun yapılandırma ve çıktı imajı: Release
  (`STM32U375VETX_BOOT.ld`, uygulama `0x08014000`). Post-build imzalı paket
  üretir: `Release/troika-smart-breaker-modem_v1.0.0_<zaman>_<commit>.efw`
  (`tools/bin2efw.py`, ECDSA imza + AES; anahtarlar `keys/`).
- Korunması gereken bootloader, yapılandırma ve veri bölgeleri:
  `0x08000000` adresindeki 80 KB BSL bölgesi. Debug yapılandırması
  `0x08000000` kullanır; bootloader kurulu cihaza Debug imajı yazılmamalıdır.
- Option byte ve okuma/yazma koruması ayarları: TODO.

## Firmware update

- Desteklenen ve onaylanmış güncelleme yöntemi: konsoldan XMODEM ile BSL
  yolu (rehber A.5). Web arayüzündeki fwupdate sayfası da aynı yolu kullanır.
- İmaj biçimi ve varsa imza/bütünlük doğrulaması: imzalı `.efw`; BSL ECDSA
  ve CRC doğrular (`doc/EFW_DOSYA_FORMATI.md`).
- Güncelleme adımları, araçları ve komutları: konsolda `su admin`
  (gerekirse parola) → `whoami` çıktısında `root` → `xmodem start` → 'C'
  daveti görülünce portu bırakıp
  `python tools/hwtest/xmodem_send.py COM18 230400 Release/<paket>.efw <log>`.
  Uygulama paketi SPI download bölümüne yazar, reset atar; BSL doğrulayıp
  A/B hedef bölüme kurar.
- Varsa aktarım zaman aşımları ve kurtarma yöntemi: başlama 1 dk,
  hareketsizlik 10 dk. 'C' gelmezse `xmodem start` yeniden verilip hemen
  gönderilmelidir. Hatalı kurulumda eski A/B imajı geri alınır.
- Doğrudan programmer yazma işleminin izinleri ve sınırları: firmware
  değişikliği asla doğrudan ST-Link yazmasıyla yapılmamalıdır. BSL, CRC'si
  superblock ile uyuşmayan imajı SPI'daki onaylı yedekten sessizce geri
  yükler. Doğrudan yazma yalnız birebir aynı binary'yi geri koymak için
  kullanılabilir (rehber A.4).

## Console tests

- Desteklenen komutlar ve beklenen çıktılar: `help`, `su admin` / `whoami`
  / `exit`, `ps` (`shell_task` görünmeli), `exec <ad>` / `kill <ad>`,
  `term test`, `bootlog status|dump [n]|dump raw [n]`, `elog dump [n]`,
  `pwrboard show`, `gsm status` (rehber A.6).
- Varsa kimlik doğrulama gereksinimi: yönetici işlemleri için `su admin`.
  Parola kullanıcıdan alınmalıdır; ajan parola girmemelidir.
- Seri kayıt aracı, komutu ve kayıt yolu:
  `printf 'help\n' | python tools/hwtest/serial_io.py capture COM18 230400 <saniye> <log>`.
  Kayıtlar `.temp_files/` altına yazılmalıdır. Arka plan satırlarını
  ayıklamak için `grep -avE "AT TX|AT RX|\[Stack\]|SI\["` kullanılabilir.
  `tools/hwtest/` altındaki betiklerin yerine yenisi yazılmamalıdır.

## Boot log capture

- Kayıt başlatma ve hazır olma kontrolü: seri kayıt arka planda başlatılır.
- Yetkili reset yöntemi ve varsa zamanlama koşulları: kayıt başladıktan
  1 sn sonra programmer yazılım reseti (`mode=UR reset=SWRST -rst`).

## Verification markers

- Başarılı açılış ve firmware sürümü göstergeleri: açılışta
  `SPI flash: AT25SF321B 4 MB (JEDEC 0x1F-0x87-0x01)` satırı görülmeli,
  "Jedec Id Error" olmamalıdır. Açılış bandındaki "Git Commit" boot
  superblock'tan okunur; en son BSL ile kurulan paketi gösterir.
- Varsa güncelleme kabulü ve kalıcı kayıt göstergeleri: `bootlog dump`
  son kayıtları `FW_INSTALL_OK` ve `FW_APPROVED` olmalıdır.
- Hata göstergeleri ve test kabul ölçütleri: `ps` içinde `shell_task`
  yoksa `SHELL_USER_CONTIKI_PROCESS` tanımı eksiktir. HardFault testinde
  beklenen çıktılar rehber A.8'dedir.

## Temporary test hooks

- Projede kullanılan test kancası mekanizması ve derleme anahtarı: geçici
  `__asm volatile("udf #0");` kancası (rehber A.8) veya tekrarlanabilir
  fixture [test/system/device_fault/README.md](../../test/system/device_fault/README.md).
  Ayrı derleme anahtarı: TODO.

Kanca kullanım kuralları `hardware-test` skill'inde tanımlıdır.
