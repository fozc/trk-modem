# Proje bilgileri

**Amaç:** Bu projenin doğrulanmış bilgilerini ve
kararlarının nerede tutulduğunu skill'ler için tek yerde toplamaktır.

**Kullanım yeri:** Her görevden önce okunmalıdır. Bu dosya ayrıntıyı
tekrarlamaz; ayrıntı için yetkili kaynaklara bağlantı verir. Genel
kurallar kök `AGENTS.md` ve `.github/` talimatlarındadır; bu dosyadaki
projeye özel kurallar zorunludur.

**Kurallar:**

- Zorunlu kodlama ve çalışma kuralları için kök `AGENTS.md` izlenmelidir.
- `TODO` alanları kaynak kod, yapılandırma veya kullanıcıdan alınan
  doğrulanmış bilgilerle doldurulmalıdır. Bilinmeyen değerler tahmin
  edilmemelidir.
- Görevi etkilemeyen eksik alanlar çalışmayı durdurmamalıdır. Görev için
  gereken bir bilgi eksikse kullanıcıdan istenmelidir.

## Product

- Ürün veya proje adı: troika-smart-breaker-modem (akıllı kesici modem / RTU).
- Amaç ve kapsam: `engineering-guidelines/architecture.md` A00-A01.
- Desteklenen özellikler ve protokoller: Modbus RTU, IEC 60870-5-104, SCP,
  GSM, RF, güç kartı veri yolu, batarya BMS okuyucu, gömülü HTTP sunucu,
  USB/seri konsol.
- Ürün varyantları ve kapsam dışı özellikler: bu dosyanın "Project
  decisions" bölümü ve `architecture.md` A09.1.

## Target

- MCU ve kart revizyonu: STM32U375VETx. Kart revizyonu: TODO.
- CPU çekirdeği ve varsa güvenlik yapılandırması: Cortex-M33, TrustZone
  Non-Secure.
- Saat yapılandırması ve kaynağı: SYSCLK 96 MHz; kaynak `.ioc` dosyasıdır.
- Flash, RAM ve ayrılmış bölgeler: linker betikleri (`STM32U375VETX_FLASH.ld`,
  `STM32U375VETX_BOOT.ld`, `STM32U375VETX_RAM.ld`); BSL için `0x08000000`
  adresinde 80 KB ayrılmıştır.
- Bare-metal, kernel veya RTOS adı, sürümü ve portu: Contiki process kernel
  (protothread), `contiki-kernel/`. Port `_PLATFORM_=_WIN32_` ile derlenir.

## Toolchain and build

- Derleyici, sürüm ve hedef seçenekleri: GNU Tools for STM32 14.3.rel1
  (`arm-none-eabi-gcc`), Cortex-M33 hedefi. Tam derleyici seçenekleri
  `.cproject` dosyasından okunmalıdır.
- Mevcut IDE veya derleme sistemi ve proje dosyaları: STM32CubeIDE
  (`.cproject`, `.project`, `.ioc`, `.launch`). CMake kullanılmaz.
- Derleme komutları ve çalışma dizinleri: `make -C Release -j8 all`
  (araç yolu `hardware-test-environment.md` dosyasındadır). Web varlıkları
  pre-build adımında üretilir (`web-page/tools/README.md`).
- Yapılandırmalar, üretilen imajlar ve kullanım amaçları: Debug
  (`0x08000000`, bağımsız flash debug), Release (`0x08014000`, BSL yükü,
  imzalı `.efw` üretir), RAM (yalnız RAM'de debug).
- Linker dosyaları, uygulama başlangıç adresi ve varsa bootloader sınırları:

  | Yapılandırma | Linker betiği | FLASH başlangıcı | Kullanım |
  |---|---|---|---|
  | Debug | `STM32U375VETX_FLASH.ld` | `0x08000000` | Bağımsız flash debug |
  | Release | `STM32U375VETX_BOOT.ld` | `0x08014000` | Bootloader yükü (80 KB BSL) |
  | — | `STM32U375VETX_RAM.ld` | RAM | Yalnız RAM'de debug |
- Vendor HAL, CMSIS ve kullanılan kütüphanelerin sürümleri: `Drivers/`
  altındaki STM32U3 HAL/LL ve CMSIS. Sürüm: TODO.
- `Application/libnvram/` (`nvram.c`, `nvram.h`, `nvram_port.h`):
  `github.com/fozc/libnvram` deposunun `d92dee6` commit'indeki
  (`refactor/sadelestirme` dalı) `src/`
  dosyalarının birebir kopyasıdır. Modemde değiştirilmemeli; düzeltme ana
  depoda yapılıp yeni sürüm buraya kopyalanmalıdır. `test/libnvram/test_nvram.c`
  ve `test/support*/nor_flash_model.*` aynı commit'teki `test/` dosyalarıyla
  aynıdır (yalnız Ceedling kaynak bildirimi farklıdır).
- `Application/libs/spi_flash_log.c/.h`: `github.com/fozc/spi-flash-logger`
  deposunun `e43eafc` commit'indeki (`refactor/tek-yazma` dalı) `src/`
  dosyalarının birebir kopyasıdır. Kütüphane, kesintiden sonra Flash'ın
  kararlı okunduğunu varsayar (upstream README "Okuma ve kesinti
  varsayımları"). `log_write()` her kaydı geri okuyarak doğrular.
  Modemde değiştirilmemeli; düzeltme ana depoda yapılıp yeni sürüm
  buraya kopyalanmalıdır. `test/libs/test_spi_flash_log.c` aynı commit'teki
  `test/test_spi_flash_log_faults.c` dosyasından alınmıştır (yalnız dosya
  başlığı ve `bsp_kick_wdt` saplaması modeme özgüdür).

Mevcut derleme sistemi korunmalıdır.

Hedef derleme, yükleme ve konsol bilgileri
[hardware-test-environment.md](hardware-test-environment.md) dosyasında
tutulmalıdır.

## Source tree

- Uygulama ve servis modülleri: `Application/` (bms, gsm, rf, power_board,
  libscp, libmodbusrtu, libiec104, libefw, cslog, app_ipc, web-server, libs).
- Driver, HAL ve BSP katmanları: `Application/bsp/`, `Drivers/` (vendor;
  elle düzenlenmez).
- Başlangıç ve varsa üretilmiş kod: `Core/` (CubeMX; yalnız `USER CODE`
  bölgeleri düzenlenir).
- Kernel/RTOS ve üçüncü taraf kütüphaneler: `contiki-kernel/`.
- Ortak yardımcılar ve yapılandırma dosyaları: `Application/libs/`,
  `Application/types.h`.
- Test ve entegrasyon paketleri: `test/` (bkz. [test/README.md](../../test/README.md)).

## Test infrastructure

- Mevcut host test altyapısı, sürümleri ve paket yolları: Ceedling/Unity/CMock,
  `test/project.yml`, modül testleri `test/<modül>/`.
- Birim testi komutları ve çalışma dizinleri: depo kökünde
  `ruby test/run_all.rb unit`.
- Entegrasyon testi komutları ve çalışma dizinleri: `ruby test/run_all.rb all`
  (C testleri ve Python doğrulamaları); ayrıntı `test/README.md`.
- Hedef, simülatör veya HIL testleri ve gereksinimleri:
  [test/system/README.md](../../test/system/README.md) (röle/DIN, IEC104,
  Modbus, RF HIL, fault fixture).
- Donanım sınırlarında kullanılan mock veya fake arayüzleri: `test/support/`,
  `test/fixtures/`. Üretim algoritmaları mock edilmez; NOR modeli ve sanal
  saat korunur (`test/README.md`).

## Project-specific rules

### File header author

- Dosya başlıklarında kullanılacak yazar adı ve e-posta: `Author: Fatih Ozcan`,
  bir alt hizalı satırda `fatihozcan@gmail.com`. Başka yazar adı veya
  e-posta kullanılmamalıdır.

### Document guide

- Proje belge rehberi: `doc/belge_yazim_rehberi.md`. Türkçe teknik
  belgelerde `turkish-anti-ai-skill` referanslarıyla birlikte uygulanmalıdır;
  çelişkide bu rehber esas alınmalıdır.

### Web assets

- Web varlıkları pre-build dönüştürücüsüyle üretilir. Python 3, Node.js 18+
  ve `npm ci --prefix web-page/tools --ignore-scripts` ile kurulan sabit
  bağımlılıklar gerekir (`web-page/tools/README.md`).

### Logging

- Log modülü, başlık dosyası ve API/makrolar: `Application/cslog/`,
  `CSLOG(...)`, `xsprintf`.
- Derleme zamanında log kapatma yöntemi: cslog önişlemci anahtarları.
- Varsa shell yanıtı ile arka plan log kanallarının ayrımı: shell
  yanıtları `SHELL_LOG` / `SHELL_CLOG` ile yazılır (web terminal dahil);
  arka plan logu `CSLOG` ile yazılır.

### Linker and VTOR

- Bellek yerleşimi ve varsa vektör tablosu taşıma kuralları: uygulama taban
  adresi değişirse aktif linker betiği ve VTOR ofseti birlikte
  güncellenmelidir; aksi hâlde bootloader devrinde fault oluşur.
- Varsa bootloader ile uygulama arasındaki devir sözleşmesi:
  `doc/BOOTLOADER_TASARIMI.md`, `doc/EFW_DOSYA_FORMATI.md`.

### Kernel/RTOS port caveats

- Kritik bölüm yardımcılarının gerçek kesme maskeleme davranışı:
  `int-master` / `critical_enter()` ARM'da no-op'tur; IRQ koruması
  sayılmaz. ISR paylaşımı için
  `.github/instructions/cortex-m-atomic-isr.instructions.md` bölüm 2.1
  uygulanır.
- ISR içinde kullanılabilen API'ler ve öncelik kısıtları: `process_post()`
  bu portta ISR-safe kabul edilmez; yerel `contiki-kernel/sys/process.c`
  incelenmelidir.
- Task, callback, ISR ve DMA sahiplik kuralları: `architecture.md` A04.
- Atomic doğrulaması: GCC 14.3.rel1, Cortex-M33, `-O0` ve `-O2` ile
  bayt/halfword/word atomic'ler her zaman lock-free'dir. Bayt üzerindeki
  `atomic_fetch_or` / `atomic_exchange` kütüphane çağrısı olmadan
  LDREXB/STLEXB (veya LDAEXB/STREXB) tekrar döngüsüne derlenir;
  acquire/release sıralaması DMB olmadan komut varyantlarıyla sağlanır.
  Derleyici veya seçenekler değişirse yeniden doğrulanmalıdır.

### Persistent-data layout

- Kalıcı veri alanları ve blok sürümleri: `Application/settings.h`,
  `Application/settings.c` (`SETTINGS_*_VERSION`). Kütüphane sözleşmesi:
  `Application/libnvram/README.md`. Flash bölgeleri:
  `Application/libs/spi_flash_organization.h`.
- Uyumluluk, migration, belirsiz yazım ve günlük kuralları:
  `engineering-guidelines/architecture.md` A06. Bu kurallar bağlayıcıdır.
- Güç kesintisi davranışı ve Flash dayanımı sınırları: `architecture.md` A06.

## Project decisions

Kararların kaynağı ve ayrıntısı `engineering-guidelines/architecture.md`
A08-A11 bölümlerindedir. İlgili davranış değiştirilmeden önce okunmalıdır.

### Paydaş talepleri ve kabuller (kalıcı tercih)

- Paydaşlardan gelen plan, öneri, soru ve taleplerde varsayılan yaklaşım,
  bize yeni sorumluluk veya taahhüt yüklemeyen seçeneği tercih etmektir.
  Bu mümkün değilse gerekli işi karşılayan, en az sorumluluk, kod değişikliği,
  test, bakım ve işletim yükü doğuran seçenek seçilmelidir.
- Bir paydaşın önerisi kendiliğinden bizim gereksinimimiz veya taahhüdümüz
  sayılmamalıdır. Önce mevcut davranışla karşılanıp karşılanmadığı incelenmeli;
  ek geliştirme yerine mevcut arayüz, altyapı ve sorumluluk sınırları korunmalıdır.
  Paydaşın ürününe ait düzeltme ve doğrulama işleri gerekçesiz olarak RTU'ya
  taşınmamalıdır.
- Yanıt ve kabul metinlerinde kapsam ve sorumluluk sınırları açık yazılmalıdır.
  Bilgi alındısı, teknik uyumluluk, seçenek tercihi ve iş üstlenme birbirinden
  ayrılmalıdır. Kullanıcının açık yetkisi olmadan yeni geliştirme, test/ölçüm,
  teslim tarihi, garanti veya sürekli destek taahhüdü verilmemelidir.
- Seçenekler değerlendirilirken önerinin bize getireceği ek yük belirtilmeli;
  gerekli bir kabul varsa en dar kapsam önerilmelidir. Mevcut kullanıcı
  kararları ve üstlenilmiş yükümlülükler sessizce değiştirilmemeli; doğrulanmamış
  işler tamamlanmış veya kabul edilmiş gösterilmemelidir.

### Tedarikçi yazışmaları

- Bolatex soruları ve yanıt durumları `doc/BOLATEXE_SORULACAKLAR.md`
  içinde izlenmeli, o belgenin bölüm 1 kurallarına uyulmalıdır. E-posta
  taslakları kullanıcı dosya istemedikçe konuşmada kalmalıdır.

### Kayıtlı kararlar

- Dummy üreticiler gerçek veri ve altyapı hazır olana kadar korunmalıdır.
  Bir denetim bulgusunu görünüşte kapatmak için alt sistem kaldırılmamalı
  veya etkinleştirilmemelidir.
- Açık ertelemelere ve kapsam dışı bırakmalara uyulmalıdır. Contiki kernel
  ve hariç tutulan ST/CubeMX uyarı düzeltmeleri, kullanıcı yeniden açmadıkça
  kapsam dışıdır. BMS reader düzeltmeleri reader'ı etkinleştirme yetkisi
  vermez.
- Çalışma sayaçları onaylı iki sektörlü SPI Flash log'u ve 15 dakikalık
  checkpoint kullanır (kullanıcı kararı 2026-10-24). Sahada cihaz yoktur;
  eski NVRAM sayaç alanları ve migration kodu kaldırılmıştır. Boş
  istatistik log'u sıfırdan başlar.
  `spi_flash_log` yeniden kullanılmalı ve Flash dayanımı hesaba katılmalıdır.
- BSP erişilebilirlik amaçlı rastgele sayı fallback'i ile güvenli rastgele
  sayı API'leri ayrı tutulmalıdır. HAL başlatma main/CubeMX'e aittir;
  `bsp_random_init()` içinde tekrarlanmamalıdır. Mevcut BSP, reset ve
  retry altyapısı yeniden kullanılmalıdır.
- Konsol komut yetkisi (kullanıcı kararı 2026-11-29): Sahayı veya kalıcı
  kayıtları değiştiren komutlar yönetici (`SHELL_LVL_SUPER_USER`) oturumu
  ister: `reset`, `relay <n> on|off`, `gsm at`, `elog clear`,
  `fltlog test|clear`, `iec104elog clear`, `iec104evtlog test|clear`,
  `rf disc|reset|epoch|cfg-apply|cfg-abort`, `pwrboard cfg-set|battery-replaced`
  ve `rf-bridge on`. Okuma ve durum komutları kullanıcı düzeyinde kalır.
  `su` deneme sınırı ve oturum zaman aşımı hâlâ açıktır (A02).
- Ayarlar dört bağımsız `libnvram` bloğunda (SYSTEM, IEC104, RF, AUTH),
  sık değişen durumlar `spi_flash_log` günlüklerinde tutulur (kullanıcı
  kararı 2026-12). Eski tek parça NVRAM görüntüsü ve geriye uyumluluk
  kodu kaldırılmıştır; ilk açılış varsayılanlarla başlar.
- Geliştirme anahtarları bilinçli olarak şimdilik izlenmektedir;
  `keys/README.md` izlenmelidir. Anahtarlar otomatik olarak kaldırılmamalı,
  değiştirilmemeli, arşivlenmemeli ve Git geçmişi yeniden yazılmamalıdır.
  Bu karar onları üretim anahtarı olarak onaylamaz.
- LE910R1 modemin payload sonrası susması modem firmware hatasıdır
  (kullanıcı kararı 2026-11-30). Belirti: `#SSENDEXT` payload'u DMA ile
  eksiksiz gönderildikten sonra modem UART'tan hiç bayt göndermez; RTU
  SEND_DATA zaman aşımı, yanıtsız `#ENHRST` ve cold boot ile toparlanır
  (2026-11-29 soak testinde 1217 baytlık web yanıtında gözlendi).
  Üretici düzeltecektir. Bu belirti RTU GSM kodunda bulgu olarak
  açılmamalı, ek retry, watchdog veya reset yolu eklenmemelidir. Testlerde
  bilinen modem firmware sorunu olarak raporlanmalı, modem firmware
  güncellemesinden sonra yeniden doğrulanmalıdır.
