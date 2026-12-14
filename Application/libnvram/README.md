# nvram kütüphanesi

Bir ayar yapısını Flash'ta iki kopya (A/B) olarak saklar. Kayıt sırasında
enerji kesilirse son geçerli kopya korunur. Heap ve statik çalışma tamponu
kullanmaz; donanıma yalnız `nvram_port_t` üzerinden erişir.

Dosyalar:

| Dosya | İçerik |
|---|---|
| `nvram.h` | Blok tanımı, sonuç kodları ve dört public işlev |
| `nvram_port.h` | Bellek erişimi için port tanımı |
| `nvram.c` | Uygulama |

Ana depo: `github.com/fozc/libnvram` (`8d04b15`). Bu dizindeki kaynaklar
oradaki `src/` dosyalarının birebir kopyasıdır; değişiklik önce ana depoda
yapılır. Ana depo şekilli anlatım, örnek uygulama ve testleri içerir.

Tek dış bağımlılık `crc32.h` / `crc32.c` dosyasıdır (`Application/libs/`).
Host testleri `test/libnvram/test_nvram.c` içindedir.

## Kullanım

Projede bir bellek için bir port, her ayar yapısı için bir blok tanımlanır.

### 1. Port

```c
static bool port_read(uint32_t addr, void *buffer, size_t len)
{
    return flash_read(addr, buffer, len) == STATUS_OK;
}

static bool port_program(uint32_t addr, const void *buffer, size_t len)
{
    return flash_write(addr, buffer, len) == STATUS_OK;
}

static bool port_erase(uint32_t addr)
{
    return flash_erase_sector(addr) == STATUS_OK;
}

const nvram_port_t flash_port =
{
    .read         = port_read,
    .program      = port_program,
    .erase        = port_erase,
    .erase_size   = 4096U,
    .program_size = 256U,
    .write_align  = 1U,
};
```

Port işlevleri işlem bitene kadar bekler (blocking). Silinmiş bellek `0xFF`
okunmalıdır.

- `program` çağrısı `program_size` sınırını geçmez; adres ve uzunluk
  `write_align` katıdır.
- `write_align` değeri 1, 2, 4, 8 veya 16 olabilir. Bir yazma birimi iki kez
  programlanmaz.

### 2. Blok

```c
static settings_t settings;

static const settings_t defaults =
{
    .baud_rate   = 9600U,
    .device_addr = 1U,
};

static nvram_t block =
{
    .id         = 1U,
    .version    = 1U,
    .data       = &settings,
    .defaults   = &defaults,
    .size       = sizeof(settings),
    .flash_addr = SETTINGS_FLASH_ADDR,
    .slot_size  = 4096U,
    .port       = &flash_port,
};
```

- `id` aynı Flash'taki bloklar arasında tekildir ve 0 olamaz.
- `flash_addr` ve `slot_size` `erase_size` katıdır. B kopyası
  `flash_addr + slot_size` adresindedir; bloğa toplam `2 * slot_size`
  ayrılır.
- `slot_size` yapının büyümesine yer bırakacak biçimde elle seçilir. Veri
  `slot_size - NVRAM_MAX_OVERHEAD` baytı geçerse işlev `NVRAM_ERR_PARAM`
  döndürür ve Flash'a dokunmaz. Sahadaki bir bloğun `flash_addr` ve
  `slot_size` değerleri değiştirilmez.
- Yapının düzeni değişince `version` artırılır.
- Blok nesnesindeki diğer alanlar kütüphaneye aittir.

### 3. Yükleme, kayıt, varsayılanlar

```c
nvram_result_t result = nvram_load(&block);

settings_t candidate = settings;
candidate.baud_rate = 19200U;
result = nvram_save(&block, &candidate);

result = nvram_restore_defaults(&block);
```

`nvram_save()` adayı önce iki kopyaya yazar ve doğrular, ancak bundan
sonra RAM görüntüsüne kopyalar. Başarısız kayıtta RAM ve Flash'taki geçerli
kopya eski değerde kalır.

## Sonuçlar

| Sonuç | Anlamı | RAM | Sonraki kayıt |
|---|---|---|---|
| `NVRAM_OK` | Veri Flash'ta kalıcı | Flash'taki veri | Serbest |
| `NVRAM_DEFAULTS_LOADED` | İki kopya da boş (ilk açılış) | Varsayılanlar | Serbest |
| `NVRAM_ERR_CORRUPT` | Geçerli kayıt yok, bozuk kayıt var | Varsayılanlar | Serbest |
| `NVRAM_ERR_VERSION` | En yeni kayıt başka sürümde; Flash'ta korunur | Varsayılanlar | Yalnız `nvram_restore_defaults()` |
| `NVRAM_ERR_READ` | Bir kopya okunamadı | Okunabilen kopya veya varsayılanlar | Yeniden `nvram_load()` gerekir |
| `NVRAM_ERR_UNCERTAIN` | İlk kopyanın commit alanı geri okunamadı veya beklenen değer okunmadı | Değişmez | Yeniden `nvram_load()` gerekir |
| `NVRAM_ERR_WRITE` | İlk kopya commit yazılmadan önce silinemedi, yazılamadı veya doğrulanamadı | Değişmez | Serbest |
| `NVRAM_ERR_LOCKED` | Yükleme yapılmadı veya önceki sonuç kaydı engelliyor | Değişmez | Kilit sürer |
| `NVRAM_ERR_PARAM` | Yapılandırma veya parametre hatası; Flash'a erişilmedi | Tanımsız (load) / değişmez | — |

Açılış ve boş Flash'ta kütüphane Flash'a yazmaz. Varsayılanları kalıcı
yapmak uygulamanın kararıdır.

Sürüm uyuşmazlığında eski veri otomatik silinmez. Eski firmware'e dönülürse
yeni sürümün kaydı geri okunabilir. Uygulama eski veriyi bilinçli olarak
silmek isterse `nvram_restore_defaults()` çağırır.

`nvram_can_save()` Flash'a erişmeden `nvram_save()` çağrısının kilit
nedeniyle reddedilip reddedilmeyeceğini söyler. Başka bir kaydı bu bloğun
kaydına bağlayan uygulama, o kaydı yazmadan önce bu sorguyu kullanır. `true`
sonucu kaydın başarılı olacağını garanti etmez.

`nvram_get_health()` yedek kopyanın durumunu verir: `REDUNDANT`,
`SINGLE_COPY`, `NOT_PERSISTED` veya yüklenmemiş blokta `UNKNOWN`.
`SINGLE_COPY` durumunda sonraki kayıt yedeği onarır.

## Sınırlar

- Silme işlemi zorunlu olan NOR Flash için tasarlanmıştır. EEPROM ve FRAM
  desteklenmez.
- Kütüphane thread-safe değildir. Aynı bloğa erişim tek bağlamdan yapılır
  veya çağıran taraf korur. ISR içinden çağrılmaz.
- Enerji kesintisi testleri kesintiyi port çağrıları arasında ve yarım
  kalan silme veya programlama içinde uygular. Yarım kalan hücrelerin
  davranışı bir hata modelidir; hedef donanımda ayrıca doğrulanmalıdır.
- Açılışta bir kez geçerli okunan commit güvenilir, bir kez yanlış okunan
  commit geçersiz sayılır. İki bağımsız arızanın üst üste geldiği üç durumda
  doğrulanmış veri yerine varsayılanlar veya daha eski veri yüklenebilir.
  Durumlar ana deponun README'sindeki "Garantinin sınırları" bölümündedir ve
  testlerde atlanan açık bulgu olarak durur.
