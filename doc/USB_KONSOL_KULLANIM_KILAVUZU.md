# VESSRON RM610 Radio Modem

**USB Servis Konsolu Kılavuzu**

İlk kurulum, yapılandırma ve komut referansı

**Sürüm 1.1 · 29 Kasım 2026**

## Bu kılavuz hakkında

Bu kılavuz, VESSRON RM610 Radio Modem’i devreye alan ve günlük saha
kontrollerini yapan kullanıcılar içindir. USB servis konsolundan mobil
bağlantıyı yapılandırma, yönetici hesabıyla giriş yapma, yönetici parolasını
değiştirme, cihaz durumunu okuma ve günlükleri inceleme adımlarını açıklar.

[**Hızlı başlangıç**](#hızlı-başlangıç) · [**Hızlı başvuru**](#hızlı-başvuru) · [**Komut referansı**](#komut-referansı)

<!-- pagebreak -->

## Hızlı başlangıç

VESSRON RM610 Radio Modem’in ilk kurulumu için mobil veri hizmeti açık bir SIM ve operatörün bu hat için verdiği
APN gerekir. Operatör APN kimlik doğrulaması istiyorsa kullanıcı adı ve parola
da gerekir. Cihaz saati, kayıt ve olay zamanlarının doğru olması için ayrıca
kontrol edilir.

1. **Bağlanın ve önceki ayarları not edin.** Yerel USB konsolunu **230400 baud, 8N1** ile açın. Boş Enter ile konsol istemini görün. **`config show`** ile kayıtlı APN ve kullanıcı adını not edin. Bir APN parolası kayıtlıysa maskeli görünür. Değiştirmeden önce eski parolanın yetkili kaynaktan geri alınabildiğini kontrol edin.
2. **SIM’i kontrol edin.** **`gsm status`** çıktısında `SIM` alanına bakın. `READY` beklenir. `PIN` görünüyorsa SIM’in güç verildiğinde PIN istemeyecek şekilde hazırlanması gerekir. `PUK` görünüyorsa operatörün SIM kurtarma işlemini kullanın. **`config set sim-pin <sim_pin>`** dört haneli değeri saklar. VESSRON RM610 Radio Modem’de otomatik SIM PIN girişi kapalıdır.
3. **Yönetici olarak giriş yapın.** **`su admin`** yazın. `Password:` isteminde size verilen parolayı girin. **`whoami`** çıktısı `root` olmalıdır. Parolayı değiştirmek için [**`passwd admin`**](#passwd) kullanın. Değişiklikten sonra yeni parolayla tekrar giriş yapın.
4. **Gerekiyorsa GSM ayarlarını değiştirin.** **`config set apn <apn>`** ile operatörün APN’sini kaydedin. Hat kimlik doğrulaması istiyorsa **`config set apn-user <kullanıcı_adı>`** ve **`config set apn-password`** kullanın. Modem, APN kullanıcı adı ve parolası birlikte doluysa ikisini de kullanır. Kimlik doğrulaması istemeyen hatta önceki kullanıcı adı kayıtlıysa **`config set apn-user`** ile temizleyin.
5. **Kaydı ve bağlantıyı doğrulayın.** Değişiklikten sonra `Saved.` yanıtını ve **`config show`** çıktısındaki alanı kontrol edin. GSM ayarları modem yeniden başlatıldığında devreye girer. Hemen uygulamak gerekirse uygun zamanda [**`reset`**](#reset) kullanın. Sonra **`gsm status`** çıktısında `SIM: READY`, `GPRS: ATTACHED` ve atanmış bir `IP` adresi arayın. İşiniz bitince **`exit`** ile yönetici yetkisini bırakın.

> **Uyarı:** `reset` mevcut bağlantıları keser. Ayarlar zaten doğruysa GSM yapılandırmasını yeniden yazmanız gerekmez.

**Saat kontrolü** · **`config show`** ile `RTC valid` ve `time` alanlarını
okuyun. Gerekirse **`config set time <tarih> <saat>`** ile UTC saati girin.
NTP (ağ üzerinden saat eşitleme) kullanılacaksa sunucu ve port ayarları için
[**`config`**](#config) bölümüne bakın.

**Ayrıntılar** · [Konsola bağlanma](#konsola-bağlanma) · [APN](#config-set-apn) · [APN parolası](#config-set-apn-password) · [GSM durumu](#gsm)

<!-- pagebreak -->

## Notasyon

| Yazım | Anlamı |
| --- | --- |
| `config set apn` | Komut ve sabit sözcükler gösterildiği gibi yazılır. |
| `<parametre>` | Zorunlu parametre. |
| `[parametre]` | İsteğe bağlı parametre veya sözcük. |
| `a \| b` | Seçeneklerden birini girin. |
| `...` | Sözdiziminde tekrarlanabilir öğe. Oturumda tek başına bir satırdaysa gösterilmeyen çıktı. |

Oturum örneklerinde `>` işareti komut girdiğiniz satırı gösterir. Komutun
başına bu işareti yazmayın. Cihaz yanıtları ayrı satırlarda gösterilir.
Boş Enter ile konsol istemi görünür. Komut adları büyük/küçük harfe duyarlıdır.
Boşluk ve sekme parametreleri ayırır. Tırnaklar birden çok sözcüğü tek
parametreye dönüştürmez. Konsol en fazla 126 bayt komut metni ve komut adı
dahil en fazla 8 sözcük işleyebilir. Kılavuzdaki oturum satırları en fazla
80 karakterdir.

**Cihazdan alınan örnek** etiketi, test cihazının konsol çıktısından alınan
bölümleri gösterir. Kimlik ve bağlantı bilgileri `[maskelendi]` olarak gösterilir.
**Uygulama örneği** etiketi ise örnek değerlerle verilen kullanım adımlarını gösterir.

Parametre tablolarındaki **Varsayılan**, parametre yazılmadığında komutun
kullandığı değerdir. Cihazın fabrika ayarı veya mevcut kayıtlı değer bundan
farklı olabilir. Mevcut yapılandırmayı **`config show`** ile okuyun.

## Konsola bağlanma

1. Kartın USB-seri köprüsünün açtığı COM portunu **230400 baud, 8N1** ile açın.
2. Satır sonu için **CR** veya **CRLF** seçin. Parola girmeden önce terminalin yerel yankısını (local echo) kapatın. Boş Enter ile konsol istemini görün.
3. **`help`** ile kayıtlı komutları listeleyin. Komut yardımı için **`help config`** veya **`config help`** yazın.
4. Yönetici yetkisi gereken bir komuttan önce **`su admin`** yazıp parola istemini yanıtlayın. **`whoami`** ile **`root`** sonucunu doğrulayın. İşiniz bitince **`exit`** yazın.

**Web terminali.** Web arayüzünden komut göndermek için yönetici olarak giriş
yapın. Web arayüzünde hesap parolasını değiştirmek için **Cihaz yönetimi → Parola
değiştir** ekranını kullanın. APN parolasının gizli girişi USB konsolunda
çalışır. Çıktıda `[TRUNCATED]` görürseniz daha küçük bir kayıt sayfası isteyin.
Gecikmeli sonuçlarda komutun kendi durum sorgusunu kullanın.

## Hızlı başvuru

| Komut | Özet | Bölüm |
| --- | --- | --- |
| [**`help`**](#help) | Komut listesini ve yardımı gösterir. | Konsol |
| [**`su`**](#su) | Yönetici yetkisi açar. | Konsol |
| [**`passwd`**](#passwd) | Yönetici parolasını değiştirir. | Konsol |
| [**`whoami`**](#whoami) | Geçerli yetkiyi gösterir. | Konsol |
| [**`exit`**](#exit) | Kullanıcı düzeyine döner. | Konsol |
| [**`info`**](#info) | Çalışma süresini gösterir. | Konsol |
| [**`reset`**](#reset) | Uygulamayı çalıştıran cihazı yeniden başlatır. | Konsol |
| [**`config`**](#config) | Saat, SIM, GSM ve NTP ayarlarını gösterir veya değiştirir. | Yapılandırma |
| [**`config set apn`**](#config-set-apn) | APN’yi kaydeder veya temizler. | Yapılandırma |
| [**`config set apn-password`**](#config-set-apn-password) | APN parolasını yerel konsolda gizli alır. | Yapılandırma |
| [**`gsm`**](#gsm) | Modemi, ağı ve GSM günlük düzeyini gösterir. | GSM |
| [**`rf`**](#rf) | RF hub, envanter ve canlı veriyi yönetir. | RF |
| [**`rf move`**](#rf-move) | Aynı fiderde servis taşımasını izler veya başlatır. | RF |
| [**`rf cfg-state`**](#rf-yapılandırması) | Yerel yapılandırma grubu sonucunu gösterir. | RF |
| [**`pwrboard`**](#pwrboard) | Güç kartı telemetrisini, ayarlarını ve işlemlerini gösterir. | Güç kartı |
| [**`relay`**](#relay) | İki rölenin hedef durumunu gösterir veya değiştirir. | Saha |
| [**`cslog`**](#cslog) | Arka plan konsol günlüğünü açar veya kapatır. | Günlük |
| [**`log`**](#log) | Modül günlük düzeylerini yönetir. | Günlük |
| [**`stats`**](#stats) | Sayaç ve geçmiş kayıtları okur. | Günlük |
| [**`elog`**](#elog) | Uygulama hata günlüğünü yönetir. | Günlük |
| [**`fltlog`**](#fltlog) | Fider arıza günlüklerini yönetir. | Günlük |
| [**`iec104elog`**](#iec104elog-ve-iec104log) / [**`iec104log`**](#iec104elog-ve-iec104log) | IEC 104 tanı günlüğünü yönetir. | Günlük |
| [**`iec104evtlog`**](#iec104evtlog) | IEC 104 olay günlüğünü yönetir. | Günlük |

<!-- pagebreak -->

# Komut referansı

**Konsol ve yetki**

## `help`

Kayıtlı komutları listeler veya seçtiğiniz komutun kullanımını gösterir.

**Sözdizimi**

```text
help [komut]
<komut> help
<komut> -h
<komut> --help
<komut> ?
```

**Açıklama** · Parametresiz çağrı kayıtlı komut listesini verir. Bir komut adı
belirtirseniz o komutun açıklamasını verir. Komuttan sonraki yardım işaretleri
komutu çalıştırmadan yardımını gösterir.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `komut` | Metin | Hayır | Tümü | Kayıtlı ana komut adı. |

**Örnekler**

**Cihazdan alınan örnek** · Yapılandırma yardımından sahada kullanılan komutlar.

```console
> help config
...
	config show
...
	config set time <YYYY-MM-DD> <HH:MM:SS>
	config set apn|apn-user [value] (max 15; omitted clears)
...
```

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Unknown command: <komut>` | Seçilen ad kayıtlı değil. | `help` listesini kontrol edin. |
| `Usage: help [command]` | Birden fazla parametre verildi. | Tek komut adı girin. |

**İlgili komutlar** · **`whoami`**, **`config`**

<!-- pagebreak -->

## `su`

Konsol oturumuna yönetici yetkisi verir.

**Sözdizimi**

```text
su admin
```

**Açıklama** · `su admin` yazıp Enter’a basın. `Password:` istemi
geldiğinde mevcut parolanızı girip Enter’a basın. Konsol parola karakterlerini
göstermez.

**Ön koşul** · Terminalin yerel yankısını (local echo) kapatın.

**Örnekler**

**Cihazdan alınan örnek** · Gizli parola girişinden sonra cihaz başarı
mesajını gösterir. Ardından yetkiyi sorgulayın.

```console
> su admin
Password: Authentication successful
> whoami
root
```

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Authentication failed` | Parola kabul edilmedi. | **`su admin`** komutunu yeniden çalıştırın ve mevcut parolayı istemde girin. |

**İlgili komutlar** · **`passwd`**, **`whoami`**, **`exit`**

<!-- pagebreak -->

## `passwd`

Yönetici hesabının parolasını değiştirir.

**Sözdizimi**

```text
passwd admin
```

**Açıklama** · Komutu çalıştırdıktan sonra her istemi yanıtlayıp Enter’a basın.
Yeni parola en az 1, en fazla 63 bayt olmalıdır. Parolada sekme ve diğer
kontrol karakterlerini kullanmayın. Parola kaydedildiğinde yeni parola USB
konsolu ve web girişinde geçerli olur.

**Ön koşul** · Yerel USB konsolunda **`su admin`** ile oturum açın. Terminalin
yerel yankısını kapatın.

**Örnekler**

**Uygulama örneği** · Yönetici olarak giriş yaptıktan sonra parola
değiştirmeyi başlatın.

```console
> passwd admin
Current password:
```

| İstem | Girilecek değer |
| --- | --- |
| `Current password:` | Mevcut yönetici parolanız. |
| `New password:` | Yeni yönetici parolanız. |
| `Repeat new password:` | Yeni parolanızın tekrarı. |

**Doğrulama** · `Password changed` mesajını bekleyin. Cihaz önceki
yönetici oturumunu sonlandırır. **`su admin`** ile yeni parolanızı girin
ve **`whoami`** çıktısında `root` göründüğünü doğrulayın.

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Authentication failed` | Mevcut parola doğrulanamadı. | Komutu yeniden çalıştırıp mevcut parolayı girin. |
| `Password change failed` | Yeni parola geçersiz, tekrar girişleri farklı veya kayıt başarısız. | Parolayı iki kez aynı girin. Yeni parola boş olamaz ve en fazla 63 bayttır. |

**İlgili komutlar** · **`su`**, **`whoami`**

<!-- pagebreak -->

## `whoami`

Konsol oturumunun geçerli yetki düzeyini gösterir.

**Sözdizimi**

```text
whoami
```

**Açıklama** · `root` yönetici, `user` normal kullanıcı düzeyini gösterir.

**Örnekler**

**Cihazdan alınan örnek** · Normal kullanıcı oturumundaki yetki düzeyi.

```console
> whoami
user
```

**İlgili komutlar** · **`su`**, **`exit`**

<!-- pagebreak -->

## `exit`

Yönetici yetkisini bırakıp normal kullanıcı düzeyine dönmenizi sağlar.

**Sözdizimi**

```text
exit
```

**Açıklama** · Yönetici yetkisini kaldırır. Terminali kapatmaz ve kendi
başına çıktı yazmaz.

**Örnekler**

Yetkiyi bırakın ve sonucu sorgulayın.

```console
> exit
> whoami
user
```

**İlgili komutlar** · **`su`**, **`whoami`**

<!-- pagebreak -->

## `info`

Cihazın son açılışından bu yana ne kadar süredir çalıştığını gösterir.

**Sözdizimi**

```text
info
```

**Açıklama** · `Run Time` satırı, bu başlatmadan beri geçen tam saniyeyi
gösterir. Toplam ömür sayacı için **`stats`** kullanın.

**Örnekler**

**Cihazdan alınan örnek** · Cihazın o anki çalışma süresi.

```console
> info
...
Run Time: 684 sec
```

**İlgili komutlar** · **`stats`**

<!-- pagebreak -->

## `reset`

Cihazı yeniden başlatır.

**Sözdizimi**

```text
reset
```

**Açıklama** · MCU yeniden başlatılır. Bu komut bir onay sorusu sormaz.

**Ön koşul** · **`su admin`** ile yönetici yetkisi alın.

**Örnekler**

**Uygulama örneği** · Planlı servis sırasında cihazı yeniden başlatın.

```console
> reset
...
```

**Doğrulama** · Yeniden başlatma tamamlanınca boş Enter gönderip konsol istemini, ardından **`info`** ile yeni çalışma süresini kontrol edin.

**Uyarılar**

> **Uyarı:** Komut mevcut bağlantıları ve yürüyen uygulama işlemlerini keser.

**İlgili komutlar** · **`info`**

<!-- pagebreak -->

**Cihaz yapılandırması ve GSM**

## `config`

Cihazın saat, SIM, GSM ve NTP ayarlarını gösterir veya değiştirir.

**Sözdizimi**

```text
config show
config set time <tarih> <saat>
config set apn [apn]
config set apn-user [kullanıcı_adı]
config set apn-password
config set sim-pin <sim_pin>
config set ntp-server [sunucu]
config set ntp-port <port_no>
config set timezone <saat_farkı>
```

**Açıklama** · **`config show`** güncel değerleri gösterir. **`config set`** başarılı
olduğunda her değişikliği ayrı kaydeder. `time` doğrudan RTC’yi (gerçek zaman saati) günceller.

**Ön koşul** · `show` normal kullanıcı düzeyinde çalışır. Bu bölümdeki `set`
işlemlerinden önce **`su admin`** yazıp parola istemini yanıtlayın. **`whoami`**
çıktısında **`root`** göründüğünü kontrol edin.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `tarih` | Metin | `time` için | Yok | `YYYY-MM-DD` biçiminde tarih. Yıl 2026–2099 arasında olmalıdır. |
| `saat` | Metin | `time` için | Yok | `HH:MM:SS` biçiminde UTC saati. |
| `apn` | Metin | Hayır | Boş | En fazla 15 ASCII karakter. Ayrıntı [config set apn](#config-set-apn). |
| `kullanıcı_adı` | Metin | Hayır | Boş | En fazla 15 ASCII karakter. Değer verilmezse temizler. Örnek `config set apn-user saha`. |
| `sim_pin` | Ondalık | Evet | Yok | Dört rakam, `0000`–`9999`. Baştaki sıfırları girin. Biçim örneği `config set sim-pin 0001`. VESSRON RM610 Radio Modem’de otomatik SIM PIN girişi kapalıdır. |
| `sunucu` | Metin | Hayır | Boş | En fazla 63 ASCII karakter. Değer verilmezse NTP kapanır. Örnek `config set ntp-server time.example.com`. |
| `port_no` | Ondalık | Evet | Yok | 1–65535. |
| `saat_farkı` | Tam sayı | Evet | Yok | UTC farkı, −12–14 saat. Örnek `config set timezone 3`. |

**Seçenekler**

| Seçenek | Açıklama |
| --- | --- |
| `show` | Cihaz saatini, saatin geçerli olup olmadığını, SIM, GSM ve NTP ayarlarını gösterir. |
| `set apn-password` | Parola sonraki satırdan alınır. Ayrıntı [config set apn-password](#config-set-apn-password). |

APN, kullanıcı adı ve NTP sunucusu tek sözcüktür. Yazdırılabilir ASCII
kullanın. Çift tırnak ve ters eğik çizgi kullanmayın. GSM için kullanıcı adı
ve parola birlikte doluysa ikisi de veri bağlantısı kurulurken kullanılır.

**Örnekler**

**Cihazdan alınan örnek** · Kayıtlı APN, saat ve NTP ayarları. Boş kullanıcı adı alanı olduğu gibi gösterilir.

```console
> config show
...
time: 2026-11-21 18:40:23 UTC
RTC valid: yes
apn: [maskelendi]
apn-user:
apn-password: ****
sim-pin: ****
ntp-server: [maskelendi]
ntp-port: 123
timezone: 3
```

**Uygulama örneği** · NTP portunu 123 olarak kaydedin (örnek değerler).

```console
> config set ntp-port 123
Saved.
```

**Uygulama örneği** · Gerçek zaman saatine UTC tarih ve saat girin (örnek değerler).

```console
> config set time 2026-11-21 10:00:00
RTC updated (UTC).
```

**Çıktı alanları**

| Alan | Birim | Açıklama |
| --- | --- | --- |
| `time` | UTC | Cihazın gerçek zaman saati. Değer sıfırsa `unset` görünür. |
| `RTC valid` | — | RTC donanım geçerliliği, `yes` veya `no`. |
| `apn`, `apn-user` | — | Kayıtlı GSM ayarları. |
| `apn-password`, `sim-pin` | — | APN parolası `unset` veya `****`, SIM PIN’i `****` görünür. |
| `ntp-server`, `ntp-port`, `timezone` | Saat (`timezone`) | Saat sunucusu, portu ve UTC farkı. |

**Doğrulama** · Değişen alanı **`config show`** ile okuyun. `time` için
`RTC valid` ile UTC saati kontrol edin. APN, kullanıcı adı ve parola bir
sonraki modem başlatmasında kullanılır. SIM PIN’i kaydedilir. VESSRON RM610 Radio Modem bu değeri otomatik olarak SIM’e göndermez.

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Permission denied.` | Yönetici yetkisi yok. | **`su`** ve **`whoami`** ile yetkiyi kontrol edin. |
| `Unknown field or invalid value; unchanged. See config help.` | Alan veya değer geçersiz. | Yerleşimi ve aralığı kontrol edin. |
| `Use YYYY-MM-DD HH:MM:SS, UTC, years 2026..2099.` | Tarih/saat biçimi, aralığı veya sayısı hatalı. | UTC tarih ve saati ayrı girin. |
| `RTC update failed.` | RTC güncellemesi başarısız. | **`config show`** ile saati ve geçerliliği kontrol edin. |
| `Configuration storage busy; unchanged.` | Kalıcı bellek işlemi sürüyor. | İşlem bitince tekrar deneyin. |
| `Save failed; previous configuration restored in RAM.` | Kayıt başarısız, önceki yapılandırma RAM’de geri yüklendi. | Görünen değeri kontrol edin. |
| `Saved. Backup copy incomplete.` | Birincil kayıt tamamlandı, yedek kopya eksik kaldı. | Birincil kayıtla yedek kopyanın durumunu ayrı değerlendirin. |

**Uyarılar**

> **Uyarı:** GSM ayarını değiştirmeden önce eski değerleri not edin. Hatalı APN ayarı veya PIN isteyen SIM, modem bir sonraki kez başlatıldığında bağlantıyı engelleyebilir.

**İlgili komutlar** · **`config set apn`**, **`config set apn-password`**, **`gsm status`**, **`stats`**

<!-- pagebreak -->

## `config set apn`

Mobil veri bağlantısında kullanılacak APN’yi kaydeder veya mevcut değeri temizler.

**Sözdizimi**

```text
config set apn [apn]
```

**Açıklama**

Operatörün verdiği APN’yi kalıcı belleğe kaydeder, değer verilmezse kayıtlı APN’yi boşaltır. Komut mevcut bağlantıyı yeniden başlatmaz. Yeni değer bir sonraki modem başlatmasında kullanılır.

**Ön koşul**

Bu komutu çalıştırmadan önce **`su admin`** yazıp parolayı istemde girin. **`whoami`** çıktısı **`root`** olmalıdır.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `apn` | Metin | Hayır | Boş değer | En fazla 15 karakter. Yazdırılabilir ASCII kullanın. Boşluk, çift tırnak (`"`) ve ters eğik çizgi (`\`) kullanmayın. |

> **Önemli:** APN’yi değiştirmeden veya boşaltmadan önce **`config show`** komutunu çalıştırıp **`apn:`** satırındaki mevcut değeri not edin. Önceki ayara dönmek gerekirse bu değeri **`config set apn`** ile yeniden kaydedin. Önceki alan boşsa komutu parametresiz çalıştırın.

**Örnekler**

**Uygulama örneği** · Operatörün verdiği `internet` APN’sini kaydedin ve kayıtlı değeri okuyun (örnek değerler).

```console
> config set apn internet
Saved.
...
> config show
...
apn: internet
...
```

**Uygulama örneği** · Kayıtlı APN’yi boşaltın.

```console
> config set apn
Saved.
...
```

**Doğrulama**

1. **Kaydı kontrol edin.** **`config show`** çıktısındaki **`apn:`** satırı girdiğiniz değeri göstermelidir. APN’yi temizlediyseniz satırda `apn:` sonrasında değer görünmez.
2. **Bağlantıyı kontrol edin.** Modem yeniden başlatıldıktan sonra **`gsm status`** komutunu çalıştırın. **`GPRS`** alanında **`ATTACHED`** ve **`IP`** alanında atanmış bir adres göründüğünü kontrol edin.

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Permission denied.` | Oturumda yönetici yetkisi yok. | Yönetici yetkisi alın. |
| `Unknown field or invalid value; unchanged. See config help.` | Alan adı, parametre sayısı veya APN değeri geçersiz. | Sözdizimini ve parametre sınırlarını kontrol edin. |
| `Configuration storage busy; unchanged.` | Kalıcı bellek işlemi sürüyor. | İşlem bitince tekrar deneyin. |
| `Save failed; previous configuration restored in RAM.` | Kayıt başarısız oldu. Önceki yapılandırma RAM’de geri yüklendi. | `config show` ile görünen değeri kontrol edin. |
| `Saved. Backup copy incomplete.` | Birincil kayıt tamamlandı. Yedek kopya eksik kaldı. | `config show` ile ayarı kontrol edin. |

**Uyarılar**

> **Uyarı:** Ayarı hemen uygulamak için **`reset`** kullanırsanız cihaz yeniden başlar ve mevcut bağlantı kesilir.

**İlgili komutlar** · **`config show`**, **`gsm status`**, **`reset`**

<!-- pagebreak -->

## `config set apn-password`

Mobil veri bağlantısında kullanılan APN parolasını kaydeder veya siler.

**Sözdizimi**

```text
config set apn-password
```

**Açıklama** · Komutu bir değer eklemeden girin. Parola bir sonraki satırdan
alınır ve shell karakterleri geri yazmaz. Boş Enter parolayı temizler.

**Ön koşul** · Yerel USB seri konsolunu kullanın. **`su admin`**
ile parola istemini açın, parolanızı girin ve **`whoami`** çıktısında **`root`** görün. Terminalin yerel
yankısını (local echo) kapatın.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| Sonraki satırdaki parola | Metin | Hayır | Boş | En fazla 15 yazdırılabilir ASCII karakter. Çift tırnak ve ters eğik çizgi kabul edilmez. |

**Örnekler**

**Uygulama örneği** · Parola değiştirme istemini açın. Örnek istemle sona eriyor.

```console
> config set apn-password
APN password (empty clears; disable terminal local echo):
```

**Doğrulama** · Girişten sonra **`config show`** ile `apn-password` alanını
kontrol edin. `****` kayıtlı bir değer, `unset` boş değer demektir.
Bağlantıyı modem yeniden başladıktan sonra **`gsm status`** ile doğrulayın.

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Use config set apn-password on the local serial console, without a value.` | Komut satırına değer eklenmiş veya gizli giriş açılamamış. | Yerel seri terminalde komutu parametresiz kullanın. |
| `Invalid password; unchanged (maximum 15 characters, no quotes/backslash).` | Parola uzunluğu veya karakteri geçersiz. | Uygun parola ile komutu yeniden çalıştırın. |

**İlgili komutlar** · **`config show`**, **`config set apn-user`**, **`gsm status`**

<!-- pagebreak -->

## `gsm`

SIM kartın, modemin ve mobil bağlantının durumunu gösterir.

**Sözdizimi**

```text
gsm
gsm help
gsm status
gsm log [off | on | verbose]
```

**Açıklama** · `status` anlık modem ve ağ bilgilerini okur. `log` günlük
düzeyini gösterir ya da değiştirir.

**Ön koşul** · Komut GSM başlatma yolunda kaydolur. Açılışta henüz görünmüyorsa
**`help`** çıktısından kaydı kontrol edin.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| Günlük düzeyi | Sabit | Hayır | Geçerli düzeyi gösterir | `off`, `on` veya `verbose`. |

**Seçenekler**

| Seçenek | Açıklama |
| --- | --- |
| `status` | Modem, bağlantı ve uygulama soket durumları. |
| `log` | Değer verilmezse düzeyi gösterir. `off`, `on` ve `verbose` kabul edilir. |
| `help` | Shell yardımını gösterir. |

**Örnekler**

**Cihazdan alınan örnek** · SIM hazır, modem 4G ağına bağlı ve IP adresi almış.

```console
> gsm status
...
  State      : NORMAL
...
  SIM        : READY
  APN        : [maskelendi]
...
  RAT        : 4G
  CSQ        : 31
...
  CEREG      : REGISTERED
  GPRS       : ATTACHED
  IP         : [maskelendi]
...
```

**Uygulama örneği** · Normal GSM günlük düzeyini seçin.

```console
> gsm log on
GSM log: NORMAL (warnings/errors)
```

**Çıktı alanları**

| Alan | Birim | Açıklama |
| --- | --- | --- |
| `State`, `SIM` | — | Modem çalışma ve SIM durumu. |
| `Module`, `Firmware`, `IMEI`, `ICCID`, `IMSI`, `Phone` | — | Modem ve SIM kimlik bilgileri. |
| `CSQ`, `CESQ 2G`, `CESQ 3G`, `CESQ 4G` | — | Modemden alınan sinyal göstergeleri. |
| `CREG`, `CGREG`, `CEREG`, `GPRS`, `IP` | — | Ağ kaydı, veri bağlantısı ve IP adresi. |
| `MCC`, `MNC`, `LAC`, `CI`, `RAT` | — | Hücre ve erişim teknolojisi. |
| `TX bytes`, `RX bytes` | Bayt | Gönderilen ve alınan toplamlar. |

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Unknown level` | Günlük düzeyi geçersiz. | `off`, `on` veya `verbose` kullanın. |

**İlgili komutlar** · **`config show`**, **`log`**, **`stats`**

<!-- pagebreak -->

**RF hub ve güç kartı**

## `rf`

RF bağlantısını, ayırıcı listesini ve fiderlerden alınan son verileri gösterir.

**Sözdizimi**

```text
rf
rf status
rf live <fider> [faz]
rf log [off | on | verbose]
rf inv
rf time
rf epoch <fider>
rf reset
rf move ...
rf cfg-status <grup_id>
rf cfg-apply <fider> <grup_id>
rf cfg-state
rf cfg-abort
```

**Açıklama** · Durum ve canlı veri komutları RTU’nun gözlemlediği bilgileri
gösterir. Yönetim komutları envanter veya hub işlemi başlatabilir. `rf`
parametresiz verildiğinde kullanım listesi çıkar.

**Ön koşul** · `status`, `live`, `log`, `inv`, `time` ve `cfg-status` normal kullanıcı düzeyinde çalışır. `reset`, `epoch`, `cfg-apply` ve `cfg-abort` için **`su admin`** ile yönetici yetkisi alın.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `fider` | Ondalık | `live`, `epoch` için | Yok | 1–4. Yapılandırma ve servis taşımasında ilgili bölüme bakın. |
| `faz` | Ondalık | Hayır | Tüm fazlar | 1–3. |

**Seçenekler**

| Seçenek | Açıklama |
| --- | --- |
| `status` | RF bağlantısı, hub SCP sürümü, envanter, bekleme ve keşif özeti. |
| `live` | Son alınan ve kabul edilen canlı veriyi gösterir. Faz verilmezse üç fazı ayrı gösterir. |
| `log` | RF günlük düzeyini gösterir veya değiştirir. |
| `inv` | Envanterin hub’a gönderilmesini başlatır. Sürüyorsa yeniden başlatmaz. |
| `time` | Uyumlu hub başlangıcı alındıysa saat eşitleme ister. Gönderim geçerli RTC’yi bekleyebilir. |
| `epoch` | MH değişimi bakımında fiderin epoch isteğini gönderir. Yüklü envanter ve uygun işlem durumu gerekir. |
| `reset` | İletişim boşta ve koşullar uygunsa MH reseti başlatır. Yeni `BOOT_NOTIFY` ve toparlanma beklenir. |
| `move` | [Servis taşıması](#rf-move). |
| `cfg-status`, `cfg-apply`, `cfg-state`, `cfg-abort` | [RF yapılandırması](#rf-yapılandırması). |

**Örnekler**

**Cihazdan alınan örnek** · Hub protokol sürümü ve yüklenmiş envanter.

```console
> rf status
...
RF Link: BOSTA
MH SCP major: 1
Envanter: YUKLU
Inventory wait: none total_ms=0 reason_ms=0
Kesif kuyrugu: 0 cihaz
```

**Cihazdan alınan örnek** · Üç fazın çıktısından L1 için alınan canlı veri.

```console
> rf live 1
...
  RF LIVE | Fider 1 | Faz L1
...
  EUI-64             : [maskelendi]
  RF baglantisi      : ONLINE
  Acma alarmi        : 0 (latched=0)
  Son LIVE yasi      : 66 ms
...
  Irms               : 0.000 A [GECERLI]
  VTrip              : 0.074 V [GECERLI]
  VHarvest           : 0.074 V [GECERLI]
  MCU temperature    : 25 C
  RSSI               : -83 dBm
...
```

**Uygulama örneği** · Normal RF günlük düzeyini etkinleştirin.

```console
> rf log on
RF log: NORMAL (akis/hata/uyari)
```

**Çıktı alanları**

| Alan | Birim | Açıklama |
| --- | --- | --- |
| `RF Link`, `MH SCP major`, `Envanter` | — | Hub bağlantısı, bildirilen protokol sürümü ve envanter durumu. |
| `Inventory wait` | ms | Bekleme nedeni, toplam ve neden bazlı süre. |
| `Son LIVE yasi`, `Uptime` | ms, s | Son paketin yaşı ve kaynağın çalışma süresi. |
| `Irms`, `VTrip`, `VHarvest` | A, V, V | Akım ve gerilim ölçümleri, geçerlilik etiketiyle. |
| `MCU temperature`, `RSSI` | °C, dBm | Paket sıcaklık ve sinyal alanı. |
| `Sequence`, `Boot counter`, `State`, `Fault count` | — | Paket sırası, açılış sayacı, cihaz durumu ve arıza sayısı. |
| `Status flags`, `FSM error`, `Trip failed (LIVE)` | — | Paket bayrakları, durum makinesi hata alanı ve son paketteki açma hatası. |

**Doğrulama** · Reset veya envanter aktarımından sonra **`rf status`** ile
hub ve envanter durumuna bakın. **`rf live`** ile beklenen fazda taze ve
geçerli veri olup olmadığını kontrol edin. `Epoch ACK` yayının kuyruğa
alındığını bildirir. Kodun konsol mesajı, sonraki epoch ve yapılandırmadan
önce en az 90 s beklenmesini ister.

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Kullanim: rf live <fider 1..4> [faz 1..3]` | Fider/faz aralığı veya parametre sayısı geçersiz. | Aralığa uygun değer girin. |
| `RF reset not started; check arguments, bridge and active operations` | Parametre, köprü veya etkin işlem reseti engelliyor. | Köprü ve işlem durumunu kontrol edin. |
| `Envanter baslamadi: BOOT korumasi veya aktif ayar islemi tamamlanmali` | Envanter aktarımı başlatılamadı. | Başlangıç ve yapılandırma durumunu kontrol edin. |
| `Epoch tamamlanmadi (timeout veya MH yeniden basladi)` | Uygun yanıt gelmedi. | Hub ve fider durumunu inceleyin. Sonucu tamamlandı kabul etmeyin. |

**Uyarılar**

> **Uyarı:** `rf reset` hub haberleşmesini keser. `rf epoch` MH değişimi bakım akışına aittir.

**İlgili komutlar** · **`rf move`**, **`rf cfg-state`**

<!-- pagebreak -->

## `rf move`

Aynı fiderde faz değişikliği için servis işlemini başlatır veya durumunu gösterir.

**Sözdizimi**

```text
rf move [status]
rf move <fider> <kaynak_faz> <hedef_faz> confirm-unused
rf move finish
```

**Açıklama** · Durum sorgusu mevcut taşıma adımını ve bekleyen servis işaretini
gösterir. Başlatma, kabul edilmiş envanterdeki aynı fiderin bir fazından daha
önce kullanılmamış boş hedef faza servis taşıması ister. `finish`,
RTU oturumunda gerekli kanıt kaldığında son kaydı yeniden denetler.

**Ön koşul** · Durum okumak için kullanıcı düzeyi yeterlidir. Başlatma ve
`finish` için **`su`** ile yönetici yetkisi alın. Aktif işlemleri ve hedef
fazın geçmiş kullanımını servis kayıtlarından kontrol edin.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `fider` | Ondalık | Başlatma için | Yok | 1–7 biçimsel aralık. Kabul edilmiş envanter ve servis kontrolleri geçerli olmalıdır. |
| `kaynak_faz`, `hedef_faz` | Ondalık | Başlatma için | Yok | Her biri 1–3. Hedef aynı fiderde, boş ve daha önce kullanılmamış olmalıdır. |
| `confirm-unused` | Sabit | Başlatma için | Yok | Hedefin daha önce kullanılmadığına dair operatör onayı. |

**Örnekler**

**Cihazdan alınan örnek** · Bekleyen servis taşıması yok.

```console
> rf move status
Service move: idle line=1 L1->L1 pending=0
```

**Doğrulama** · `Service move queued` yalnız başlatma isteğidir.
**`rf move status`** ile süreci izleyin. Son kayıt hatasında oturum kanıtı
varsa yönetici **`rf move finish`** ile son kaydı yeniden deneyebilir.
`waiting-new-live` veya `pending=1` varken işlemi bitmiş saymayın.

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Admin role required for service relocation` | Yönetici yetkisi yok. | Yetkiyi kontrol edin. |
| `Move not started; check accepted inventory, empty target and active operations` | Servis ön koşulları karşılanmadı. | Envanter, hedef faz ve etkin işlemleri denetleyin. |

**Uyarılar**

> **Uyarı:** Servis işareti etkin kaldığı sürece yapılandırma engellenebilir. `interrupted` veya `storage-error` durumunda konsol bakım gerektiğini bildirir. Konsolun `145/1` uyarısı önceki kartın enerjili kalmaması ve atamaların kontrol edilmesi gerektiğini belirtir.

**İlgili komutlar** · **`rf status`**, **`rf live`**, **`rf reset`**

<!-- pagebreak -->

## RF yapılandırması

Fider ayarlarını uygular ve yapılandırma sonucunu gösterir.

**Sözdizimi**

```text
rf cfg-status <grup_id>
rf cfg-apply <fider> <grup_id>
rf cfg-state
rf cfg-abort
```

**Açıklama** · `cfg-status` MH’ye grup sorgusu gönderir, `cfg-state`
RTU’nun yerel sonucunu gösterir. `cfg-apply` kayıtlı fider ayarlarını
uygulamaya alır. `cfg-abort` bilinen etkin COMMIT grubu için iptal isteği gönderir.

**Ön koşul** · `cfg-status` ve `cfg-state` normal kullanıcı düzeyinde çalışır. `cfg-apply` ve `cfg-abort` için **`su admin`** ile yönetici yetkisi alın.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `grup_id` | Ondalık | `cfg-status`, `cfg-apply` için | Yok | Sorgu 0–255. Yeni uygulama grubu 1–255. |
| `fider` | Ondalık | `cfg-apply` için | Yok | 1–7 biçimsel aralık. Envanter ve grup başlangıcı geçerli olmalıdır. |

**Örnekler**

**Cihazdan alınan örnek** · Yerel yapılandırma grubu boşta. Uygulanmış ayar kaydı görünmüyor.

```console
> rf cfg-state
RTU group=0 feeder=0 state=IDLE writes=0 expected_crc=0x0000
Applied AY settings: unknown; no retained APPLIED evidence
MH state=IDLE bitmap=0x00 reason=0 cfg_crc=0x0000
```

**Doğrulama** · `Config queued` ve `Cancellation requested` isteğin
başladığını gösterir. **`rf cfg-state`** ile yerel durumu, varsa MH raporunu
ve CRC alanını inceleyin. `Applied AY settings: unknown; no retained APPLIED evidence`
mesajı uygulanmış ayarı doğrulamaz.

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `CFG_STATUS request not sent; check hub/link state` | İstek gönderilemedi. | Hub ve RF bağlantısını kontrol edin. |
| `CFG_STATUS unavailable (timeout or MH restart)` | Yanıt alınamadı. | Hub durumunu kontrol edin. |
| `Abort not sent: active COMMIT group must be known` | İptal için etkin COMMIT grubu bilinmiyor. | Yerel ve MH grup durumunu inceleyin. |
| `Config not started: check members, inventory, epoch wait and current operation` | Uygulama başlangıcı reddedildi. | Üyeleri, envanteri, epoch beklemesini ve etkin işlemi kontrol edin. |

**Uyarılar**

> **Önemli:** COMMIT öncesi WRITE sonucu belirsizse komut aynı fider ayarı değiştirilmeden aynı grup kimliğiyle yeniden denenmesini bildirir. Yeni işlem için yeni grup kimliği kullanın.

**İlgili komutlar** · **`rf status`**, **`rf inv`**, **`rf move`**

<!-- pagebreak -->

## `pwrboard`

Güç kartından gelen ölçümleri gösterir, kart ayarlarını okur veya değiştirir.

**Sözdizimi**

```text
pwrboard [show | alarms]
pwrboard control
pwrboard pkt
pwrboard cfg-read
pwrboard cfg-set capacity <kapasite>
pwrboard cfg-set rate <sarj_oranı>
pwrboard cfg-set period <periyot>
pwrboard battery-replaced
pwrboard cancel
pwrboard result-get
pwrboard raw-get
pwrboard raw
```

**Açıklama** · `show` ve `alarms` aynı özetin tamamını yazdırır. Okuma,
yazma ve komut istekleri arka planda sonuçlanabilir. Son gönderim durumunu
**`pwrboard control`** ile izleyin.

**Ön koşul** · Okuma ve durum komutları normal kullanıcı düzeyinde çalışır. `cfg-set` ve `battery-replaced` için **`su admin`** ile yönetici yetkisi alın.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `kapasite` | Ondalık | `capacity` için | Yok | 7–54 Ah. |
| `sarj_oranı` | Ondalık | `rate` için | Yok | 20–200 ‰ veya 0 ya da 255. 0 ve 255 için doğrulama durumu `echo accepted; unset value` olabilir. |
| `periyot` | Ondalık | `period` için | Yok | 1–10 s. |

**Seçenekler**

| Seçenek | Açıklama |
| --- | --- |
| `show`, `alarms` | Son özet, veri kalitesi, aktif alarm maskesi ve son güç kesintisi bildirimi (last gasp). |
| `control` | Güç kartı yapılandırmasının ve komut sonucunun durumu. |
| `pkt` | Son E1 özet paketini hex ve çözülmüş alanlarla gösterir. |
| `cfg-read`, `cfg-set` | E5 ayarlarını okur veya kapasite, şarj oranı ya da yayın periyodunu yazma akışını başlatır. |
| `battery-replaced` | Akü değişimini bildirir. Güç kartındaki ilgili ömür sayaçları sıfırlanır. |
| `cancel` | Komut iptali ister. Sonucu sorgulayın. |
| `result-get` | E7 komut sonucunu okur. |
| `raw-get`, `raw` | E8 ham telemetriyi ister veya son alınan E8 verisini gösterir. |

**Örnekler**

**Cihazdan alınan örnek** · Test tezgâhındaki güç kartının anlık özeti.

```console
> pwrboard show
SCP summary=1 quality=0x3203 age=2s session=3
PV=115mV DC=110mV BAT=52mV IBAT=0mA SOC=0/10% phase=0
Alarms=0x00089001 lastgasp=0 cause=0 cancelled=0
EFC (cycles)=unknown
Remaining cycles=unknown
Remaining life (0.1 year)=120
```

**Cihazdan alınan örnek** · Bekleyen ayar işlemi bulunmayan güç kartı kontrol ekranı.

```console
> pwrboard control
Settings: idle; config=0 gen=0 written_gen=0
cap=0Ah rate=0/1000 period=0s raw_period=0x00 echo=0/0 m1=0x00 m2=0x00
error=0 write_reject=0x0000 historical_reject=0x0000
...
```

Bağlantı uygunken ayar okuma isteği gönderip durumunu görün.

```console
> pwrboard cfg-read
Request started; inspect pwrboard control
> pwrboard control
...
```

Bir ham telemetri isteğinden sonra gelen veriyi sorgulayın.

```console
> pwrboard raw-get
Request started; inspect pwrboard control
> pwrboard raw
...
```

**Çıktı alanları**

| Alan | Birim | Açıklama |
| --- | --- | --- |
| `summary`, `quality`, `age`, `session` | s (`age`) | Özet varlığı, geçerli alan maskesi, veri yaşı, oturum. |
| `PV`, `DC`, `BAT`, `IBAT`, `SOC` | mV, mV, mV, mA, % × 10 | Panel, DC ve akü gerilimleri, akü akımı, şarj doluluğu. |
| `Alarms`, `lastgasp`, `cause`, `cancelled` | — | Alarm maskesi ve son güç kesintisi olay bilgileri. |
| `EFC (cycles)`, `Remaining cycles`, `Remaining life (0.1 year)` | Çevrim, çevrim, 0.1 yıl | Ömür alanları. Geçerli veri yoksa `unknown` gösterilir. |
| `Settings`, `gen`, `written_gen`, `echo` | — | Yapılandırma işlem durumu, nesil numaraları ve geri bildirim. |
| `Command`, `ack`, `report`, `result`, `transmissions` | — | Komut akışı, kabul/sonuç ve aktarım durumu. |

**Doğrulama** · `Request started` sonucunun ardından **`pwrboard control`**
ile `Settings` veya `Command` alanını izleyin. `accepted; result pending`
tamamlandı anlamına gelmez. `may have been applied; query result` görülürse
**`pwrboard result-get`** ile sonucu sorgulayın.

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Not started: invalid/busy/unready; inspect pwrboard control` | Değer geçersiz veya işlem/iletişim hazır değil. | Parametreyi ve kontrol durumunu inceleyin. |
| `No 0xE1 summary packet yet` | E1 özeti alınmamış. | Güç kartı/hub iletişimine bakın. |
| `No SCP raw telemetry; use pwrboard raw-get` | E8 ham veri henüz yok. | İsteği gönderin ve veri geldikten sonra tekrar okuyun. |

**Uyarılar**

> **Uyarı:** `battery-replaced` gerçek akü değişiminden sonra kullanılır. Ayar yazma, iptal veya akü değişimi isteğinden sonra sonucu denetlemeden işlemi yeniden göndermeyin.

**İlgili komutlar** · **`rf status`**, **`stats`**

<!-- pagebreak -->

## `relay`

Röle durumlarını gösterir veya seçtiğiniz rölenin hedef durumunu değiştirir.

**Sözdizimi**

```text
relay status
relay <kanal> <on | off>
```

**Açıklama** · `status` iki kanalın yazılım durumunu gösterir. `on` ve `off`
kaydedilen hedefi değiştirir. Başarılı yazma ayrı konsol yanıtı üretmez.

**Ön koşul** · `relay status` normal kullanıcı düzeyinde çalışır. `on` ve `off` için **`su admin`** ile yönetici yetkisi alın.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `kanal` | Ondalık | Yazmada | Yok | 1–2. |
| `on`, `off` | Sabit | Yazmada | Yok | İstenen açık veya kapalı durum. |

**Örnekler**

**Cihazdan alınan örnek** · İki rölenin yazılım durumu.

```console
> relay status
[RELAY] CH1: OFF
[RELAY] CH2: OFF
```

**Doğrulama** · Yazma yapıldıysa **`relay status`** ile hedef durumu
kontrol edin. Fiziksel kontağı uygulamanın saha kontrolüyle doğrulayın.

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `[RELAY] Invalid channel` | Kanal 1–2 aralığında değil. | Kanalı kontrol edin. |
| `[RELAY] Invalid action` | Geçersiz eylem girildi. | `on` veya `off` girin. |
| `Relay state could not be saved; command rejected` | Durum kaydedilemedi. | **`relay status`** ile mevcut durumu kontrol edin. |

**Uyarılar**

> **Uyarı:** Röleye bağlı devre etkilenebilir. Çıkışı değiştirmeden önce kanalın hangi devreyi kumanda ettiğini ve saha koşullarını doğrulayın.

<!-- pagebreak -->

**Günlükler ve sayaçlar**

## `cslog`

Konsola yazılan arka plan günlüklerini açar veya kapatır.

**Sözdizimi**

```text
cslog <on | 1 | off | 0>
```

**Açıklama** · `on` ve `1` günlük çıkışını açar. `off` ve `0` kapatır.
Ayarın kalıcı belleğe senkronlanması istenir. Komutun onay satırı
kalıcı kopya durumunu ayrı bildirmez.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `on`, `1`, `off`, `0` | Sabit | Evet | Yok | Arka plan günlüğü seçimi. |

**Örnekler**

**Uygulama örneği** · Arka plan konsol günlüğünü açın.

```console
> cslog on
Console logger started!
```

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Usage: cslog <on/1\|off/0>` | Parametre sayısı hatalı. | Tek değer girin. |
| `Unknown argument!` | Değer geçersiz. | `on`, `1`, `off` veya `0` girin. |

**İlgili komutlar** · **`log`**, **`gsm log`**, **`rf log`**

<!-- pagebreak -->

## `log`

Modüllerin hangi ayrıntı düzeyinde günlük tuttuğunu gösterir veya değiştirir.

**Sözdizimi**

```text
log
log <modül> <off | on | verbose>
log all <off | on | verbose>
```

**Açıklama** · Parametresiz çağrı tüm modülleri listeler. Yazılan düzey
kalıcı belleğe senkronlanmak üzere işaretlenir. HTTP düzeyi GSM ile ortaktır.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `modül` | Sabit | Yazmada | Yok | `gsm`, `rf`, `http`, `iec104`. Hepsi için `all`. |
| Düzey | Sabit | Yazmada | Yok | `off` kapalı, `on` normal, `verbose` ayrıntılı. |

**Örnekler**

**Cihazdan alınan örnek** · Kayıtlı modül günlük düzeyleri. HTTP, GSM düzeyini takip ediyor.

```console
> log
gsm    : VERBOSE (tum iz)
rf     : NORMAL (hata/uyari)
http   : VERBOSE (tum iz)  [gsm'yi takip eder]
iec104 : NORMAL (hata/uyari)
...
```

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Bilinmeyen seviye` | Düzey geçersiz. | `off`, `on` veya `verbose` kullanın. |
| `Bilinmeyen modul` | Modül geçersiz. | İzin verilen modül adını kontrol edin. |

**İlgili komutlar** · **`cslog`**, **`gsm log`**, **`rf log`**

<!-- pagebreak -->

## `stats`

Güncel çalışma sayaçlarını ve daha önce kaydedilen değerleri gösterir.

**Sözdizimi**

```text
stats
stats history <atla>
```

**Açıklama** · Parametresiz komut anlık sayaçları gösterir. `history`
en yeni kayıttan başlayarak en çok 8 geçmiş kaydı CSV biçiminde yazar.
Kalıcı kayıt aralığı 900 s’dir.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `atla` | Ondalık | `history` için | Yok | 0–239. 0 en yeni kalıcı kayıttır. |

**Örnekler**

**Cihazdan alınan örnek** · Anlık sayaçlar ve en son saat eşitleme kaynağı.

```console
> stats
UTC=1795286426 valid=1 interval=900s
lifetime_s=1752070
gsm_rx_bytes=1700035
gsm_tx_bytes=5591928
...
boots=29
rtc_source=ntp rtc_update_epoch=1795285763 stack_peak_bytes=1800
```

**Cihazdan alınan örnek** · En yeni geçmiş sayfasında sekiz CSV kaydı döndü.
Başlık ve kayıt satırları 80 karakteri aştığı için aşağıda kısaltılmıştır.

```console
> stats history 0
...
```

**Çıktı alanları**

| Alan | Birim | Açıklama |
| --- | --- | --- |
| `UTC` / `utc`, `valid` / `clock_valid` | Unix saniyesi, — | Kayıt anı ve saat geçerliliği. |
| `lifetime_s`, `iec_active_s` | s | Toplam çalışma ve IEC 104 etkinlik süresi. |
| `gsm_rx_bytes`, `gsm_tx_bytes` | Bayt | GSM RX ve TX toplamı. |
| `web_sessions`, `iec_server_sessions`, `iec_client_sessions` | Adet | Oturum sayaçları. |
| `gsm_recoveries`, `boots` | Adet | Modem toparlanmaları ve cihaz açılışları. |
| `modbus_requests`, `modbus_crc_errors`, `modbus_uart_errors`, `modbus_tx_errors` | Adet | Modbus istekleri ve hata sayaçları. |
| `rtc_source`, `rtc_update_epoch` | —, Unix saniyesi | Son RTC eşitleme kaynağı ve zamanı. |
| `stack_peak_bytes` | Bayt | Kaydedilen en yüksek stack kullanımı. |

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Usage: stats \| stats history <skip 0..239>` | Komut biçimi geçersiz. | Sözdizimini kontrol edin. |

Geçersiz `atla` değeri ek mesaj olmadan reddedilebilir. Başlıktan sonra
satır gelmemesi, seçilen konumda okunabilen kayıt olmadığını gösterir.

**İlgili komutlar** · **`info`**, **`config show`**

<!-- pagebreak -->

## `elog`

Uygulama hata günlüğünü gösterir veya temizler.

**Sözdizimi**

```text
elog [info]
elog dump [raw] [adet]
elog clear
```

**Açıklama** · `info` günlük durumunu, `dump` kayıtları ve `raw` ham
gösterimi açar. Tam döküm veya en yeni kayıt alt kümesi ekrana yazılır.

**Ön koşul** · Okuma komutları normal kullanıcı düzeyinde çalışır. `clear` için **`su admin`** ile yönetici yetkisi alın.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `adet` | Pozitif ondalık | Hayır | Tümü | En yeni istenen kayıt sayısı. Çıktı eskiden yeniye sıralanır. |
| `raw` | Sabit | Hayır | Çözülmüş | `Info` alanını ham bilgi baytları olarak gösterir. |

**Örnekler**

**Cihazdan alınan örnek** · Uygulama günlüğündeki mevcut kayıt sayısı ve kapasite.

```console
> elog info
...
       ERROR LOG SYSTEM STATUS
...
Status           : INITIALIZED (append-only ring)
Next Seq         : 40 (wraps at 65535)
Stored Entries   : 40 / 292
...
```

En yeni beş kaydı ham biçimde inceleyin.

```console
> elog dump raw 5
...
        ERROR LOG DUMP
...
```

**Çıktı alanları**

| Alan | Birim | Açıklama |
| --- | --- | --- |
| `Next Seq`, `Stored Entries` | —, kayıt | Sıradaki kimlik ve kullanılan kapasite. |
| `Log Area`, `Entry Size` | Adres, bayt | Flash alanı ve kayıt boyutu. |
| `Seq`, `Level`, `Timestamp`, `Code`, `Info` | — | Dökümde sıra, seviye, zaman, olay kodu ve açıklama ya da ham bilgi. |

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Error: elog not initialized` | Günlük hazır değil. | **`elog info`** çıktısını kontrol edin. |
| `Dump failed: flash read error` | Flash okunamadı. | Günlük ve bellek durumunu inceleyin. |
| `Clear FAILED` | Silme veya yeniden tarama başarısız oldu. | **`elog info`** ve sonra dökümle durumu doğrulayın. |

**Uyarılar**

> **Uyarı:** `elog clear` günlük kayıtlarını siler. Önce gerekli kayıtları dışarı alın.

**İlgili komutlar** · **`iec104log`**, **`fltlog`**

<!-- pagebreak -->

## `fltlog`

Fiderlerin geçici ve kalıcı arıza kayıtlarını gösterir veya temizler.

**Sözdizimi**

```text
fltlog dump [fider]
fltlog clear
```

**Açıklama** · Döküm geçici ve kalıcı arızaları faza göre, en yeni kayıt
önce olacak şekilde gösterir. `clear` tüm
fider geçmişini silmeye çalışır.

**Ön koşul** · `dump` normal kullanıcı düzeyinde çalışır. `test` ve `clear` için **`su admin`** ile yönetici yetkisi alın.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `fider` | Ondalık | Hayır | Tüm fiderler | 1–7. |

**Örnekler**

**Cihazdan alınan örnek** · Test cihazı belleğindeki geçici arıza kayıtlarından bir satır.

```console
> fltlog dump 1
=== Feeder 1 ===
  Phase 1 - TEMPORARY FAULTS (total: 6, showing: 6, newest first):
  [ 1] 20-10-2026 19:38:00  I=1250.0A  T=120ms  Load=1  Power=On
...
```

**Çıktı alanları**

| Alan | Birim | Açıklama |
| --- | --- | --- |
| Zaman | — | Kaydın tarihi ve saati. |
| `I`, `T` | A, ms | Arıza akımı ve süresi. |
| `Load`, `Power` | — | Yük ve enerji durumu. |

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Usage: fltlog dump [feeder 1..7]` | Fider geçersiz. | 1–7 arasında bir fider seçin. |
| `Fault log clear PARTIALLY FAILED (flash write error).` | Silme işlemi kısmen başarısız oldu. | Dökümü tekrar kontrol edin. |

**Uyarılar**

> **Uyarı:** `clear` geçmişi siler. Önce gerekli kayıtları dışarı alın.

**İlgili komutlar** · **`rf live`**, **`elog`**

<!-- pagebreak -->

## `iec104elog` ve `iec104log`

IEC 104 tanı kayıtlarını gösterir veya temizler.

**Sözdizimi**

```text
iec104log info
iec104log read [adet [atla]]
iec104log dump [raw] [adet]
iec104log clear
```

**Açıklama** · `iec104elog` ve `iec104log` aynı işleyiciyi kullanır.
`read` en yeni kayıttan başlayarak sayfa okur. `dump` en yeni kayıtları
veya tümünü döker, `raw` ham gösterimi seçer.

**Ön koşul** · Okuma komutları normal kullanıcı düzeyinde çalışır. `clear` için **`su admin`** ile yönetici yetkisi alın.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `adet` | Ondalık | Hayır | `read` için 20, `dump` için tümü | `read` 1–65535. `dump` pozitif sayı ile son kayıtları seçer. |
| `atla` | Ondalık | Hayır | 0 | En yeni taraftan atlanacak kayıt sayısı, 0–65535. |

**Örnekler**

**Cihazdan alınan örnek** · Tanı günlüğünden ilk sayfa ve sonraki sayfa bilgisi.

```console
> iec104log read 5
offset=0 count=5 (newest first)
#1      WARN TS:2026-11-21 17:23:56 disconnected (no carrier)
#2      WARN TS:2026-11-21 16:49:04 disconnected (no carrier)
#3      INFO TS:2026-11-21 16:48:47 connected [maskelendi]
...
shown=5 next_offset=5 more=1
```

**Çıktı alanları**

| Alan | Birim | Açıklama |
| --- | --- | --- |
| `offset`, `count` | Kayıt | Başlangıç ve istenen kayıt sayısı. |
| `shown`, `next_offset`, `more` | Kayıt, kayıt, — | Gösterilen sayı, sonraki sayfada kullanılacak atlama, ek kayıt bayrağı. |
| `Next Seq`, `Stored Entries` | —, kayıt | Sıradaki kayıt kimliği ve kullanılan kapasite. |

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `Count must be positive` | Sayı 0. | 1–65535 arasında sayı girin. |
| `Invalid count/skip (0..65535)` | Sayı veya atlama alanı sınır dışında. | Parametre aralığını kontrol edin. |
| `No page or flash read failed` | Atlama sonrası sayfa yok veya flash okunamadı. | Atlama değerini ve günlük durumunu kontrol edin. |
| `Flash read failed` | Sayfa okunamadı. | Günlük durumunu kontrol edin. |

**Uyarılar**

> **Uyarı:** `clear` tanı geçmişini siler. Önce gerekli kayıtları dışarı alın.

**İlgili komutlar** · **`iec104evtlog`**, **`elog`**

<!-- pagebreak -->

## `iec104evtlog`

IEC 104 olay kayıtlarını ve henüz gönderilmemiş olayların sayısını gösterir.

**Sözdizimi**

```text
iec104evtlog [status]
iec104evtlog read [adet [atla]]
iec104evtlog dump [ilk_sıra son_sıra]
iec104evtlog clear
```

**Açıklama** · `status` bellek ve gönderim durumunu özetler. `read` en yeni
tarafından sayfa okur. `dump` tüm kayıtları ya da iki ucu dahil sıra aralığını
döker. `clear` olay günlüğünü temizler.

**Ön koşul** · `status` ve `dump` normal kullanıcı düzeyinde çalışır. `test` ve `clear` için **`su admin`** ile yönetici yetkisi alın.

**Parametreler**

| Parametre | Tür | Zorunlu | Varsayılan | Açıklama |
| --- | --- | --- | --- | --- |
| `adet` | Ondalık | Hayır | 20 | `read` için 1–65535. |
| `atla` | Ondalık | Hayır | 0 | En yeni taraftan 0–65535 kayıt atlar. |
| `ilk_sıra`, `son_sıra` | Ondalık | Aralık için ikisi de | 0 ve 65534 | Sınırlar dahil, ilk ≤ son. |

**Örnekler**

**Cihazdan alınan örnek** · Olay günlüğü hazır ve gönderilmemiş kayıt yok.

```console
> iec104evtlog status
=== iec104evtlog status ==================================
  durum        : hazir
  kayit boyutu : 25 bayt (entry 29)
  kapasite     : 987  (8 sektor x 141)
  next_seq     : 205
  kayitli      : 205
  unsent       : 0
...
```

**Cihazdan alınan örnek** · Olay günlüğünden bir kayıt ve sonraki sayfa bilgisi.

```console
> iec104evtlog read 5
offset=0 count=5 (newest first)
  seq=  204 sent=1  F2 Ph1 T  I=120.4A  T=180ms  P=0 Load=1  28-10-2026 13:01:33
...
shown=5 next_offset=5 more=1
```

**Çıktı alanları**

| Alan | Birim | Açıklama |
| --- | --- | --- |
| `kayit boyutu`, `kapasite`, `kayitli` | Bayt, kayıt, kayıt | Kayıt boyu, kapasite ve mevcut kayıtlar. |
| `next_seq`, `unsent` | —, kayıt | Sonraki sıra numarası ve gönderilmemiş olay sayısı. |
| `shown`, `next_offset`, `more` | Kayıt, kayıt, — | Sayfa sonucu ve devam bilgisi. |

**Hatalar**

| Mesaj | Neden | Çözüm |
| --- | --- | --- |
| `evtlog: hazir degil (init edilmemis)` | Olay günlüğü hazır değil. | **`iec104evtlog status`** çıktısını kontrol edin. |
| `evtlog: sayfa yok veya okuma basarisiz` | Atlama sonrası sayfa yok veya okuma başarısız. | Atlama değerini ve günlük erişimini inceleyin. |
| `evtlog: okuma basarisiz` | Sayfa okunamadı. | Günlük durumunu kontrol edin. |

**Uyarılar**

> **Uyarı:** `clear` gönderilmemiş olayları da kaldırabilir. Önce gerekli kayıtları dışarı alın.

**İlgili komutlar** · **`iec104log`**, **`stats`**

<!-- pagebreak -->

# Hata mesajları dizini

Tablo, sık aranan sabit mesajları ilgili komut bölümüne bağlar. İşleme özgü
diğer mesajlar komutların **Hatalar** bölümündedir.

| Mesaj | Bakılacak bölüm |
| --- | --- |
| `Command not found` | [help](#help) ve [konsola bağlanma](#konsola-bağlanma) |
| `Command too long; rejected.` | [Notasyon](#notasyon) |
| `Permission denied` / `Permission denied.` | [su](#su), [whoami](#whoami), [passwd](#passwd), [config](#config) |
| `Authentication failed` | [su](#su) ve [passwd](#passwd) |
| `Password change failed` | [passwd](#passwd) |
| `Configuration storage busy; unchanged.` | [config](#config) |
| `Save failed; previous configuration restored in RAM.` | [config set apn](#config-set-apn) |
| `ACK verilmis envanter/canli veri yok` | [rf](#rf) |
| `Admin role required for service relocation` | [rf move](#rf-move) |
| `Abort not sent: active COMMIT group must be known` | [RF yapılandırması](#rf-yapılandırması) |
| `Not started: invalid/busy/unready; inspect pwrboard control` | [pwrboard](#pwrboard) |
| `Relay state could not be saved; command rejected` | [relay](#relay) |
| `No page or flash read failed` | [IEC 104 tanı günlüğü](#iec104elog-ve-iec104log) |
| `evtlog: hazir degil (init edilmemis)` | [iec104evtlog](#iec104evtlog) |
| `Fault log clear PARTIALLY FAILED (flash write error).` | [fltlog](#fltlog) |

<!-- pagebreak -->

# Ekler

## Sözlük

| Terim | Anlamı |
| --- | --- |
| APN | Mobil veri bağlantısının erişim noktası adı. |
| AY | RF ayırıcı cihazı. |
| EUI-64 | RF cihazının 64 bit kimliği. |
| Fider | Fazları birlikte anılan hat. |
| Kalıcı bellek | Güç kesilince yapılandırma veya kayıtları saklayan bellek. |
| MH | RF hub. |
| RTC | Gerçek zaman saati. |
| RTU | Bu kılavuzdaki uygulamayı çalıştıran saha cihazı. |
| SCP | Hub ve saha kartlarıyla mesaj alışverişinde kullanılan protokol. |

## Değişiklik geçmişi

| Tarih | Sürüm | Bölüm |
| --- | --- | --- |
| 29.11.2026 | 1.1 | Sahayı veya kalıcı kayıtları değiştiren komutlar için yönetici ön koşulu eklendi. |
| 22.11.2026 | 1.0 | Yönetici girişi, parola değiştirme ve doğrulama adımları güncellendi. |
| 21.11.2026 | 1.0 | İlk yayın. |
