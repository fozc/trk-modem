# Architecture — Smart Breaker Modem

Sürüm: 1.13.0 · Tarih: 2026-10-31 · Durum: mevcut proje profili; açık kararlar var.

## A00. Amaç ve durum

Mevcut yazılım kararları ve doğrulama yolları. Genel yöntemler skill'lerde
tutulur. Bu belge mevcut kodu değiştirmez ve yeni ürün davranışı
onaylamaz. Kaynak/kullanıcı beyanı, karar kabulü ve hedef ölçümü ayrıdır.
Depo kökü bu paketin bir üst dizinidir.

## A01. İşlev ve kabul ölçütleri

Proje tanımına göre akıllı kesici modem firmware'i; Modbus RTU,
IEC 60870-5-104, SCP, GSM/RF, power-board, BMS ve HTTP işlevleri bulunur.
Kaynak: [mevcut proje tanımı](../CLAUDE.md).
İşlevlere ait birimli kabul ölçütleri görev bazında çıkarılmalıdır.

| ID | Gereksinim | Kabul ölçütü / durum |
|---|---|---|
| A-REQ-01 | Haberleşme ve kesici kontrol davranışı | Protokol belgeleriyle ayrıntılandırılacak |
| A-REQ-02 | Veri kaybı/tepki süresi sınırları | AÇIK; kullanıcı/ürün gereksinimi gerekli |

## A02. Emniyet ve güvenlik

[AÇIK] Kesici çıkışlarının güvenli durumu, tespit+tepki sınırı,
reset/update sırasında izinli davranış, bağımsız koruma ve yeniden
başlatma koşulları ürün sorumlusuyla belirlenmelidir. H02/H03 fiziksel
bilgileri bu kararların girdisidir.

[AÇIK] Uygulanacak standart/sürüm/kapsam ve değerlendirme süreci
belirlenmelidir. Bu paket medikal/otomotiv uygunluk iddiası taşımaz.
Kimlik doğrulama, komut yetkilendirme, servis/debug erişimi, anahtar
saklama ve firmware doğrulama gereksinimleri ayrıca tamamlanmalıdır.

## A03. Modüller ve donanım erişimi

Mevcut proje kararı: Application -> Service/Driver -> HAL/HW.
Doğrudan register erişimi yalnızca Core veya BSP sınırında.
Drivers vendor kodudur. CubeMX üretilmiş kaynak değişikliği yalnızca
USER CODE BEGIN/END alanlarında yapılır; bu kural bütün el yazımı
kaynaklara uygulanmaz. IOC değişikliği ayrı konfigürasyon işlemidir.

| Alan | Sorumluluk |
|---|---|
| Core / Drivers | Başlatma, CubeMX ve HAL/CMSIS |
| contiki-kernel | Cooperative process/protothread |
| Application | Ürün modülleri ve protokol servisleri |
| Application/cslog | Arka plan log kanalı |
| Shell komutları | SHELL_LOG / SHELL_CLOG yanıt kanalı |

Mevcut log sözleşmesi: arka plan için CSLOG/xsprintf; komut yanıtında
SHELL_LOG/SHELL_CLOG. Bare printf/sprintf üretimde kullanılmaz.
Komut yanıtının CSLOG'a yazılması web terminalinde görünmeyebilir.

## A04. Çalışma ve paylaşım modeli

Kaynaklar: [platform-conf.h](../contiki-kernel/platform-conf.h),
[critical.h](../contiki-kernel/sys/critical.h),
[int-master.c](../contiki-kernel/sys/int-master.c).

KODDAN_OKUNDU: _PLATFORM_ değeri _WIN32_ seçilmiş. Bu seçimde
int_master_read_and_disable kesmeleri maskelemez; status_set da
maskeleme yapmaz. critical_enter/exit IRQ koruması olarak kullanılamaz.
S03 yöntemi veya S01 sahiplik tasarımı gerekir.

[AÇIK: A-04] _ARM_CORTEXM_ dalına geçmek tek satırlık güvenli düzeltme
sayılmamalıdır: int_master_enable içinde disable çağrısı ve
read_and_disable ARM dalında eksik dönüş görülüyor. Portun değiştirilmesi
ayrı kapsam, onay ve hedef testi gerektirir.

[AÇIK] Modül bazında ISR/process/DMA veri sahibi, öncelik, çağrı
bağlamı ve reentrancy tablosu henüz tamamlanmadı.

## A05. Build konfigürasyonu ve boot

| Hedef | Aktif linker seçimi | Flash origin |
|---|---|---|
| Debug | STM32U375VETX_FLASH.ld | 0x08000000 |
| Release | STM32U375VETX_BOOT.ld | 0x08014000 |

Kaynak: [.cproject](../.cproject).
[main.c](../Core/Src/main.c) içinde DEBUG tanımlı değilken VTOR,
FLASH_BASE | 0x14000 olarak atanıyor.
Bu kaynak uyumu bootloader handoff'un hedefte sınandığı anlamına gelmez.
Yeni bellek yerleşimi kararı G03 kapsamındadır.

Build sistemi STM32CubeIDE managed build; CMake zorunluluğu yoktur.
Mevcut compiler/kurulum ve build komutu A11'deki kaynaklardan alınır.
Headless CI/Docker işi kullanıcı kararıyla ertelidir.

## A06. Bellek ve kalıcı veri

Kalıcı veri, harici SPI NOR Flash'ta (AT25SF321B, 4 MB; sürücü adı `w25qxx`)
iki ayrı altyapıyla tutulur.
Flash erişimi her iki altyapıda da
[flash_storage.c](../Application/libs/flash_storage.c) üzerinden yapılır;
bölge adresleri
[spi_flash_organization.h](../Application/libs/spi_flash_organization.h)
içindedir.

**Ayar blokları ([libnvram](../Application/libnvram/README.md)).**
Seyrek değişen ayarlar [settings.c](../Application/settings.c) içindeki dört
bağımsız blokta tutulur: SYSTEM, IEC104, RF ve AUTH. Her blok kendi kimliği,
sürümü, CRC32'si ve A/B kopyasıyla kaydedilir. Uygulama blokları yalnız
`settings.h` içindeki tipli get/save işlevleriyle kullanır.

**Durum günlükleri (`spi_flash_log`).** Sık değişen küçük durumlar
günlüklerde tutulur: röle durumu ve bekleyen fabrika sıfırlaması
(cihaz durumu günlüğü), IEC104 replay aralığı ve RFWU oturumu.

Kurallar:

- Bir bloğun yapısı değişirse yalnız o bloğun sürümü artırılmalıdır.
  Sürüm uyuşmazlığında kütüphane normal kaydı reddeder ve Flash'taki eski
  veriyi korur; varsayılana dönüş yalnız açık fabrika ayarıyla yapılmalıdır.
- AUTH bloğunun sürümü PBKDF2 tur sayısıdır (`AUTH_DEFAULT_ITERATIONS`).
  Tur sayısı değişirse kayıtlı parola özetleri doğrulanamaz; AUTH bloğu
  `VERSION` sonucuyla yüklenir ve web ile shell girişi kapanır. Giriş
  yalnız fabrika ayarıyla açılır: USER_RESET düğmesi 10 s veya daha uzun,
  15 s'den kısa basılı tutulmalıdır (15 s ve üstü yalnız log yazar). Eski
  NVRAM bu durumda varsayılan parolaları sessizce yüklüyordu.
  Tur sayısını değiştiren sürüm bu sonucu kabul etmeli veya migration
  yazmalıdır.
- Kayıtlı konsol durumu ve modül log seviyeleri açılışta `settings_init()`
  ve `shell_init()` sonrasında `console_logger_init()` ile yüklenir.
  `cslog`, `log`, `gsm log` ve `rf log` önce SYSTEM kaydını yapar; RAM'deki
  durum yalnız doğrulanmış kayıttan sonra değişir. Kesin hata ve belirsiz
  kayıtta çalışan durum korunur ve shell başarı bildirmez; belirsiz kayıtta
  Flash'a yeni değer yazılmış olabilir. `log all` üç modülü tek
  kayıtla değiştirir. `persist=false` çağrıları (XMODEM, RF bridge,
  HardFault) yalnız RAM'i değiştirir. Başlangıç sırası
  `test/scripts/test_boot_sequence.py` ile denetlenir.
- Blok sorunları ELOG'a `NVRAM_BLOCK` (kod 45) olarak yazılır; içerik blok
  kimliği, sonuç ve sağlıktır. Yükleme hatası (`CORRUPT`, `READ`, `VERSION`,
  `PARAM`) ve her `NVRAM_ERR_UNCERTAIN` ERROR, sağlığın tek kopyaya ilk
  düşmesi (ilk kayıt dahil) WARN'dır. Boş Flash, sağlam kopyalar, başarılı
  onarım, tekrarlanan tek kopya ve kilitli bloğa yeni deneme kayıt üretmez.
  ELOG yazımı NVRAM sonucunu değiştirmez. Kayıttaki sonuç ve sağlık
  `nvram_result_t` ve `nvram_health_t` sayılarıdır; `elog.c` bu sayıları
  `_Static_assert` ile sabitler. Eski NVRAM'in kod 41 kayıtları aynı metinle
  çözülür, artık yazılmaz.
- Blok yapıları packed değildir. Her blok için `sizeof` ve kritik alanların
  `offsetof` değeri `_Static_assert` ile denetlenmelidir. Örtük dolgu
  bırakılmamalıdır; gerekirse açık `reserved` alanı eklenmelidir.
- Sahada cihaz varsa yapı değişikliği için migration ve host testi
  yazılmalıdır. 2026-12-13 itibarıyla sahada cihaz yoktur; yeni düzen eski
  NVRAM görüntüsünü okumaz ve ilk açılışta varsayılanlarla başlar.
- RAM'deki ayar ancak Flash kaydı doğrulandıktan sonra güncellenmelidir.
  Değişiklik yerel bir aday kopya üzerinde hazırlanmalıdır.
- Belirsiz yazım (`NVRAM_ERR_UNCERTAIN`, doğrulanamayan günlük kaydı)
  başarılı sayılmamalıdır; Flash'ın eski değerde kaldığı da varsayılmamalıdır.
- Okunamayan veya bozuk AUTH bloğu girişe izin vermemelidir. Boş Flash ile
  bozuk Flash ayrı sonuçlarla raporlanmalıdır.
- Sık değişen veri ayar bloğuna değil günlüğe yazılmalıdır. Flash dayanımı
  yeni bir alan eklenirken hesaplanmalıdır.

- Röle durumu günlüğüne yazım hata dönerse kayıt bir kez geri okunmalıdır.
  İstenen kayıt okunursa işlem başarılı, önceki kayıt okunursa başarısız
  sayılmalıdır. Sonuç belirlenemezse komut uygulanmamalı ve röle kayıtları
  yeniden başlatmaya kadar kilitlenmelidir. Açılışta cihaz durumu okunamazsa
  ve koruma açılırken SYSTEM kaydı belirsiz kalırsa da aynı kilit
  uygulanmalıdır.
- İki röle genel amaçlı kuru kontaktır; ON veya OFF durumunun her
  uygulamada güvenli olduğu varsayılmaz (kullanıcı kararı 2026-12-13).
  Çıkış koruması (`retain_output_states`) fabrika ayarında kapalıdır ve
  yalnız kullanıcı açar. Koruma kapalıyken komut Flash'a yazılmadan
  uygulanır ve röleler açılışta enerjisiz başlar. Koruma açıkken kayıt
  doğrulanmadan röle durumu değişmez; kesin hata ve belirsiz yazımda mevcut
  durum korunur ve komut reddedilir. ON ve OFF aynı kurala tabidir. Kilit,
  koruma kapalıyken de sürer: günlük bekleyen fabrika ayarını da taşır ve
  belirsiz SYSTEM kaydında Flash'taki koruma bilinmez. Otomatik reset,
  retry, rollback veya transaction eklenmez.
- SYSTEM açılışta güvenilir değilse RAM'deki değer geçicidir. Bozuk
  (`CORRUPT`), okunamayan (`READ`) veya başka sürümdeki (`VERSION`) SYSTEM
  ile röleler enerjisiz başlar ve röle günlüğü kendiliğinden değiştirilmez.
  `READ` durumunda okunamayan kopya daha yeni olabileceği için röle kayıtları
  ve fabrika ayarı yeniden başlatmaya kadar kilitlenir. `CORRUPT` ve
  `VERSION` durumunda komut yalnız RAM'de uygulanır ve fabrika ayarı
  kullanılabilir kalır. SYSTEM kaydı kilitliyse (`nvram_can_save()` false)
  koruma açma isteği röle günlüğüne yazmadan reddedilir.
- Röle komutunun olumlu yanıtı (IEC104 ACT_CON/ACT_TERM, Modbus OK) komutun
  kabul edildiğini, koruma açıksa kalıcılaştırıldığını ve `relay_process`
  için kuyruğa alındığını gösterir. Fiziksel çıkışın uygulandığını veya
  kontağın hareket ettiğini göstermez.

[AÇIK] RAM/stack/Flash bütçesi, pool/kuyruk kapasitesi ve taşma
davranışları tamamlanmalıdır.

- Arıza geçmişi fider başına bir `libnvram` bloğunda tutulmalıdır (NVRAM
  blok indeksi 4–10, blok kimliği 16–22; 2026-12-13 kullanıcı kararı).
  Her bloğun her fazı için son 15 geçici ve son 15 kalıcı kayıt tutulur. Yazma konumu ve kayıt
  sayısı toplam sayaçtan hesaplanmalı, ayrı indeks saklanmamalıdır.
- Arıza kaydı kayıt içi CRC taşımamalıdır. Kayıt içi CRC dış CRC'yi geçerli
  kayıtların yer değiştirmesine kör yapıyordu (F24). Okuma sırasında kaydın
  fider, faz ve tür alanı listeyle uyuşmalıdır.
- Arıza eklenince fider bloğu hemen kaydedilmeli; kayıt A ve B slotlarını
  birer kez siler. Ömür hesabı A06.1'dedir.
- `FAULT_LOG_VERSION` değiştirilen değişiklik, eski kayıtlar için migration
  veya bilinçli sıfırlama kararını aynı değişiklikte vermelidir. Sürüm
  uyuşmazlığında geçmiş kendiliğinden silinmez (2026-12-14 kullanıcı
  kararı): blok kilitli kalır, RF STORE bekler ve kilit ancak `fltlog clear`
  ile açılır. Firmware geri alındığında da aynı durum oluşur.
- RF olay kaydı (STORE) MH batch'ini (en fazla 4 kayıt) sırayla ham günlüğe,
  arıza geçmişine ve IEC104 olay günlüğüne yazar. Normal akışta batch
  tamamen kaydedilince tek `CONSUME_IF` ile tüketilir (eski MH'de
  `CONSUME_TO`). Batch içinde geçersiz (CRC'si bozuk) kayıt varsa yalnız
  ondan önce kaydedilmiş kayıtlar tüketilir; geçersiz kayıt atlanmaz.
  Kaydedilemeyen kayıt da atlanmaz; STORE 60 s'de bir yeniden dener. Bekleme `EventStoreWaiting` ile RF izleme JSON'unda, `rf`
  komutunda ve web RF izleme sayfasında görünür; `EventStoreDegraded` yalnız
  MH olay deposu arızasını gösterir.
- IEC104 olay kaydı replay aralığını yazımdan önce kalıcı yapar; STORE ve
  alarm teslimi kayıttan sonra ek `iec104_event_log_sync()` yapmaz.
- STORE beklerken MH bütün fiderlerin olaylarını bekletir. MH halkası en
  fazla 99 tüketilmemiş kayıt tutar; koruma açıkken 90 kayıtta ayırıcılardan
  kayıt almayı bekletir, ayırıcıda bekleyen 99 kaydı aşan en eski kayıtların
  üzerine yazılır (MH-RTU SCP arayüzü R2.4 §4.6). Bu yüzden süresiz
  depolama hatasında kayıt kaybı olabilir; teslim garantisi verilmez.
- Batch tüketilmeden enerji kesilirse veya cihaz yeniden başlarsa batch
  yeniden okunur ve ham günlük, arıza geçmişi ve IEC104 olay günlüğünde çift
  kayıt oluşabilir. SCADA aynı olayı birden fazla kez alabilir. Kaynak saati
  geçersizse (`clock_quality = 0`) kayıt RTU saatiyle etiketlendiği için
  çift kaydın zamanı farklı olabilir. Çift kayıt son 15 kayıt listesinden
  gerçek bir eski arızanın erken düşmesine yol açabilir. Aynı çalışma
  içinde yalnız arıza sınıflandırması RAM'de (`find_record`, `phase_saved`)
  tekrarı önler; ham günlük ve alarm teslimi aynı kaydı yeniden okumada
  tekrar yazabilir. Olay zincirinin tamamı için tekrar önleme garantisi
  yoktur; kalıcı tekrar önleme eklenmemiştir (2026-12-14 kullanıcı kararı: düşük kayıt sıklığı, yeni
  kalıcı durumun getireceği enerji kesintisi senaryoları).
- Belirsiz arıza kaydından sonra fider bloğu yeniden başlatmaya kadar
  kilitlidir; RF STORE durumu bu sürede bekler. Gerçek sürücüde SPI okuma
  hatası yeniden başlatmaya kadar sürdüğü için bu durum bütün Flash'ın
  kullanılamadığı anlamına gelir. Otomatik reset eklenmemiştir.

Kabul edilen kalan riskler (kullanıcı kararı 2026-12-13); ek mekanizma
eklenmemiştir. Beklenmeyen yeniden enerjilenmenin kabul edilemediği
uygulamada çıkış koruması açılmamalıdır:

- Röle kaydı Flash'a ulaşmış ama geri okuma da başarısız olmuşsa komut
  SCADA'ya başarısız bildirilir. Koruma açıksa kayıt yeniden başlatmada
  uygulanır. Açılışta Flash'ın okunabilmesi bu riski kapatmaz: Flash neyin
  saklandığını gösterir, SCADA'ya hangi sonucun bildirildiğini göstermez.
- Kilit sürerken ON ve OFF komutlarının ikisi de reddedilir; röle son kabul
  edilen durumda kalır ve yeniden başlatmaya kadar uzaktan
  kumanda edilemez.
- SYSTEM başka sürümdeyken verilen komutlar kalıcı olmaz. Kayda uyan
  firmware'e geri dönülürse koruma açık kalmış olabilir ve son geçerli röle
  kaydı açılışta uygulanır.

- Kanal başına tek bekleyen röle komutu vardır. `relay_process` komutu
  uygulamadan aynı kanala ters yönde komut gelirse yeni komut Flash'a
  yazılmadan reddedilir (IEC104 negatif ACT_CON, Modbus 0x04, shell hata).
  Aynı yöndeki komut ve diğer kanal etkilenmez; `relay_all_off()` önceliğini
  korur. Gerekçe: `process_start()` süreci listenin başına ekler, bu yüzden
  `do_poll()` röle sürecini Modbus'tan önce geçer. Modbus poll'unda kabul
  edilen ON, aynı `process_run()` turunda IEC104 event'iyle gelen OFF ile
  ezilebiliyordu.

IEC104 röle komut kuralları ve standart uyumu A08.1'dedir.

### A06.1. Flash ömrü ve bloklama süresi

Kaynak: Renesas AT25SF321B datasheet, DS-AT25SF321B-179 Rev. I (2025-12-02):
endurance 100 000 program/erase döngüsü ve 20 yıl veri saklama (s. 1);
4 KB silme tipik 55 ms, en fazla 250 ms; 256 baytlık sayfa programlama
tipik 0,4 ms, en fazla 3,4 ms; ilk bayt 30/50 µs, sonraki bayt 1,5/7,6 µs
(s. 54; en fazla değerler 100 000 döngüden sonra ölçülmüştür).

Ömür kuralı: `spi_flash_log` halkasında bir sektör, halka o sektöre her
döndüğünde bir kez silinir; izin verilen toplam kayıt 100 000 × sektör ×
sektör başına kayıttır. `libnvram` her kayıtta iki slotu birer kez siler;
blok başına toplam 100 000 kayıttır. İki kütüphane de oku-sil-yaz yapmayan
`w25qxx_page_write` kullanır.

20 yıl için günlük teorik bütçe ve kullanım varsayımı (2026-12-14 kullanıcı
kararı: aşağıdaki olaylar seyrek beklenir; mevcut mimari ve kayıt kapsamı
korunur, wear-leveling, kayıt sınırlaması, tampon veya kuyruk eklenmez):

| Alan | Bütçe (20 yıl) | Yazan olaylar | Beklenen kullanım |
|---|---:|---|---|
| Fider arıza bloğu | 13,7 kayıt/gün, fider başına | Fiderin üç fazındaki geçici ve kalıcı arızaların toplamı | Seyrek |
| Ayar blokları (SYSTEM, IEC104, RF, AUTH) | 13,7 kayıt/gün, blok başına | Operatör ayar değişikliği; RF bloğunda envanter ve uygulama | Çok seyrek |
| ELOG | 3 997 kayıt/gün | Her DIN değişimi, her röle enerji değişimi (koruma kapalı da), RF alarmı, güç ve sistem olayları | Seyrek; röle ve DIN için asıl sınır budur |
| IEC104 bağlantı günlüğü | 3 997 kayıt/gün | Bağlantı kurulması ve kopması (döngü başına 2) | Seyrek |
| Ham RF olay günlüğü | 1 752 kayıt/gün | Bütün MH olayları | Seyrek |
| IEC104 replay günlüğü | 11 198 kayıt/gün | Olay başına rezervasyon ve onay (2) | Seyrek |
| IEC104 olay günlüğü | 15 441 kayıt/gün | Arıza, alarm, onay, DIN | Seyrek |
| Röle durum günlüğü | 16 016 kayıt/gün | Koruma açıkken durum değişimi | Seyrek |
| Çalışma sayaçları | 3 285 kayıt/gün | 15 dakikada bir ve periyodik reset öncesi (yaklaşık 97/gün) | Sabit |

Fider bloğu için günde 1, 10 ve 100 arıza sırasıyla yaklaşık 274, 27 ve
2,7 yıl eder. Bu değerler yalnız silme bütçesidir; veri saklama ve diğer
donanım ömrü sınırları ayrıca geçerlidir.

Bilinen riskler (ek mekanizma yoktur):

- Anormal olay yoğunluğu bütçeyi aşar. Örnek: saniyede bir değişen,
  titreşen DIN girişi (debounce 5 × 30 ms, hız sınırı yok) ELOG'u yaklaşık
  338 günde, replay günlüğünü yaklaşık 474 günde aşındırır ve 292 kayıtlık
  ELOG'daki diğer teşhis kayıtlarını dakikalar içinde siler. DIN değişimleri
  IEC104 olay günlüğünde de tutulur; röle değişimlerinin geçmişi yalnız
  ELOG'dadır.
- Kesin yazma hatası (silme başarılı, programlama veya doğrulama
  başarısız) `libnvram` bloğunu kilitlemez. STORE 60 s'de bir yeniden
  dener ve her denemede aynı slotu bir kez daha siler (günde 1 440 silme;
  bozulan sektörün bütçesi yaklaşık 69 günde biter). Geçerli diğer kopya
  silinmez. Önceden oluşmuş SPI hatası kalıcıdır ve `spi_send_byte()`
  sonraki silme komutlarını göndermez; bu durumda aşınma olmaz. Hata silme
  komutu gönderildikten sonra, örneğin durum okumasında oluşursa o silme
  gerçekleşmiş olabilir.
  Davranış `test_nvram` içindeki regresyon testiyle sabitlenmiştir.

Bloklama süresi (teorik, datasheet'ten; cihazda ölçülmemiştir):

- `libnvram` 32 baytlık parçalarla yazar. Arıza bloğu (1 484 bayt kayıt)
  kopya başına 47 parça ve bir commit, iki kopya için 96 programlama ve 2
  silme yapar. Her programlama yazma izni, durum okuma ve bekleme içerir.
- Bir STORE adımı tek Contiki süreç turunda çalışır. Halkalar sektör
  sınırına aynı anda gelirse en çok 6 silme olur: ham RF 1, arıza bloğu 2,
  replay 1, olay günlüğü 1, ELOG 1 (alarmda). Yalnız silmeler en fazla
  1,5 s tutar; programlama ve doğrulama hariçtir.
- Fabrika ayarı yalnız dört ayar bloğunu geri yükler (8 silme) ve cihaz
  durum günlüğüne başlangıç ve bitiş kaydı yazar; günlük sektör sınırındaysa
  bir silme daha olur. En çok 9 silme, yalnız silmeler en fazla 2,25 s.
  Fider geçmişleri `fltlog clear` ile ayrıca silinir.
- Dış watchdog her silme ve sayfa yazımından önce beslenir. SPI2 48 MHz'te
  (96 MHz / 2) çalışır. Durum bekleme en çok 1 s sürer ve tick ile ölçülür.
  Kesmeler kapalıyken tick ilerlemediği için ayrıca 500 000 sorgu sınırı
  vardır; 48 MHz'te bir sorgu en az 2,05 µs sürdüğünden bu da en az ~1 s
  eder. En kötü 64 KB silme 700 ms'dir (AT25SF321B, Rev. I). Flash meşgul
  durumda takılırsa bu sürede watchdog beslenmez.

[AÇIK] Cihaz kabulünde ölçülecekler:

1. GPIO işaretiyle 4 KB silme, 32 baytlık programlama ve durum bekleme
   süreleri.
2. Dış watchdog zaman aşımı (donanım belgesi) ve meşgul durumda takılan
   Flash'ta cihazın davranışı.
3. En kötü STORE adımının ve fabrika ayarının süresi.
4. STORE sırasında RF UART kaybı, IEC104 t1/t2 ve Modbus yanıt süresi;
   mevcut röle/DIN, IEC104 ve Modbus kabul betikleri STORE yüküyle birlikte
   çalıştırılarak.

Cihaz kabul sonuçları (2026-12-14, `4b58d5a`, tezgâh kartı, güç kartı
beslemesiz):

- Ölçüldü:
  - Açılış: bootloader atlamasından shell yanıtına 959–968 ms (tam dolu
    olmayan günlükler).
  - Yedi fider kaydı (14 silme): 453–903 ms, fider başına 65–130 ms.
  - Fabrika ayarı: 206 ms. Aynı veriyi atlayan kayıtlar nedeniyle en
    kötü durum değildir.
  - Kalıcılık: SYSTEM, IEC104, RF ve log ayarları ile 42 arıza listesi
    yazılım resetinden sonra korundu. 15 kayıt sınırı ve sıra doğrulandı.
  - ELOG kod 45: ilk açılışta yeni bölgedeki eski içerik AUTH ve fider 1
    için `CORRUPT` olarak kaydedildi. `CORRUPT` bloğu kilitlemez; RAM'e
    varsayılanlar alınır ve kayıt serbesttir. Fider 1, ilk kayıtla geçerli
    kayıt oluşturularak düzeldi. AUTH güvenilmez sayıldığı için giriş
    fabrika ayarına kadar kapalı kaldı (uygulama kuralı).
  - Kayıt sırasında ST-Link NRST, toplam 162 tur. Fider kaydında 57 tur
    (25 rastgele, 32 tanesi 30 ms adımlı tarama); 28 turda reset yedi
    fiderlik komutun ortasına düştü. SYSTEM kaydında 105 tur (12 + 25 tur
    kayıt bittikten sonra, 28 tur tarama: 27 eski / 1 yeni, 40 rastgele:
    7 eski / 33 yeni değer). Bütün turlarda veri eski ya da yeni değerde
    kaldı; liste bozulması ve `NVRAM_BLOCK` kaydı görülmedi.
  - Bu test fiziksel enerji kesintisini kanıtlamaz: NRST yalnız MCU'yu
    durdurur; SPI Flash beslemede kalır ve yürüyen silme/programlamayı
    tamamlar. Resetin hangi yazım aşamasına (silme, veri, commit, ikinci
    kopya) denk geldiği gözlenmedi; bütün aşamaların kapsandığı
    gösterilmemiştir.
- Kısmi: watchdog. 0,9 s'lik Flash kayıtlarında watchdog reseti olmadı.
  Çekirdek ST-Link ile durdurulunca görülen reset ST-Link bağlantısından
  ayırt edilemedi; meşgulde takılan Flash denenmedi.
- Tezgâh bekliyor: gerçek enerji kesintisi, STORE altında haberleşme,
  ACT_TERM/PWM sırası, röle kalıcılığı, belirsiz yazım sonrası tarama, dolu
  günlüklerle açılış süresi ve AUTH parola değişikliği.
- Tekrar kontrol edilecek: her açılışta görülen `PWR_PANIC startup_low` ve
  `PWR_SCP_ALARM 0x00089001` (akü çok düşük, ölçüm bayat, şarj denetleyici
  okunamadı, kart yuvası kapalı). Güç kartı ölçümleri 70–124 mV'tur; normal
  beslemeyle yeniden bakılmalıdır.

## A07. Zaman, hata ve toparlanma

[AÇIK] Modül periyotları, deadline/jitter, toplam retry süresi, watchdog
sağlık koşulları, assert/fault çıkışı ve reset döngüsü sınırı
gereksinim ve ölçümle doldurulmalıdır.
Mevcut kodda sayı bulunması onun gereksinim olarak onaylandığını
göstermez.

## A08. Protokol ve update

Mevcut adres sözleşmeleri
[IEC104 rehberinde](../doc/IEC104_YAPILANDIRMA_VE_ADRES_REHBERI.md) ve
[Modbus haritasında](../Application/libmodbusrtu/MODBUS_REGISTER_MAP.md)
tutulur. Save öncesi web kontrolü ve backend parser/setter doğrulaması
birlikte korunmalıdır. Aktif fiderlerde bütün kategoriler, fazlar ve
fiderler karşılaştırılır; Modbus'ta alanın kullandığı bütün register
aralığı dikkate alınır. Sıfır/atanmamış adres sözleşmesi korunur.
Hata ilgili alanlarda anlamlı biçimde gösterilir. Web kontrolü backend
doğrulamasının yerine geçmez. Kapalı fiderleri kapsama alma kararı açık
kalmıştır; kapsam kendiliğinden genişletilmemelidir.
Kaynak: [üretim raporu §9.1](../URETIM_HAZIRLIK_RAPORU_2026-10.md).

RFWU v2 uygulanmıştır; cihaz başı anahtar kullanıcı kararıyla ertelidir.
Güvenli nonce yolundaki RNG hatası BSP erişilebilirlik fallback'i ile
aşılmamalıdır. Kaynak: üretim raporu §9.1 ve
[güncel üretim raporu §10.3](../URETIM_HAZIRLIK_RAPORU_2026-10.md#103-korunan-kararlar-ve-taşınan-kanıt-özeti).
Yeni protokol davranışı için D06/G03 uygulanır.

Protokol kapsamı ve sadelik: standartta isteğe bağlı olan bir özellik
kendiliğinden ürün gereksinimi sayılmaz. Zorunluluk, birlikte çalışabilirlik,
donanım ve bakım maliyeti birlikte değerlendirilir; referans uygulamanın
(lib60870) tercihi de incelenir. Yeni durum, kuyruk, zamanlayıcı veya kalıcı
veri gerektiren isteğe bağlı özellik somut ihtiyaç doğana kadar eklenmez.
Desteklenmeyen özellik belgelenir; isteği protokole uygun reddedilir ve
sistem durumunu değiştirmez.

### A08.1. IEC104 röle komutları ve standart uyumu

Kaynaklar: IEC 60870-5-5:1995 §6.8.1 (s. 69-71), IEC 60870-5-101:2003
§7.3.2.1 (s. 98) ve §7.4.7 (s. 125), IEC 60870-5-104:2006 §7.7 (s. 67).

- Komut modu oturumun `is_sbo_active` ayarına göre seçilir (ürün kararı
  2026-12-14). Ayar yalnız oturum dışında uygulanır; komut sırasında Flash
  okunmaz. Fabrika varsayılanı SBO kapalı, SBO süresi 60 s'dir.
  - SBO kapalı: tek EXECUTE röleyi çalıştırır. SELECT olumsuz ACT_CON alır
    (ürün tercihi; yanlış yapılandırılmış SCADA olumlu seçim yanıtı almaz).
  - SBO açık: SELECT röleye ve Flash'a dokunmaz. EXECUTE, süre içinde aynı
    kanal, yön ve originator ile gelmelidir; seçim tek kullanımlıktır ve
    oturum kapanınca silinir. Seçimsiz EXECUTE olumsuz ACT_CON alır.
  - İki modda da komut `relay_set()` üzerinden gider; K12 kalıcılık kuralı ve
    bekleyen ters komut koruması (A06) geçerlidir. Reddedilen komut olumsuz
    ACT_CON alır, ACT_TERM üretilmez.
- Olumlu ACT_CON, 60870-5-5 §6.8.1'deki anlamıyla komutun kabul edildiğini ve
  uygulanmak üzere olduğunu bildirir: komut `relay_process` için kuyruğa
  alınmıştır, koruma açıksa Flash'a kaydedilmiştir.
- ACT_TERM komut prosedürünün sonlandığını bildirir (104 §7.7 A_COTERM).
  ACT_CON'dan hemen sonra gönderim tamponuna girer; PWM henüz
  uygulanmamış olabilir. Normal scheduler akışında `relay_process` sonraki
  `process_run` turunda PWM'i ayarlar. Tampon 100 ms'lik IEC104 çevriminde
  slot slot GSM'e verilir; GSM payload'u `#SSENDEXT` isteminden sonra gider.
  Bu yüzden ACT_TERM'in kabloya PWM'den sonra çıkması beklenir. Bu sıra
  kaynaktan çıkarılmıştır, cihazda ölçülmemiştir [AÇIK: cihaz doğrulaması].
  Kontak geri beslemesi olmadığından ACT_TERM mekanik hareketi göstermez.
  Gönderim engellenirse ACT_TERM kuyrukta bekler; engel t1'i aşarsa oturum
  kapanır, röle uygulanmış kalır.
- DEACT (break off, COT 8) desteklenmez (ürün kararı 2026-12-14). İstek
  olumsuz COT 45 ile reddedilir; röle ve seçim değişmez. Seçim süre dolunca,
  kullanılınca veya oturum kapanınca silinir.
- QU yalnız 0 (ek tanım yok) ve 3 (kalıcı çıkış) kabul edilir; ikisi bu
  çıkışta aynı sabit çıkışı üretir. 1 ve 2 (darbe) olumsuz ACT_CON alır.
  SELECT ile EXECUTE arasında QU eşleşmesi aranmaz; standart bu eşleşmeyi
  ayrıca tanımlamaz.

| Özellik | Standart | Ürün |
|---|---|---|
| Direct command | 5-5 §6.8: iki standart prosedürden biri | Desteklenir (SBO kapalı) |
| Select and execute | 5-5 §6.8: iki standart prosedürden biri; seçim zaman aşımıyla denetlenir | Desteklenir (SBO açık, 1-300 s) |
| C_SC ACT / ACTCON | 101 §7.4.7: kullanılır | Desteklenir |
| C_SC ACTTERM | 5-5 §6.8.1: isteğe bağlı; 101 §7.4.7 profili: kullanılır | Desteklenir |
| DEACT / DEACTCON | 5-5 §6.8.1: seçim break off ile kesilebilir; 101 §7.4.7: yalnız select and execute ile kullanılır | Desteklenmez, COT 45 (ürün kararı) |
| Return information (control operation complete) | 101 §7.4.7: varsa kullanılır | Yok; kontak geri beslemesi donanımda yok |
| QU 0 ve 3 | 101 §7.2.6.26 QOC | Desteklenir |
| QU 1 ve 2 (darbe) | Sistem parametresine bağlı seçenek | Desteklenmez, olumsuz ACT_CON |
| C_DC_NA_1, zaman etiketli proses kumandaları (Type 58-64) | Seçenek (104 birlikte çalışabilirlik listesi) | Desteklenmez, COT 44 (C_TS_TA_1, Type 107 test komutu desteklenir) |
| Yedekli bağlantıda yanıtların yeniden gönderimi | 104 §10: yedekli bağlantı seçeneği | Desteklenmez; tek bağlantı |

## A09. Kaynak ve değişiklik sınırı

Mevcut kullanıcı değişiklikleri korunur. G03 onay sınırı geçerlidir.
Üretilmiş/vendor kod yamaları gerekçe, sürüm, kaynak ve tekrar uygulama
yöntemiyle ayrı ele alınır. Bu paketin proje kararlarına kök AGENTS.md
üzerinden başvurulur; taşınabilir kurallar skill'lerde tutulur.

### A09.1. Korunacak kullanıcı kararları

| Karar | Kapsam ve kaynak |
|---|---|
| JSON çekirdeği doğrulamadan sonra modeme alınır | 23.10.2026 kullanıcı kararı: bağımsız `Application/json/json.c/.h` kabulünden sonra tüm HTTP JSON yollarının geçişi onaylandı. Caller tamponları, parçalı okuma/yazma ve float desteği korunur; double/64 bit dönüşüm yoktur. Alan adları, mevcut sayısal gösterimler ve NVRAM düzeni korunur. Hatalı JSON, sessiz string kırpma ve yanlış sabit cevap uzunlukları düzeltilir. HTTP/GSM taşıması aynı kalır. [API](../Application/json/README.md). |
| HTTP sabit kaynakları küçük kuyrukla gönderilir | 23.10.2026 kullanıcı onayı: GSM TX ring 10 KiB; JSON/RFWU kopyalama yolunda kalır. HTML/gzip gövdeleri program ömürlü kaynak işaretçisi ve kalan uzunlukla, mevcut GSM hazır/gönderim sürecinden ilerler. Yeni flag/kuyruk/heap yoktur. Ayrıntılar [tasarım](../doc/HTTP_KUCUK_TAMPON_TASARIMI.md) ve [uygulama kanıtı](../test/reports/2026-10-23-http-static-stream.md). |
| Dummy üreticiler korunur | Gerçek veri/altyapı henüz yoktur. Dummy kaldırılmaz; veri kaynağı bulgusu tamamlandı sayılmaz. Üretim raporu §9.3/§9.29. |
| #if 0 blokları korunur | Kullanıcı açıkça kaldırılmasını istemedikçe kod temizliği kapsamında silinmez. Kök AGENTS.md. |
| Contiki ve ST/CubeMX uyarı düzeltmeleri kapsam dışıdır | 8 Contiki, 5 ST driver, 1 Core tanısı kullanıcı kararıyla bırakılmıştır. Uyarı susturma veya vendor yamasıyla gizlenmez. [güncel warning kararı §10.3](../URETIM_HAZIRLIK_RAPORU_2026-10.md#103-korunan-kararlar-ve-taşınan-kanıt-özeti), kapsam dışındaki 14 uyarı. |
| Çalışma sayaçları ayrı SPI Flash günlüğünde tutulur | 24.10.2026 kullanıcı onayı önceki NVRAM lifetime kararını günceller: mevcut spi_flash_log kullanılır. 31.10.2026 kullanıcı kararıyla aktif alan 0x236000–0x239FFF aralığında dört sektör, sürüm 2 kayıt boyutu 68 bayt ve checkpoint aralığı 15 dakikadır. RTC kaynak/zaman ve stack tepe değeri kayda dahildir. Önceki 0x234000–0x235FFF alanı kullanılmaz; eski kayıtlar ve sayaçlar taşınmaz. Kullanıcı sahada cihaz olmadığını belirtti: eski NVRAM lifetime ve listener oturum alanları kaldırılır; migration yapılmaz. NVRAM şema 1 olarak kalır; boyut 1976 bayttır. Kullanıcının açık kararıyla migration yapılmaz; eski boyuttaki konfigürasyonlar length kontrolüyle mevcut default yolunu kullanır. Boş sayaç günlüğü sıfırdan başlar; ilk kayıt 15 dakika sonunda yapılır. Mevcut periyodik reset öncesinde sayaçlar kaydedilir; her reset için yeni flush mekanizması eklenmez. Kullanım ve testler: [test rehberi](../test/README.md#çalışma-sayaçları). |
| Random altyapısı BSP'dedir | HTTP token doğrudan bsp_random_word kullanır; fallback bu API içindedir. HAL başlangıcı main/CubeMX'tedir. Erişilebilirlik fallback'i güvenli entropy sayılmaz. Üretim raporu §9.1. |
| Geliştirme anahtarları şimdilik Git'te kalır | Anahtarlar otomatik silinmez/taşınmaz veya geçmiş yeniden yazılmaz. Saha öncesi yeni üretim anahtarları hazırlanıp doğrulanmalıdır. [keys/README.md](../keys/README.md), üretim raporu §9.5. |
| BOLATeX teslim/iletişim belgeleri git dışıdır | 12.10.2026 kullanıcı kararı: dört BOLATeX belgesi (sorular, PowerBoard I2C protokolü, RF-SCP yanıt kontrolü, modem uygulama planı) tüm dallardan geçmişten silindi ve yalnız yerelde tutulur. Geçmiş yeniden yazma istisnası bu açık kararla verilmiştir; anahtar satırındaki yasağın kapsamı değişmez. |
| Bekleyen RF envanter değişikliği kalıcıdır | 13.10.2026 kullanıcı onayı: eski EUI silme listesi ve pending durumu, yeni hedefle aynı NVRAM görüntüsünde tutulur. Şema 4, kuyrukta 148 bayt alan; işlem sonunda temizlenir, her ACK için yazılmaz. Kullanıcı sahada cihaz olmadığını belirterek migration'ı kapsamdan çıkardı. Eski şema 3, mevcut default başlatma yoluna girer. Grup/alarm kimliği için mevcut A/RAM kararı değişmez. |
| RF modeli son dokümana göre kurulur | 05.10.2026 kullanıcı kararı: sahada cihaz yoktur; eski RF model/JSON/API uyumluluğu gerekmez. R1 EUI-64/signed RSSI/float modeline geçilmiş; sentetik RF örnekleri gerçek cache/envanterden ayrılmıştır. Güncel protokolün olay/alarm geçmişi yükümlülüğü sürer. Üretim raporu §10.12. |
| Tam RF olay günlüğü ayrı 8 KB alandadır | 05.10.2026 kullanıcı kararı: kalıcı/geçici arıza alanları korunur; 60 B paket için spi_flash_log kullanılır. Yeni bölge 0x232000–0x233FFF; 64 B entry ile en çok 128 kayıt, sektör silinirken diğer 64 kayıt korunur. NVRAM düzeni değişmez. Üretim raporu §10.13. |
| RF arızaları mevcut listelere de aktarılır | 05.10.2026 kullanıcı kararı: olay 1/7 kalıcı, 3 geçici; mevcut süre uint32_t olur. fault_log_t 2026-12-13'ten beri 16 B'tır; fider geçmişi libnvram bloğundadır (A06). head=tail boş kabul edilir; pending=100 bildirimi dolu halkayı ayırır. Üretim raporu §10.15. |
| Mevcut reset/retry altyapısı kullanılır | Modbus reset yanıtı için mevcut 1000 ms gecikmeli reset korunur. Kullanıcının 05.10.2026 R1 uygulama kararı RF için önceki iki retry seçimini güncellemiştir: komut bazlı doküman varsayılanları, timeout'ta aynı SEQ, izinli ERROR sonrası yeni SEQ ve tek ortak bütçe kullanılır. Yeni bağımsız katman eklenmez. Üretim raporu §9.18/§10.10. |
| IEC104 canlı veri zamanı RTU alım saatidir | 06.10.2026 kullanıcı geçici kararı: LIVE_DATA kabulünde yerel RTC bir kez saklanır; geçersiz RTC zaman IV=1 olur. Sorgu eski örneği yeniden zamanlandırmaz. Bu ayırıcı ölçüm zamanı değildir; BQ-15 teyidi beklenir. Kaynak olay zamanı ve NVRAM düzeni değişmez. |
| Modbus RF akımı ve iletişimi ayrıdır | 06.10.2026 kullanıcı kararı: mevcut anlık akım adresleri SCP kaynağını kullanır; eksik/eski/geçersiz akım NaN olur. RF alanı yalnız canlı veri tazeliğini gösterir. Geçersiz ölçüm güncel RF bağlantısını 0 yapmaz. Aynı FC03 RF alanları tek zaman örneği kullanır; adres/NVRAM düzeni değişmez. |
| RF enerji/yük ve ayrı kalite bloğu | 06.10.2026 kullanıcı kararı: doküman esas alınır, eski nominal gösterge adları korunmaz. Enerji/yük LIVE bit 0/1 kaynağıdır. Mevcut değer adresleri 0/1; 49500–49520 salt okunur faz kalite bloğunda bit 0 akım, bit 1 enerji, bit 2 yük geçerliliğidir. Eksik/eski örnek kalite=0; son Boolean korunur, hiç örnek yoksa 0 olur. Web/sunucu adres çakışmasını reddeder. NVRAM boyutu/sırası değişmez. Koruma nominal akımı ayrı anlamını korur. Üretim raporu §10.27. |
| Anlık arıza özetleri kaldırılır | 06.10.2026 kullanıcı kararı: arıza akımı/süresi/tipi canlı göstergeleri kaldırılır, geçici/kalıcı listeler kalır. NVRAM yuvaları reserved olur; kalan adresler korunur. Olay yük biti doğrudan saklanır; eski ters anlamlı liste sürümü 2 reddedilir, yeni fault schema 3'tür. Spontane/replay ilk liste kaydı IOA'larından kendi olay zamanıyla gönderilir; hazırlanan paket 06.10.2026 kullanıcı commit talebiyle onaylandı. |
| RF alarmı bildirilir; operatör web üzerinden onaylar | 26.10.2026 kullanıcı kararı: mevcut faz bazlı IEC104 TripFailed IOA ve Modbus trip_failed alanları kullanılır; alarm açılması/kapanması ELOG'a da yazılır. Kalıcı kayıt almak alarm mandalını temizlemez. Sonraki açık kullanıcı onayıyla yönetici web ekranına manuel onay eklenir. Onay bildirimi IOA 300000–300023 aralığına ayrılır; mantıksal satır/faz için 300000 + 3×satır + faz kullanılır, son üç adres ayrılmış kalır. Bildirim M_SP_TB_1 ve mevcut kalıcı replay yolunu kullanır; kullanıcı/kaynak/zaman ve ilgili olay bilgisi mevcut günlükte saklanır, NVRAM yerleşimi değişmez. Güncel LIVE yokken ikinci teyit gerekir; son LIVE=1 iken onay alarmı kapatmaz. IEC104 bildirimi veya çevrimdışı kalıcı kaydın otomatik onay sayılması BQ-16 ek sorusunda sorulur; olumlu yanıt gelmeden uygulanmaz. |
| RF reset kabulünde ek darbe ölçümü istenmez | 27.10.2026 kullanıcı kararı: C14 için osiloskopla süre ölçümü kabul kapısı değildir. Kaynak/host 100 ms ve sarma/bırakma kontrolü ile gerçek MH reset/yeniden kurulum/LIVE kanıtı kullanılır. Fiziksel darbe ölçüldüğü iddia edilmez. |
| Akü değişti komutu mevcut ELOG ile izlenir | 27.10.2026 kullanıcı talebi: komut kabulü ve bildirilen sonuç ELOG54 içinde zaman/SIRA/SONUC/iletim/DURUM ile saklanır. ACK uygulandı değildir; E7 sonucu ve b3 ayrı yorumlanır. Ardışık aynı rapor mevcut snapshot ile tekilleştirilir. Beş dakika son sorgusu operatörün result-get işlemi olarak kalır; otomatik sorgu veya yeniden0x05 gönderimi eklenmez. NVRAM/günlük geometrisi değişmez. |
| RF COMMIT ve bakım olayları mevcut ELOG kullanır | 27.10.2026 açık kullanıcı onayı: her COMMIT öncesinde RF_CFG_COMMIT (64), zaman/geçerlilik, satır/fider, group_id ve cfg_crc ile yazılır ve geri okunur. Doğrulama başarısızsa COMMIT gönderilmez; UNCERTAIN ve açık operatör işlemi gerekir. Bu iz APPLIED kanıtı değildir. MH/AY 143 alt kod 4–6 ve FRAM degraded, RF_MAINTENANCE (63) olarak mevcut halkaya yazılır. Bakım kaydı koruma işlemini engellemez. ELOG boyutu, sektörleri, NVRAM şeması ve 104 adresleri değişmez. |
| RF servis taşıması yarım işlem işareti taşır | 27.10.2026 kullanıcı onayı: mevcut envanter günlüğünün ayrılmış iki baytı kalıcı servis işareti için kullanılır. NVRAM boyutu/şeması değişmez. Yönetici terminali yalnız aynı fiderde boş ve hiç kullanılmamış hedefe, operatör beyanıyla taşıma başlatır. Normal Kaydet engeli korunur. Mevcut boşaltma, EPOCH bütçesi ve RF reset yolu kullanılır. İşaret yalnız 201/120, MH reset/yeniden kurulum, yeni kaynak LIVE ve 90 s koşullarıyla temizlenir. RTU restart'ında kanıt kaybolursa otomatik devam/temizleme yapılmaz; bakım gereği gösterilir. Kullanım ve test sınırları test/README.md içindedir. |
| RF web Kaydet onayı uygulamayı başlatır | 08.10.2026 kullanıcı kararı önceki K5 web ayrımını güncelledi. Tüm etkin fiderler `rf_apply` ile sırayla uygulanır; grup kimliği otomatik seçilir. Ayrı Uygula/Yalnız kaydet yoktur. Güncel kurallar uygulama planı 0.28'dir (doc/RF_SCP_MODEM_UYGULAMA_PLANI.md, yerel dosya, git dışı); doğrulama üretim raporu §10.36. 26.10.2026 R2.3 uyumluluk düzenlemesi: bilinen EUI'nin bölge/fider/fazını değiştiren normal Kaydet isteği, kayıt ve RF başlamadan 409 ile reddedilir. Aynı konuma kart değişimi korunur; atanmış kart taşıma, üreticinin §1.2 servis sırasıdır. Bu engel taşıma otomasyonu değildir. |
| Fider toplamı dizi kanıtıyla kesinleşir | 13.10.2026 kullanıcı talimatı: R2 ve v0.15'e uyulur. 1/7 için 1 s kuralı korunur; 142 kesişen faz dizi aralıklarıyla eşlenir. Aynı grupta 1/7 geçici toplamı kaldırır. Katılan AY'lerde T_Mem_Dead sonrası idle LIVE, sonraki pending=0 LIVE ve bunlardan sonra taze HEAD/boş halka gerekir. Web Pending/IsFinal ile kesinleşmemiş toplamı ayırır. Clock_quality 0/2 veya eksik kimlik/dizi kanıtı kesin toplam değildir; sayısal saat toleransı uydurulmaz. A/RAM kalıcılık kararı ve faz listeleri korunur. |
| Powerboard E1 ömür alanları RAM ve mevcut gösterim yolundadır | 27.10.2026 kullanıcı onayı: E1 ofset 39/41/43 için üç uint16_t ömür alanı decoder ve mevcut snapshot/status yoluna eklenir. Eski 39 baytlık mesajda ve 0xFFFF değerinde bilinmiyor gösterilir; geçerli sıfır korunur. Ömür alanları web ve terminalde gösterilir. NVRAM, 104/Modbus adresleri ve koruma davranışı değişmez. |
| Powerboard tüketicileri SCP kaynağını kullanır | 06.10.2026 kullanıcı kararı: 49200 tabanı korunarak 38 register yeni harita kurulur. Özet/alarm modeli system_status, web, Modbus ve shell kaynağıdır; eski I²C process başlatılmaz. Kaynaklar silinmez; GPIO power-panic ve kapalı BMS reader korunur. E5–E8 müşteri kontrolü shell ile bağlıdır; GEN/yankı/E1 ve komut sonucu ayrımı korunur. Ayarsız ayar/periyot ve E7 bitiş ayrımı BQ-12–14'tedir. Web/Modbus yazma arayüzü ayrıca ele alınır. Ayrıntılar modem uygulama planındadır (doc/RF_SCP_MODEM_UYGULAMA_PLANI.md, yerel dosya, git dışı). |
| PowerBoard ertelemeleri korunur | BMS Y8.4–Y8.7 yazılım düzeltmeleri tamamlandı; reader init hâlâ kapalıdır. Düzeltme etkinleştirme yetkisi değildir. Üretim raporu §9.31–§9.33. |
| GSM sabit ayarlar ve listener açılışı ayrılır | 10.10.2026 kullanıcı kararı: sabit web SCFG ve iki soketin SCFGEXT/SCFGEXT2 ayarları genel init'te kalır. İlk açılış ve reconnect, GSM listener süreçlerinden yürür. Dinamik IEC104 SCFG son başarılı timeout'u RAM'de tutar; değişmemiş değer atlanır, genel modem init tamamlandığında cache geçersiz sayılır. Ayrı Flash alanı yoktur. Üretim raporu §10.59. |

Diğer geçilen/ertelenen bulguların güncel kapsamı üretim raporundadır.
11.10.2026 kullanıcı kararı: Eski GSM init soket açılış fonksiyonları ve
dispatcher dalları silinmez. Dinamik SCFG ve soket açılış adımları init
vektöründe yorum satırı olarak korunur; yalnız vektör değişikliğiyle yeniden
etkinleştirilebilir. Init'te açılmış listener ikinci kez açılmaz.
Eski erteleme ile sonraki açık kullanıcı kararı çelişirse son karar
esas alınmalıdır. Erteleme üretim kabulü veya düzeltme sayılmamalıdır.
ARM CI/Docker ve ertelenen dokümantasyon işleri kendi başına bu görevle
yeniden açılmış sayılmamalıdır.

## A10. Dil ve proje stili

Mevcut depo tercihi: C11 / Embedded C++20; varsayılan C.
Yeni kod: Allman braces, 4 boşluk, LF, tab yok;
karşılaştırmada değişken/fonksiyon solda, sabit sağda; unsigned sabitlerde U;
sonsuz döngüde for (;;). g_/s_/p_ kullanılmaz.
26.10.2026 kullanıcı kararıyla satır bölme eşiği 120 sütundur; eski 80 sütun
zorunluluğu kaldırılmıştır. Yalnız çok uzun ifadeler bölünmelidir. Devam
satırları satır başına göre ek girintiyle değil, ilk argümanın veya devam
eden ifadenin başlangıcıyla hizalanmalıdır.
Yeni C++ üye adlarında da açıklayıcı snake_case tercih edilir;
harici API ve mevcut sınıfların isimleri topluca değiştirilmez.

Fonksiyonlar en fazla 8 parametre almalıdır. Bu sınır, görev kapsamı
dışındaki kodu yeniden düzenlemek için gerekçe yapılmamalıdır.
Modüle özel fonksiyonlar `static` olmalıdır. Include sırası modülün kendi
header'ı, proje, HAL ve standart kütüphane header'ları şeklinde olmalıdır.
Yeni kaynak sonunda /*** end of file ***/ bulunur.
Header'da gerçek dosya adı, oluşturma tarihi ve kısa sorumluluk
yazılır. Yeni veya düzenlenen C/C++ dosya header'ında
`Author: Fatih Ozcan`, hemen sonraki hizalı satırda
`fatihozcan@gmail.com` kullanılmalıdır. Bu projeye özgü author kararı
başka projeye taşınmamalıdır.
Paketin çalıştırılabilir örnekleri yalnızca host doğrulamasıdır.

Üretim hata API'sinde proje status_t sözleşmesi korunur; errno
kullanılmaz. Standart main ve harici API türleri istisnadır.
Yeni modülün sözleşmesi G03 kapsamında değerlendirilir.

Uyarı hedefi: -Wall -Wextra -Werror -Wshadow -Wconversion
-Wdouble-promotion -Wformat=2. Mevcut build'in bu hedefi sağladığı
henüz kanıtlanmadı. C++ hedefinde -fno-exceptions -fno-rtti;
-fno-threadsafe-statics koşulu CP02'de tanımlıdır.

## A11. Gerçek doğrulama yolları

Aşağıdaki merkezi girişler depo kökünden kullanılır. Ayrıntılı kurulum,
modül seçimi ve test kapsamı [test/README.md](../test/README.md) içindedir.

| Modül | Komut |
|---|---|
| Tüm host testleri | ruby test/run_all.rb |
| Ceedling birim/senaryo testleri | ruby test/run_all.rb unit |
| Mevcut integration paketleri | ruby test/run_all.rb integration |
| Tek modül/senaryo | test/ içinde ceedling test:test_bms_reader_scenario gibi gerçek target |
| ARM Release | Toolchain PATH ayarından sonra make -C Release -j8 main-build |

Testler merkezi test/<modül>/ altında tutulur. Donanım testi, yükleme
ve debug için [.agents hardware-test](../.agents/skills/hardware-test/SKILL.md)
ve onun yönlendirdiği rehber okunmalıdır. Yalnız firmware derleme
talebi, cihaza yükleme/reset yetkisi sayılmamalıdır.
Host test geçişi hedef warning-free veya fiziksel kabul kanıtı değildir.

| Kapı | Durum |
|---|---|
| Paket yapısı ve örnekler | [DOGRULAMA.md](DOGRULAMA.md) |
| ARM build ve araç | Release derlendi; GCC 14.3.rel1 yolu ve komut donanım rehberinde. Debug tam build kabulü ayrıca doğrulanmalıdır. |
| Statik analiz / seçili kurallar | AÇIK: araç/konfigürasyon/sapmalar |
| ISR koruma ve süre | İlgili modülde kaynak/assembly incelenir; fiziksel gecikme ölçümü ayrı kanıttır. BMS için üretim raporu §9.33. |
| Boot/update/Flash güç kesintisi | AÇIK: bench ve kabul ölçütü |

## A12. Açık konular ve sonraki işlem

| ID | Konu | Bloke ettiği iş / gereken bilgi |
|---|---|---|
| A-01 | Debug tam build ve hedef kabulü | Release/host sonucu bütün konfigürasyonlara genellenmez |
| A-02 | Güvenli çıkışlar/tepki süresi | Emniyet davranışı; H-02 gerekli |
| A-03 | ISR/DMA sahipliği ve kaynak bütçeleri | İlgili concurrency değişikliği |
| A-04 | Contiki ARM port dalı | Platform değiştirme; ayrı inceleme |
| A-05 | Saha/NVRAM migration ve update politikası | Bu sürüm için kapandı (2026-12-14): sahada cihaz yok; blok sürümü, AUTH ve `FAULT_LOG_VERSION` kuralları A06'dadır. Saha cihazı olunca yeniden açılır |

İlk soru, yürütülecek işe göre en kritik açık için seçilir.
Bu paketin oluşturulması bu kararların kabulü sayılmaz.

## A13. Değişiklik geçmişi

| Tarih | Sürüm | Etkilenen bölüm |
|---|---|---|
| 2026-09-14 | 1.0.0 | Mevcut kaynaklarla ilk doldurma; açık kararların ayrılması |
| 2026-10-04 | 1.1.0 | A06/A08–A11: güncel ABI, kullanıcı kararları, author ve merkezi test girişleri |
| 2026-10-08 | 1.2.0 | A09.1: RF web Kaydet onayı ve tüm etkin fiderlerin sıralı uygulaması |
| 2026-10-10 | 1.3.0 | A09.1: GSM sabit ayarları genel init'te, soket açılışları listener'da ve dinamik SCFG RAM önbelleği |
| 2026-10-11 | 1.4.0 | A09.1: Eski GSM init fonksiyonları ve dispatcher korunur; yalnız vektör adımları kapatılır |
| 2026-10-23 | 1.5.0 | A09.1: Bağımsız JSON kabul aşaması; A10: kullanıcı kararıyla klasik karşılaştırmalar |
| 2026-10-26 | 1.6.0 | A09.1: Alarmın IEC104/Modbus/ELOG bildirimi ve üretici yanıtını bekleyen otomatik onay önerisi |
| 2026-10-27 | 1.7.0 | A09.1: Kullanıcı onaylı manuel yönetici web onayı ve 300000–300023 adres tahsisi |
| 2026-10-27 | 1.8.0 | A09.1: Kullanıcı onaylı kalıcı servis işareti, aynı fider taşıma sırası ve yarıda kalma sınırı |
| 2026-10-27 | 1.9.0 | A09.1: Açık kullanıcı onaylı COMMIT kalıcı iz/geri okuma engeli ve RF bakım ELOG kayıtları |
| 2026-10-27 | 1.10.0 | A09.1: Kullanıcı onaylı E1 üç akü ömrü alanı ve eski mesaj/bilinmiyor gösterimi |
| 2026-10-27 | 1.11.0 | A09.1: Kullanıcı kararıyla ek RF reset darbe ölçümü kabul kapısından çıkarıldı |
| 2026-10-27 | 1.12.0 | A09.1: Akü değişti komutunun kabul/sonuç ELOG izi; manuel sonuç sorgusu korunur. |
| 2026-10-31 | 1.13.0 | A09.1: stats dört sektör/68 bayt sürüm 2; RTC ve stack geçmişi, eski sayaçlar taşınmaz. |
| 2026-12-14 | 1.14.0 | A08: protokol kapsamı ve sadelik ilkesi; A08.1: IEC104 röle komutları, ACT_TERM, DEACT ve standart uyum tablosu |
| 2026-12-14 | 1.15.0 | A06: RF STORE kayıt sırası, EventStoreWaiting, MH kapasite sınırı, çift kayıt ve FAULT_LOG_VERSION kuralı |
| 2026-12-14 | 1.16.0 | A06.1: AT25SF321B datasheet değerleri, Flash ömür bütçesi, kullanım varsayımları, bilinen riskler ve cihaz ölçüm planı |
| 2026-12-14 | 1.17.0 | A06: AUTH sürümünün PBKDF2 tur sayısına bağlılığı, kalıcı log ayarlarının yükleme ve kayıt sözleşmesi; A06.1 fabrika ayarı ve SPI hatası düzeltmeleri |
| 2026-12-14 | 1.18.0 | A06: NVRAM blok teşhis kaydı (ELOG kod 45) ve kayıt politikası |
| 2026-12-14 | 1.19.0 | A06.1: `4b58d5a` cihaz kabul sonuçları (açılış, kayıt süreleri, kalıcılık, NRST kesinti taraması) ve tezgâh bekleyen maddeler |
