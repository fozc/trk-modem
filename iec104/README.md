# IEC 104

IEC 60870-5-104 kontrol edilen istasyon (slave) kütüphanesi. Tek TCP bağlantısını ve tek yürütme bağlamını destekler; yığın bellek (heap) kullanmaz. Kullanıcı verisi saklamaz: kuyruk, kalıcı bellek ve teslim politikası uygulamanındır.

Alım, APCI, oturum, zamanlayıcılar ve port sözleşmesi akış ve zaman diyagramlarıyla yazılım tasarım belgesinde anlatılır. [IEC 104 yazılım tasarımı](IEC104_YAZILIM_TASARIMI.md)

Yeni veri noktası, izleme tipi, komut tipi veya kalıcı kayıt türü eklerken izlenecek adımlar ayrı rehberdedir. [Yeni veri türü ekleme](YENI_VERI_TURU_EKLEME.md)

## Hızlı başlangıç

1. `iec104/` altındaki `.c` ve `.h` dosyaları projeye eklenir (`examples/` hariç). Dış bağımlılık yalnız C11 standart başlıklarıdır (`string.h`, `stdint.h`, `stddef.h`, `stdbool.h`).
2. İki zorunlu port yazılır:

   ```c
   bool     iec104_send_frame(const uint8_t *frame, size_t frame_len);   /* APDU'yu TCP soketine verir */
   uint32_t iec104_get_uptime_ms(void);                                  /* geri gitmeyen milisaniye sayacı */
   ```

3. Kütüphane bir kez kurulur, TCP bağlantısı kurulunca oturum açılır, gelen baytlar verilir ve ana döngüde `poll` çağrılır:

   ```c
   iec104_init(&config);                 /* açılışta bir kez */
   iec104_open();                        /* TCP bağlantısı kuruldu */
   iec104_receive(data, length);         /* soketten gelen baytlar */
   iec104_poll();                        /* ana döngü */
   iec104_close();                       /* TCP bağlantısı koptu */
   ```

4. Veri gönderilir. Zaman etiketini uygulama verir.

   ```c
   const iec104_m_sp_na_1_t door = { .ioa = 1001U, .value = true };

   iec104_send_result_t result = iec104_send_m_sp_na_1(IEC104_FRAME_COT_SPONTANEOUS, &door, 1U);
   ```

Derlenen en küçük örnek: [examples/minimal.c](examples/minimal.c). Komut, saat ayarı, genel sorgu, çoklu gönderim, pencere dolması ve onaya bağlı kayıt teslimi: [examples/application.c](examples/application.c). İkisi de `test/integration/iec104_examples` adımıyla modem kaynakları olmadan derlenir ve çalıştırılır.

## Gönderim sonucu

Dört gönderim işlevi (`iec104_send_m_sp_na_1()`, `iec104_send_m_sp_tb_1()`, `iec104_send_m_me_nc_1()`, `iec104_send_m_me_tf_1()`) tekli ve çoklu gönderimi aynı çağrıyla yapar; dizi gerekirse birden fazla I çerçevesine bölünür. Sonuç `iec104_send_result_t` yapısıdır.

| `status` | Anlamı | Uygulama ne yapar |
|---|---|---|
| `IEC104_SEND_OK` | Bütün nesneler TX'e verildi. | Onay gerekiyorsa `iec104_track_ack()` çağırır. |
| `IEC104_SEND_BUSY` | Bağlantı yok, sorgu sürüyor, pencere dolu veya taşıma reddetti. | Sonra `&objects[sent]` adresinden sürdürür. |
| `IEC104_SEND_INVALID` | `objects[sent]` kodlanamıyor veya çağrı geçersiz. Yeniden denemek sonucu değiştirmez. | Nesneyi atlar (`sent + 1`) veya gönderimi bırakır. |

`sent` yalnız TX'e kabul edilen nesneleri sayar. SCADA onayı ayrıdır: `iec104_track_ack()` o ana kadar gönderilen çerçevelerin onayını izlemeye başlar, `iec104_is_tracked_ack_received()` sonucu verir. Onay izlemesi yalnız `IEC104_SEND_OK` sonucundan sonra başlatılmalıdır. Nesne sayısı 0 ise sonuç bağlantı durumuna bakılmadan `OK` ve `sent = 0` olur.

STOPDT oturumu kapatmaz: gönderilmiş çerçevenin onayı STOPDT sırasında da gelebilir. Onayı beklenen veriyi yeniden gönderme kararı `iec104_is_link_active()` sonucuna değil oturumun kapanışına bağlanmalıdır: kütüphane oturumu kapatınca `IEC104_PORT_EVENT_CLOSED` bildirir; TCP bağlantısı koparsa uygulama `iec104_close()` çağırır ve durumunu kendisi siler ([examples/application.c](examples/application.c)).

## İsteğe bağlı özellikler

Komut, saat ayarı, sorgu ve olay bildirimi `iec104_port.h` içindeki isteğe bağlı portlarla eklenir. Varsayılan tanımlar `iec104_port.c` dosyasındadır ve hiçbir komutu, IOA'yı ve sorguyu desteklemez.

| Özellik | Yazılacak portlar |
|---|---|
| Komut tipini açmak | `iec104_is_type_supported()` |
| Tek komut (`C_SC_NA_1`) | `iec104_is_c_sc_na_1_supported()`, `iec104_execute_c_sc_na_1()` |
| Saat eşitleme (`C_CS_NA_1`) | `iec104_set_clock()` |
| Genel ve grup sorgusu (`C_IC_NA_1`) | `iec104_is_interrogation_supported()`, `iec104_get_interrogation_data()` |
| Reset (`C_RP_NA_1`) | `iec104_is_c_rp_na_1_supported()`, `iec104_handle_event()` |
| Çok kümeli yayın | `iec104_get_publish_data()` ve `iec104_publish()` |

Zayıf (weak) tanımı destekleyen derleyicide (ELF hedefleri) `iec104_port.c` derlemede kalır; uygulama yalnız gereken portu aynı adla yazar. Desteklemeyen derleyicide iki tanım çakışır: `iec104_port.c` projeye kopyalanıp düzenlenir ve kütüphanedeki derlenmez.

## Log

Kütüphane yalnız `iec104_log.h` içindeki makrolarla loglar. Varsayılanda loglar kapalıdır ve derlemeden tamamen kalkar. Log almak için include yoluna `iec104_log_config.h` adında bir başlık konur:

```c
#include <stdio.h>
#define IEC104_LOG(...)    (void)printf(__VA_ARGS__)
```

Uyarı ve hata düzeyleri ayrılmak istenirse `IEC104_LOG_WARN(...)` ve `IEC104_LOG_ERR(...)` de tanımlanır. Başlık `__has_include` ile aranır; bu operatörü tanımayan derleyicide `IEC104_LOG_CONFIG` derleme tanımı verilir.
