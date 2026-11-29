# Teknik belge kontrolü

**Amaç:** Teknik belgenin dilini düzeltirken sayısal anlamın, kaynakların ve
kullanım koşullarının kaybolmasını önlemektir.

**Kullanım yeri:** Rehber, belirtim, protokol belgesi, datasheet veya
uygulama notu oluşturma, yeniden biçimlendirme ve içerik inceleme
isteklerinde kullanılır. Bu liste yeni bir belge ya da
ayrı inceleme raporu oluşturma talimatı değildir.

**Kurallar:**

- Kural ve rehber belgelerinde bölümler **Amaç:**, **Kullanım yeri:** ve
  **Kurallar:** etiketleriyle açılmalıdır. Belge türü ek etiket
  gerektiriyorsa etiket belge boyunca aynı adla kullanılmalıdır.
- Zorunluluk bildiren kural cümleleri `-malıdır/-melidir` biçiminde
  yazılmalıdır. Öneri ile zorunluluk aynı kalıpla yazılmamalıdır.
- Bir kural tek yerde tanımlanmalı, diğer bölümler o kurala atıf
  yapmalıdır. Aynı kural farklı sözcüklerle tekrar yazılmamalıdır.
- Protokol belgesi şu iskeleti izlemelidir: kapak sayfası, sözlük, roller,
  ortak kurallar, komut sayfaları, akışlar, zamanlama tablosu, örnekler,
  değişiklik geçmişi.
- Terim, kısaltma ve birim gösterimi için
  [terminoloji ve belge dili](terminoloji-ve-belge-dili.md) uygulanmalıdır.
- Sayısal iddiada birim, geçerli koşul ve değer türü belirtilmelidir:
  ölçülmüş, hesaplanmış, tipik veya garanti edilen sınır. Kaynak belge
  kimliği/revizyonu ve ilgili tablo/bölüm ya da gerçek ölçüm koşulları
  gösterilmelidir. Bilinmeyen değer sıfır veya tahmini bir değerle
  doldurulmamalı; mevcut açık konu düzeniyle işaretlenmelidir.
- Teknik içerik incelemesinde önce eksik bilgi ve çelişkiler, sonra
  terim/birim tutarlılığı, en son dil ele alınmalıdır. Kaynakla kod
  uyuşmuyorsa fark açıklanmalı; üslup düzenlemesiyle gizlenmemelidir.
- Datasheet'te önerilen çalışma aralığı ile mutlak maksimum değerler
  ayrılmalıdır. Ürüne uygunsa pinlerin boşta, açılışta ve reset'teki
  durumu; register erişim türü/reset değeri ve reserved alan davranışı
  kontrol edilmelidir. Tipik değer garanti gibi yazılmamalıdır.
- Protokol incelemesinde uzunluğun kapsadığı baytlar, alanların ölçeği,
  geçersiz değer davranışı ve CRC parametrelerinin tamamı kontrol
  edilmelidir. CRC tanımı polinom, başlangıç değeri, yansıtma, son XOR
  ve kapsanan baytları belirtmelidir. Örneklerin uzunluğu ve CRC'si
  mümkünse mevcut araçla doğrulanmalı; çalıştırılmamış örnek doğrulanmış
  diye sunulmamalıdır.
- Uygulama notunda kullanılan donanım/yazılım sürümü, ön koşullar,
  adımların başarı ölçütü ve çözümün geçerli olmadığı koşullar
  belirtilmelidir. Ölçüm yapılmadıysa sonuç uydurulmamalıdır.
- Şekil, tablo ve metindeki sinyal/alan adları aynı olmalıdır. Zamanlama
  diyagramındaki parametre ilgili süre tanımına bağlanmalıdır. Kaynağı
  olmayan pinout, mekanik çizim veya bağlantı şeması üretilmemelidir.
- Mevcut belgenin incelemesi istenmişse yeniden yazmak yerine konum,
  sorun ve öneri verilmelidir; düzenleme ayrıca istenmişse uygulanmalıdır.
  Özgün tedarikçi belgeleri ve yanıtları korunmalıdır.
