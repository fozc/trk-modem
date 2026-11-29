# Terminoloji ve belge dili

**Amaç:** Türkçe metinde teknik terimin, kısaltmanın, birimin ve arayüz
metninin doğru ve tutarlı seçilmesini sağlamaktır.

**Kullanım yeri:** Türkçe yanıt, belge, README, kod yorumu, commit mesajı,
kullanıcı arayüzü ve log metni yazılırken terim veya gösterim kararı
gerektiğinde kullanılır.

## Terim seçimi

Terim kararı şu sırayla verilmelidir:

1. Standart veya spesifikasyon (IEC, ISO, IEEE, protokol belgesi) bir
   terimi tanımlıyorsa o terim korunmalıdır.
2. Teknolojinin veya ürünün resmî belgesindeki terim kullanılmalıdır.
3. Mühendislik alanındaki yaygın kullanım esas alınmalıdır.
4. Yerleşik ve teknik çevrede gerçekten kullanılan Türkçe karşılık
   varsa o seçilmelidir.
5. Hedef okurun kolay anladığı biçim tercih edilmelidir.
6. Kelime kelime çeviri son seçenektir. Yalnızca sözlükte bulunan ama
   teknik çevrede kullanılmayan yapay karşılık üretilmemelidir.

Standart terim korunur, anlatım doğal Türkçe kalır. Belirsizlik
çözülemezse en yaygın kullanım seçilmeli ve belirsizlik açıkça
belirtilmelidir; uydurma bir standart kurulmamalıdır.

İngilizcesi sektörde fiilen standart olan terimler zorla çevrilmemelidir:
`firmware`, `bootloader`, `watchdog`, `callback`, `handler`, `driver`,
`middleware`, `linker`, `debugger`, `commit`, `pull request`.

Yerleşik Türkçe karşılığı olan terim de sırf teknik görünsün diye
İngilizce bırakılmamalıdır: yapılandırma (configuration), gereksinim
(requirement), arayüz (interface), başlatma (initialization), hata
yönetimi (error handling).

## İlk kullanım ve kısaltma

- Gerekli durumlarda terim ilk kullanımda `Türkçe karşılık (English Term,
  KISALTMA)` biçiminde verilmelidir: doğrudan bellek erişimi (Direct Memory
  Access, DMA). Sonraki kullanımlarda kısa biçim yeterlidir.
- Bu biçim her kelimeye uygulanmamalıdır. Terim ilk kez tanımlanıyorsa,
  ardından kısaltma kullanılacaksa veya Türkçe karşılıklar arasında
  belirsizlik varsa kullanılmalıdır.
- Hedef kitlenin bildiği çok yaygın kısaltmalar (CPU, RAM, UART, SPI,
  I²C, USB, HTTP, TCP/IP) açılımsız kullanılabilir.

## Tutarlılık

- Bir kavram için seçilen terim belge boyunca kilitlenmelidir.
  `yapılandırma` seçildiyse aynı kavram için `konfigürasyon`, `ayar` veya
  `configuration` arasında gidip gelinmemelidir.
- Teknik olarak farklı kavramlar aynı kelimeye indirgenmemelidir:
  configuration (yapılandırma), setting (ayar), parameter (parametre),
  option (seçenek), verification (doğrulama), validation (geçerlik
  denetimi). Kod adlarındaki ayrım korunmalıdır: `validate` girdinin
  sözleşmeye uygunluğunu, `verify` işlem sonucunun doğruluğunu denetler.
  İki kavram aynı belgede geçiyorsa ilk kullanımda İngilizce terim
  parantez içinde verilmelidir.
- Tutarlılık başlık, kısaltma, birim, komut, durum, hata ve API adları
  için de geçerlidir.

## Ağır ve eski sözcükler

Mevzuat veya sözleşmenin özgün terimi korunmuyorsa günlük kullanımdaki
karşılık seçilmelidir:

| Kaçınılacak | Tercih |
|---|---|
| müteakiben, akabinde | ardından, sonra |
| haizdir | sahiptir |
| istifade etmek | kullanmak |
| temin etmek | sağlamak, almak |
| vuku bulmak | oluşmak |
| icra etmek | yapmak |
| marifetiyle | aracılığıyla, kullanarak |
| binaenaleyh | bu nedenle |
| mezkûr, işbu | bu, ilgili |

## Sayı, birim ve gösterim

- Sayı ile birim arasında boşluk bırakılmalıdır: `10 ms`, `96 MHz`,
  `3,3 V`, `25 °C`.
- Türkçe metinde ondalık ayırıcı virgüldür. Kod, komut, log ve protokol
  örneklerindeki özgün gösterim değiştirilmemelidir.
- `KB` ile `KiB` gibi farklı anlamlı gösterimler birbirine
  dönüştürülmemelidir; kaynakta hangisi kullanıldıysa o korunmalıdır.

## Kod ve teknik adlar

Değişken, fonksiyon, makro, register, protokol alanı, dosya, komut, hata
kodu ve sabit adları Türkçeleştirilmemelidir. Açıklama cümlesi Türkçe
yazılır, ad aynen kalır: `flashlog_write()` çağrısı sektörü siler.

## Arayüz metni

Kullanıcı arayüzünde belge dili kullanılmamalıdır. Düğme ve komut metni
kısa ve eylem odaklı olmalıdır: `Kaydet`, `İptal`, `Bağlantıyı kes`.
"Kaydetme işlemini gerçekleştir" gibi adlaştırılmış biçimler
kullanılmamalıdır.

## Hedef kitle

- Uzman okura alan terimleri açıklamasız verilebilir.
- Karma okur kitlesinde terim ilk kullanımda kısaca açıklanmalıdır.
- Son kullanıcı metninde gereksiz teknik terim çıkarılmalı, gerekli olan
  açıklanmalıdır.

## Başlıklar

Başlık kısa ve doğrudan olmalıdır: `Hata yönetimi`, `Veri akışı`.
"Hata yönetimi konusuna ilişkin açıklamalar" gibi uzatılmış başlık
kullanılmamalıdır. Teknik belgelerde başlık tümce düzeninde (yalnız ilk
harf büyük) yazılmalıdır.
