---
name: hardware-test
description: >-
  Hedef cihazda firmware derleme, yükleme, debug ve cihaz üzerinde doğrulama
  işlerini yürütür. Kullanıcı debug probe, seri port veya seri konsol,
  firmware yükleme/güncelleme, kabul (acceptance) testi, boot/olay logu,
  fault testi ya da "cihaza yükle", "donanımda test et", "flash'la" gibi bir
  istekte bulunduğunda kullanılır. Projeye özel port, araç ve akışlar
  .agents/project/hardware-test-environment.md dosyasındadır. Cihaz test
  checklist'i tasarlamak için device-functional-test-designer, host birim
  testi için ceedling-test-generator kullanılır.
---

# Donanım Testi ve Debug

**Amaç:** Hedef cihazda derleme, yükleme ve doğrulama işlerini yetki
sınırları içinde, tahmine dayanmadan ve kanıt türlerini ayırarak
yürütmektir.

**Kullanım yeri:** Gerçek cihaz, debug probe veya seri konsol gerektiren
her işte kullanılmalıdır. Test checklist'i tasarlamak bu skill'in işi
değildir.

**Kurallar:** Aşağıdaki bölümlerde verilmiştir. Port, ayar, araç, komut ve
doğrulama göstergeleri gibi proje bilgileri yalnız
`.agents/project/hardware-test-environment.md` dosyasında tutulmalıdır.

## Yetki

- İşe başlamadan kök `AGENTS.md`, `.agents/project/hardware-test-environment.md`
  ve kullanıcının mevcut yetkisi okunmalıdır.
- Cihaza yükleme, reset, Flash yazma ve ayar değiştirme için açık kullanıcı
  yetkisi bulunmalıdır. Yalnız derleme veya host testi talebi bu yetkiyi
  vermez. Önceden verilmiş yetki aynı işlem için korunmalı, yeniden onay
  istenmemelidir.
- Geri dönüşü olmayan veya kartı kullanılamaz hale getirebilecek işlemler
  için her seferinde ayrı onay alınmalıdır: option byte değişikliği, okuma
  veya yazma koruması (readout/write protection), mass erase, bootloader,
  yapılandırma ya da kalibrasyon bölgesine yazma. Genel yükleme yetkisi bu
  işlemleri kapsamaz.
- `.agents/project/project-overview.md` içindeki proje kararları test
  hazırlığı sırasında kendiliğinden değiştirilmemelidir.

## Eksik ortam bilgisi

- Gereken bir değer ortam dosyasında `TODO` ise tahmin edilmemeli,
  kullanıcıya sorulmalıdır. Port, baud hızı veya programmer ayarı denenerek
  bulunmamalıdır.
- `TODO` yalnız ona bağlı adımı durdurmalıdır. Örneğin güncelleme yöntemi
  `TODO` iken derleme komutu biliniyorsa derleme yapılabilir. Cihaza hiçbir
  işlem tahmine dayanarak yapılmamalıdır.
- Kayıtlı güncelleme akışı ve programmer ayarları atlanmamalıdır. Atlanırsa
  cihaz eski imaja dönebilir veya yazma başarısız olabilir.

## Araçlar ve geçici değişiklikler

- Ortam dosyasında kayıtlı araçlar kullanılmalı, aynı işi yapan yeni betik
  yazılmamalıdır.
- Kayıtlı araç yoksa yalnız okuma yapan geçici araçlar (seri kayıt, log
  ayrıştırma) `.temp_files/` altında yazılabilir ve kullanıcıya
  bildirilmelidir. Yükleme, güncelleme, silme veya reset yapan bir araç
  kullanıcı onayı olmadan yazılmamalı ve çalıştırılmamalıdır.
- Boot logu alınacaksa seri kayıt reset'ten önce başlatılmalı, kaydın hazır
  olduğu doğrulanmalıdır.
- Test için koda geçici kanca eklendiyse kapsamı ve geri alma adımı
  önceden belirlenmelidir. Test sonunda kanca kaldırılmalı ve temiz imaj
  yeniden yüklenmelidir. Cihaz test kancalı firmware ile bırakılmamalıdır.

## Tipik akış

1. Ortam dosyasını oku; gereken `TODO` değerleri için kullanıcıya sor.
2. Kayıtlı komutla hedef imajı derle; imaj yolunu ve sürümünü kaydet.
3. Yetki varsa kayıtlı güncelleme akışıyla imajı yükle.
4. Konsol testlerini çalıştır; ham çıktıyı `.temp_files/` altına kaydet.
5. Kayıtlı doğrulama göstergelerini kontrol et.
6. Sonucu aşağıdaki biçimde raporla.

## Rapor

Rapor konuşmanın dilinde ve işin büyüklüğüne uygun yazılmalıdır. Şu
alanlar bulunmalıdır:

- çalıştırılan komutlar ve araç sürümleri;
- yüklenen imaj, yapılandırma ve firmware sürümü;
- ham log ve kayıt dosyalarının yolları;
- her kontrol için beklenen sonuç, gözlenen sonuç ve karar;
- her iddia için kanıt düzeyi: host veya hedef derleme sonucu `E2`, cihaz,
  simülatör veya HIL gözlemi `E3` (`.agents/skills/_shared/workflow-policy.md`
  bölüm 4.4);
- çalıştırılamayan adımlar, nedenleri ve cihazın son durumu.

Host testi, hedef derleme, seri konsol gözlemi ve fiziksel ölçüm ayrı
kanıtlar olarak raporlanmalıdır. Süre veya sahadaki hata olasılığı ölçüm
ya da üretici kaynağı olmadan garanti olarak sunulmamalıdır.
