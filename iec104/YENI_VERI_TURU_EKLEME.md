# IEC 104 yığınına yeni veri türü ekleme

**Sürüm:** 0.1  
**Tarih:** 2026-12-12

**Amaç:** Yeni IEC 104 yığınına (`iec104/` kütüphanesi ve `iec104_station/` istasyon modülü) veri noktası, izleme tipi (Type ID), komut tipi veya kalıcı kayıt türü eklerken hangi dosyada neyin değişeceğini sırasıyla göstermek.

**Kullanım yeri:** Kod değişikliğinden önce plan çıkarmak, değişikliği yaparken adımları izlemek ve kod incelemesinde eksik yeri bulmak.

**Kapsam:** Kütüphane girişi (`iec104.c`), kodlayıcılar (`iec104_asdu_builder.c`), port sözleşmesi (`iec104_port.h`), istasyon modülü (`iec104_station.c`) ve kalıcı olay günlüğü (`Application/libiec104/iec104_event_log.*`). Oturum, APCI, zamanlayıcılar ve eski motor (`Application/libiec104/iec104.c`) kapsam dışıdır.

**Ön koşul:** [IEC 104 yazılım tasarımı](IEC104_YAZILIM_TASARIMI.md) bölüm 1, 3.6, 3.10, 7.1 ve 7.2 okunmuş olmalıdır. `iec104.c` ve `iec104_station.c` dosyalarının başındaki akış haritaları çağrı sırasını gösterir.

## 1. Senaryo seçimi

| Eklenecek şey | Örnek | Senaryo |
|---|---|---|
| Var olan bir tipte (`M_SP_NA_1`, `M_SP_TB_1`, `M_ME_NC_1`, `M_ME_TF_1`) yeni nokta veya nokta ailesi | Yeni bir durum noktası, yeni bir hat ölçümü | A (bölüm 4) |
| Kütüphanenin henüz kodlamadığı bir izleme tipi | `M_DP_TB_1` (tip 31) | B (bölüm 5) |
| SCADA'dan gelen yeni bir komut tipi | `C_DC_NA_1` (tip 46), `C_SE_NC_1` (tip 50) | C (bölüm 6) |
| SCADA onayına kadar saklanan, bağlantı kopsa da kaybolmayan yeni bir olay | Yeni alarm türü | D (bölüm 7) |

Yeni tip, yeni bir veri ailesiyle birlikte geliyorsa önce B, sonra A uygulanır. Yeni kayıt türü yeni bir tip kullanıyorsa önce B uygulanır (D.4 sınırına bakılmalıdır).

## 2. Dosya ve sorumluluk haritası

| Dosya | Sorumluluk | Hangi senaryoda değişir |
|---|---|---|
| `iec104/iec104_frame.h` | Tel sabitleri, `iec104_asdu_type_t`, COT ve QOI değerleri, IOA ve CP56Time2a yardımcıları | Nadiren; Type ID listesi tamdır |
| `iec104/iec104_asdu_builder.h/.c` | İzleme yönündeki ASDU kodlayıcıları, nesne tipleri (`iec104_m_sp_na_1_t` vb.) ve en büyük nesne sayısı sabitleri | B |
| `iec104/iec104.c` | Alım, komut denetimi ve işleyicileri, sorgu (`run_interrogation()`), tip başına gönderim işlevleri (`send_m_sp_na_1()` vb.) | B, C |
| `iec104/iec104.h` | Uygulamaya açık kütüphane arayüzü; genel gönderim işlevleri (`iec104_send_m_sp_na_1()` vb.) | B (gerekirse), C (gerekirse) |
| `iec104/iec104_port.h` | Uygulamanın gerçeklediği portlar: taşıma, saat, komut, sorgu verisi, olaylar | B (tip listesi yorumu), C |
| `iec104/iec104_port.c` | İsteğe bağlı portların zayıf (weak) varsayılanları. Firmware'de derlenir; istasyon modülünün aynı adlı işlevi varsayılanın yerini alır. `test_iec104_port.c` ile sınanır | C |
| `iec104_station/iec104_station.c` | Ürün tarafı: veri kümelerini doldurur, portları gerçekler, periyodik ve kendiliğinden gönderim yapar, kalıcı kayıtları teslim eder | A, B (gerekirse), C, D |
| `iec104_station/iec104_station.h` | Ürünün çağırdığı istasyon arayüzü (`iec104_station_` önekli işlevler, olay ve kapanış nedeni tipleri) | Ürün yeni bir gönderim çağıracaksa |
| `Application/iec104_process.c` | Süreç, TX tamponu ve ayar uygulama. Ürün verisi okumaz | Genellikle değişmez |
| `Application/types.h` | IOA ayarları: hat başına `iec104_line_config_t`, istasyon `iec104_config_t`, yerel IO `iec104_local_io_config_t`; hepsi `nvram_t` içindedir | A (yeni IOA alanı gerekirse) |
| `Application/web-server/json_config.c` | Web'den gelen IOA ayarlarının okunması ve `validate_iec_addresses()` çakışma denetimi | A (yeni IOA alanı gerekirse) |
| `Application/libiec104/iec104_event_log.h/.c` | Kalıcı olay günlüğü kaydı (`iec104_event_record_t`) ve kayıt ekleme işlevleri | D |
| `Application/iec104_replay.c` | Replay süreci ve kayıt üreten `iec104_report_*()` işlevleri | D |

Derleme ve test yolları ek iş gerektirmez. `.cproject` Debug ve Release için `iec104/` ve `iec104_station/` dizinlerini kaynak yolu olarak kapsar (`iec104_port.c` dahil). `test/project.yml` `../iec104` ve `../iec104_station` dizinlerini kaynak ve include yolu olarak kapsar. Bu dizinlere eklenen yeni `.c` dosyası iki tarafta da otomatik görülür.

## 3. Ortak kurallar

**Kurallar:**

1. Aşağıdaki kararlar uygulanmadan önce kullanıcıya sorulmalıdır: kalıcı veri düzeni (`nvram_t`, `iec104_event_record_t`), istasyon arayüzü (`iec104_station.h`) ve port sözleşmesi değişikliği, sorgu yanıtındaki küme sırasının veya paketlemenin değişmesi, yeni komutun ACT_TERM ve SBO davranışı.
2. Kalıcı veri düzeni değişirse `persistent-data-change` iş akışı ve `.agents/project/project-overview.md` "Persistent-data layout" kuralları uygulanmalıdır.
3. Type ID adlarındaki `_1` (`iec104_send_m_sp_na_1()` gibi) standarda aittir ve korunmalıdır. Başka işlev adına `_1` soneki eklenmemelidir.
4. Gönderim kuyruğu eklenmemelidir. Gönderim işlevleri `iec104_send_result_t` döndürmelidir: `sent` yalnız TX'e kabul edilen nesneleri sayar, `status` neden durulduğunu söyler (`OK`, `BUSY`, `INVALID`). Pencere veya TX dolarsa kalan nesneleri çağıran sonraki turda vermelidir (tasarım belgesi 7.2).
5. Kodlanamayan nesne gönderim işlevinde loglanmalı ve atlanmalıdır; çağıran aynı indekste takılmamalıdır.
6. İstasyon modülündeki paketleme (bir aile, kullanılan bütün hatları tek veri kümesinde taşır) geçici karardır. Yeni aile aynı düzenle eklenmeli ve `fill_currents()` üstündeki NOTE yorumu geçerliliğini korumalıdır. GSM/SCADA testinden sonra eski düzene dönülebilir.
7. Arıza sorgularını (QOI 23, 24) kütüphane yürütür; istasyon yalnız veriyi `get_fault_data()` ile seçer. Yeni sorgu grubu da aynı ayrımla eklenmelidir.
8. Kod `AGENTS.md` ve `coding-standard.instructions.md` kurallarına uymalıdır: işlev en fazla 150 satır ve 5 parametre, `static` işlev ilk kullanımından önce tanımlı, yeni yorumlar ASCII Türkçe, sabit dizi boyutları `_Static_assert` ile bağlı.
9. Davranış değiştiren her adımda `iec104.c` ve `iec104_station.c` başındaki akış haritası ile [tasarım belgesi](IEC104_YAZILIM_TASARIMI.md) güncellenmeli; tasarım belgesinin sürümü artırılmalı ve bölüm 9'a satır eklenmelidir.
10. Testler mevcut Ceedling dosyalarına, mevcut belgeleme kalıbıyla (`@brief`, `On kosul`, `Yontem`, `Beklenen`, `Kaynak`) eklenmelidir. Çalışma sırasında yalnız ilgili desen çalıştırılmalıdır: `cd test && ruby -S ceedling "test:pattern[iec104]"`. Tam paket (`ruby test/run_all.rb unit`, depo kökünde) commit öncesinde bir kez çalıştırılmalıdır.
11. Eski üründe karşılığı olmayan protokol davranışında referans lib60870'tir (tasarım belgesi 8.1).

## 4. Senaryo A: Var olan tipte yeni veri noktası

**Amaç:** Kütüphanenin zaten kodladığı bir tipte yeni nokta veya nokta ailesini sorguya, periyodik yayına ya da kendiliğinden gönderime bağlamak. Kütüphane değişmez; iş istasyon modülündedir.

### A.1 Adımlar

1. **IOA kaynağını belirleyin.** IOA'lar `Application/types.h` içindeki ayar yapılarından gelir:
   - Hat ve faz başına nokta: `iec104_line_config_t` (`line->iec104.anlik_akim[phase]` gibi).
   - İstasyon başına tek nokta: `iec104_config_t` (`ioa_aku_uyarisi`, `ioa_modem_reset`).
   - Yerel röle ve DIN: `iec104_local_io_config_t` (`relay[]`, `din[]`).
   - Sabit aralık: `iec104_config.h` içindeki sabitler (`IEC104_ALARM_ACK_IOA_FIRST` gibi).

   Var olan alan yetmiyorsa yeni alan bu yapılara eklenir. Üç yapı da `nvram_t` içindedir; kural 3.2 uygulanır. Web tarafında alanın okunması ve `validate_iec_addresses()` içindeki çakışma listesine eklenmesi gerekir.
2. **IOA çakışma denetimine ekleyin.** `is_ioa_used()` istasyon modülünün kullandığı bütün IOA'ları bilir; röle/DIN çakışması (`is_relay_or_din_ioa_used()`) ve alarm onayı aralığı (`iec104_station_is_alarm_ack_range_available()`) bu işlevi kullanır. İstasyon başına IOA işlevin başındaki eşitlik denetimine, hat başına IOA `points[]` dizisine eklenir. Ardışık blok kaplayan IOA (arıza kayıtları gibi) `ioa_in_range()` ile denetlenir.
3. **Veriyi okuyacak servisi belirleyin.** İstasyon modülü ürün verisini servislerden doğrudan okur: hat verisi `rf_get_phase_data()`, batarya `power_board_get_snapshot()`, dijital girişler `digital_input_get_all()`. Yeni nokta da ilgili servisin mevcut işlevinden okunur; donanıma servis sınırından erişilir. Veri yoksa nokta geçersiz kaliteyle (IV=1) gönderilir; yeni aile de `read_state()` içindeki `IEC104_QDS_INVALID` başlangıcını ve ailenin kendi kalite kuralını izlemelidir.
4. **Veri kümesini ekleyin.**
   - Hat başına durum ailesi: `data_set_t` enum'una yeni değer, `get_state_ioas()` ve `fill_states()` içindeki `switch`'lere birer `case`. `fill_states()` zaman etiketli ve etiketsiz nesneyi `is_timed` ile seçer.
   - Hat başına ölçüm ailesi: `fill_currents()` örneği izlenerek yeni bir `fill_<aile>()` yazılır.
   - Sabit sayıda tek nokta: `fill_din_states()` veya `read_battery_point()` örneği izlenir.

   **ÖNEMLİ:** `data_set_t` değeri sorgudaki `data_index` değeridir ve küme gönderim sırasını belirler. Yeni değer araya eklenirse sorgu yanıtının sırası değişir (kural 3.1). Eski motorun sırası korunacaksa değer `DATA_SET_COUNT` öncesine eklenir.
5. **Tampon sınırını denetleyin.** Bütün kümeler `station.data_objects` birleşimini (`data_objects_t`) paylaşır; her dizi `DATA_SET_MAX_OBJECTS` (`MAX_POWER_LINE_COUNT * PHASE_MAX`, bugün 7 × 3 = 21) nesnelidir. Hat × faz ailesi bu sınıra zaten eşittir. Sayısı başka bir sabitten gelen ailede `IEC104_DIN_COUNT` örneğindeki gibi `_Static_assert(DATA_SET_MAX_OBJECTS >= <SAYI>, "...")` eklenir. Sayısı çalışma anında değişen kümede (arıza kayıtları gibi) döngü `count < DATA_SET_MAX_OBJECTS` ile sınırlanır.
6. **Sorguya bağlayın.**
   - `iec104_get_interrogation_data()` içindeki `switch`'e `case` eklenir: `type_id` ve `object_count` atanır. QOI 20 zaman etiketsiz, grup sorguları zaman etiketli tip kullanır (`is_timed`).
   - Kümenin hangi QOI'de gideceği `is_data_set_in_qoi()` ile belirlenir.
   - Yeni bir grup (ör. QOI 25) desteklenecekse `iec104_is_interrogation_supported()` aralığı genişletilir ve grup `iec104_get_interrogation_data()` içinde yönlendirilir.
   - Sorguya girmeyen veya verisi olmayan küme `object_count = 0` ile döner; kütüphane sıradakini ister. Aynı `data_index` için nesne sırası ve sayısı çağrılar arasında değişmemelidir (`iec104_get_interrogation_data()` sözleşmesi).
7. **Periyodik yayına bağlayın (gerekiyorsa).** Periyodik yayının aileleri `iec104_get_publish_data()` içindeki `periodic_sets` dizisinde sırayla durur: akım, enerji, yük akımı, RF. Yeni aile bu diziye eklenir; aile `fill_states()` ile okunmuyorsa aynı işlevdeki tip ve okuma seçimine bir dal eklenir. Bölmeyi, pencereyi ve kaldığı yeri kütüphane (`iec104_publish()`) yönetir; istasyon ofset tutmaz. Port yalnız veriyi okumalıdır; sayaç veya bayrak değiştirmemelidir.
8. **Kendiliğinden gönderime bağlayın (gerekiyorsa).**
   - Değişince gönderilecek tek nokta: `send_battery_warning()` örneği izlenir ve `iec104_station_poll()` Adım 6 içinde, `iec104_can_send_data()` kapısının altında çağrılır. Son değer yalnız gönderim nesneyi kabul edince güncellenir.
   - Ürünün çağırdığı istasyon işlevi: `iec104_station_send_din_states()` veya `iec104_station_send_rf_communication_states()` örneği izlenir.
9. **Belgeleri güncelleyin.** `iec104_station.c` akış haritası, tasarım belgesi 3.10 (küme tablosu) ve 7.1 güncellenir (kural 3.9).

### A.2 Doğrulama (testler)

`test/iec104/test_iec104_station.c` gerçek kütüphaneyle (`iec104.c`, oturum, kodlayıcı) ve sahte platformla (`iec104_platform_fake.c`) çalışır; doğrulama hattaki çerçeveler üzerinden yapılır.

- Sorgu: ilgili QOI ile sorgu gönderilir; yeni kümenin doğru sırada, doğru tip, COT, nesne sayısı ve ilk IOA ile gittiği denetlenir (`test_station_interrogation_sends_all_data_sets_untimed` örneği). Kümeye girmemesi gereken QOI ayrıca denetlenir.
- Eksik veri: servis veri vermediğinde nokta IV=1 ile mi gidiyor, yoksa küme boş mu dönüyor; hangisi seçildiyse o denetlenir.
- Çakışma: yeni IOA bir röle veya DIN IOA'sıyla aynıyken iki rölenin de reddedildiği denetlenir (`test_relay_used_as_line_point_rejects_both_relays` örneği).
- Periyodik yayın: aralık dolunca yeni ailenin sırasıyla gittiği ve pencere dolunca kaldığı nesneden sürdüğü denetlenir (`test_periodic_update_resumes_after_tx_reject` örneği).
- Sınır: en fazla nesneli kümede tamponun taşmadığı ve kümenin birden çok ASDU'ya bölündüğü denetlenir.

### A.3 Kontrol listesi

- [ ] IOA alanı var veya eklenmesi onaylandı; kalıcı düzen değiştiyse kural 3.2 uygulandı.
- [ ] IOA `is_ioa_used()` ve `validate_iec_addresses()` listelerinde.
- [ ] `data_set_t` sırası bilinçli seçildi; sorgu sırası değiştiyse onay alındı.
- [ ] `get_interrogation_data` `switch`'i, `is_data_set_in_qoi()` ve gerekiyorsa `get_state_ioas()`/`fill_states()` güncellendi.
- [ ] Tampon sınırı `_Static_assert` veya döngü sınırıyla korunuyor.
- [ ] Periyodik ve kendiliğinden gönderim kapı (`iec104_can_send_data()`) altında.
- [ ] Akış haritası ve tasarım belgesi güncellendi; `test:pattern[iec104]` geçti.

### A.4 Sık hatalar

- IOA `is_ioa_used()` listesine eklenmez; röle veya DIN ile çakışma komut anında yakalanmaz.
- `data_set_t` değeri araya eklenir; QOI 20 yanıtının sırası sessizce değişir.
- Küme için seçilen `type_id`, `send_data_set()` içinde `case`'i olmayan bir tiptir; sorgu olumsuz ACT_TERM ile biter.
- Callback yokken nesne `{0}` ile doldurulur; SCADA geçersiz yerine geçerli 0 değeri görür.
- Yeni aile `iec104_get_publish_data()` içindeki `periodic_sets` dizisine eklenmez; aile sorguda görünür ama periyodik yayında hiç gitmez.
- Yayın portu veri okumak dışında iş yapar (sayaç sıfırlar, bayrak kurar); pencere dolduğunda port aynı küme için yeniden çağrıldığından bu iş yinelenir.

## 5. Senaryo B: Yeni izleme tipi (Type ID)

**Amaç:** Kütüphaneye yeni bir izleme tipi eklemek. Örnek olarak `M_DP_TB_1` (tip 31, çift nokta ve CP56Time2a) kullanılır. Bu tip bugün ürün tarafından çağrılmadığı için eklenmemiştir (tasarım belgesi 7.1, sürüm 0.40); aşağıdaki kod yol gösterici iskelettir.

Gerçek örnek `M_ME_NC_1` kodlayıcısıdır: `3c240d2` kodlayıcıyı, nesne tipini, en büyük sayı sabitini, port tip listesini ve testleri ekledi; `3d4f52f` ortak gönderim döngüsünü tip başına `send_m_*()` işlevlerine çevirdi. Bugünkü yapıda yeni tip aşağıdaki adımlarla eklenir.

### B.1 Adımlar

1. **Nesne yapısını ve en büyük nesne sayısını tanımlayın** (`iec104_asdu_builder.h`). Sayı APDU sınırından hesaplanır: APDU en fazla 255 bayttır (`IEC104_APDU_MAX_LEN`). APCI 6 bayt düşülünce ASDU en fazla 249 bayt (`IEC104_ASDU_MAX_LEN`), başlık 6 bayt (`IEC104_ASDU_HEADER_LEN`) düşülünce gövde 243 bayt kalır. `M_DP_TB_1` nesnesi SQ=0 ile IOA[3] + DIQ[1] + CP56Time2a[7] = 11 bayttır; 243 / 11 = 22 nesne sığar.

   ```c
   /* SQ=0 ile tek ASDU'ya sigan cift nokta sayisi: nokta IOA[3] + DIQ[1] + CP56Time2a[7]. */
   #define IEC104_M_DP_TB_1_MAX_POINTS    ((IEC104_ASDU_MAX_LEN - IEC104_ASDU_HEADER_LEN) / \
                                           (IEC104_IOA_LEN + 1U + IEC104_CP56TIME2A_LEN))

   /** @brief M_DP_TB_1 nesnesindeki IOA, cift nokta degeri, kalite ve zaman etiketi. */
   typedef struct
   {
       uint32_t            ioa;
       uint8_t             value;      /* DPI: 0 ara durum, 1 OFF, 2 ON, 3 belirsiz. */
       uint8_t             quality;    /* DIQ ust dort biti (BL, SB, NT, IV); 2-3 numarali bitler ayrilmistir. */
       iec104_cp56time2a_t timestamp;
   } iec104_m_dp_tb_1_t;

   /**
    * @brief M_DP_TB_1 (zaman etiketli cift nokta) ASDU'sunu kodlar.
    * @param[in] header COT, T, OA ve CA alanlari okunur. Type ID, nesne sayisi, SQ ve payload alanlari kullanilmaz.
    * @param[in] points Kodlanacak noktalar; her nokta kendi IOA'sini tasir (SQ=0).
    * @param[in] point_count Nokta sayisi; en fazla IEC104_M_DP_TB_1_MAX_POINTS.
    * @param[out] asdu Hedef tampon. points ile ortusmemelidir.
    * @param[in] asdu_size Hedef tamponun bayt sayisi.
    * @return Yazilan ASDU bayt sayisi. Hatada 0 doner ve hedef tampona yazilmaz.
    */
   size_t iec104_asdu_build_m_dp_tb_1(const iec104_asdu_header_t *header, const iec104_m_dp_tb_1_t *points,
                                      size_t point_count, uint8_t *asdu, size_t asdu_size);
   ```

   DIQ bit düzeni IEC 60870-5-101 7.2.6.2'dedir: bit 0-1 DPI, bit 2-3 ayrılmış, bit 4-7 BL, SB, NT, IV. Kalite bitleri SIQ ile aynı yerdedir.
2. **Kodlayıcıyı yazın** (`iec104_asdu_builder.c`). Yapı `iec104_asdu_build_m_me_nc_1()` ile aynıdır: önce boy sınırı, sonra bütün nesnelerin denetimi, sonra başlık, en son nesneler. Hata durumunda hedef tampona yazılmaz. Zaman denetimi `iec104_asdu_build_m_sp_tb_1()` içindekiyle aynıdır.

   ```c
   /* Cift nokta: DIQ'nun en dusuk iki biti deger (DPI), ust dort biti kalitedir. */
   #define DIQ_LEN             1U
   #define DIQ_VALUE_MASK      0x03U

   size_t iec104_asdu_build_m_dp_tb_1(const iec104_asdu_header_t *header, const iec104_m_dp_tb_1_t *points,
                                      size_t point_count, uint8_t *asdu, size_t asdu_size)
   {
       if ((header == NULL) || (points == NULL) || (asdu == NULL) || (point_count == 0U)) {
           return 0U;
       }

       /* Adim 1: Boy siniri. Sayi carpimdan once sinirlanir. */
       if (point_count > IEC104_M_DP_TB_1_MAX_POINTS)
       {
           IEC104_LOG_WARN("IEC104 M_DP_TB_1: Nokta sayisi siniri asiyor, sinir=%u\r\n",
                      (unsigned int)IEC104_M_DP_TB_1_MAX_POINTS);

           return 0U;
       }

       size_t body_len = point_count * (IEC104_IOA_LEN + DIQ_LEN + IEC104_CP56TIME2A_LEN);

       if ((IEC104_ASDU_HEADER_LEN + body_len) > asdu_size)
       {
           IEC104_LOG_WARN("IEC104 M_DP_TB_1: Hedef tampon kisa, gereken=%u\r\n",
                      (unsigned int)(IEC104_ASDU_HEADER_LEN + body_len));

           return 0U;
       }

       /* Adim 2: Butun noktalar ve zaman etiketleri yazmadan once denetlenir. */
       for (size_t point_index = 0U; point_index < point_count; point_index++)
       {
           const iec104_m_dp_tb_1_t  *point     = &points[point_index];
           const iec104_cp56time2a_t *timestamp = &point->timestamp;
           bool is_time_encodable = (timestamp->status == IEC104_CP56TIME2A_SOURCE_INVALID) ||
                                    ((timestamp->status == IEC104_CP56TIME2A_VALID) &&
                                     iec104_frame_is_cp56time2a_valid(timestamp));

           if (!is_time_encodable || (point->ioa > IEC104_IOA_MAX) || (point->value > DIQ_VALUE_MASK) ||
               ((point->quality & (uint8_t)~SIQ_QUALITY_MASK) != 0U))
           {
               IEC104_LOG_WARN("IEC104 M_DP_TB_1: Nokta %u kodlanamaz, IOA=0x%06lX\r\n", (unsigned int)point_index,
                          (unsigned long)point->ioa);

               return 0U;
           }
       }

       /* Adim 3: Baslik yazilir; bu tip yalniz SQ=0 ile kodlanir. */
       iec104_asdu_header_t fields     = *header;
       size_t               byte_index = 0U;

       fields.type_id      = IEC104_ASDU_TYPE_M_DP_TB_1;
       fields.is_sequence  = false;
       fields.object_count = (uint8_t)point_count;   /* Boy siniri en fazla 22 noktaya izin verir. */
       fields.payload      = NULL;
       fields.payload_len  = 0U;

       if (!iec104_frame_build_asdu(&fields, asdu, asdu_size, &byte_index)) {
           return 0U;
       }

       /* Adim 4: Noktalar teldeki sirayla yazilir: IOA, DIQ, zaman. */
       for (size_t point_index = 0U; point_index < point_count; point_index++)
       {
           iec104_frame_write_ioa(&asdu[byte_index], points[point_index].ioa);
           byte_index += IEC104_IOA_LEN;
           asdu[byte_index] = (uint8_t)(points[point_index].quality | points[point_index].value);
           byte_index += DIQ_LEN;
           iec104_frame_write_cp56time2a(&points[point_index].timestamp, &asdu[byte_index]);
           byte_index += IEC104_CP56TIME2A_LEN;
       }

       IEC104_LOG("IEC104 M_DP_TB_1: Kodlandi, COT=%u nokta=%u\r\n", (unsigned int)header->cause,
             (unsigned int)point_count);

       return byte_index;
   }
   ```

   `SIQ_QUALITY_MASK` (0xF0) aynı dosyada tanımlıdır. Tip SQ=1 ile de gerekiyorsa `iec104_asdu_build_m_sp_tb_1()` içindeki SQ dalı izlenir.
3. **Tip başına gönderim işlevini yazın** (`iec104.c` bölüm 5). İşlev, `send_m_sp_tb_1()` işlevinin tip adları değiştirilmiş kopyasıdır ve aynı üç adımı izler: kodla (sığmazsa tek nesneye in), kodlanamayan nesnede `INVALID` ile dur, I çerçevesi olarak gönder (reddedilirse `BUSY`). Kodlanamayan nesneyi atlama kararı çağırandadır: sorgu ve yayın için `send_data_set()` atlar, uygulama kendi karar verir. `send_data_set()` bölüm 6'da olduğu için bu işlev ondan önce, bölüm 5'te tanımlanır.

   ```c
   /* Zaman etiketli cift nokta (M_DP_TB_1). */
   static iec104_send_result_t send_m_dp_tb_1(const iec104_asdu_header_t *header, const iec104_m_dp_tb_1_t *points,
                                              size_t point_count)
   {
       iec104_send_result_t result = { .status = IEC104_SEND_OK };
       size_t               done_count = 0U;

       while (done_count < point_count)
       {
           uint8_t asdu[IEC104_ASDU_MAX_LEN];
           size_t  chunk_count = point_count - done_count;

           if (chunk_count > IEC104_M_DP_TB_1_MAX_POINTS) {
               chunk_count = IEC104_M_DP_TB_1_MAX_POINTS;
           }

           /* Adim 1 */
           size_t asdu_len = iec104_asdu_build_m_dp_tb_1(header, &points[done_count], chunk_count, asdu, sizeof(asdu));

           if ((asdu_len == 0U) && (chunk_count > 1U))
           {
               chunk_count = 1U;
               asdu_len    = iec104_asdu_build_m_dp_tb_1(header, &points[done_count], chunk_count, asdu, sizeof(asdu));
           }

           /* Adim 2 */
           if (asdu_len == 0U)
           {
               result.status = IEC104_SEND_INVALID;
               break;
           }

           /* Adim 3 */
           if (!iec104_session_send_asdu(&context.session, asdu, asdu_len))
           {
               result.status = IEC104_SEND_BUSY;
               break;
           }

           done_count += chunk_count;
       }

       result.sent = done_count;

       return result;
   }
   ```

   Bölüm 5'in başındaki "Asagidaki dort islev" yorumu yeni işlev sayısına göre düzeltilir.
4. **Sorguya bağlayın** (`iec104.c`, `send_data_set()`). Bu `case` eklenmezse istasyonun bu tipte verdiği küme sorguyu olumsuz ACT_TERM ile bitirir.

   ```c
               case IEC104_ASDU_TYPE_M_DP_TB_1:
               {
                   const iec104_m_dp_tb_1_t *points = data->objects;

                   result = send_m_dp_tb_1(header, &points[done_count], count);
               }
               break;
   ```

   `iec104_port.h` içindeki `iec104_data_set_t` yorumunda `type_id` ve `objects` için izin verilen tip listesi güncellenir.
5. **Genel gönderim işlevini ekleyin (yalnız kendiliğinden gönderim gerekiyorsa).** Dört mevcut tipin de genel işlevi vardır; yeni tip yalnız sorguda gerekiyorsa bu adım atlanır. Gerekiyorsa işlev `iec104.c` bölüm 9'da, `make_data_header()` sonrasında tanımlanır ve `iec104.h` içinde Doxygen ile bildirilir.

   ```c
   iec104_send_result_t iec104_send_m_dp_tb_1(uint8_t cause, const iec104_m_dp_tb_1_t *points, size_t point_count)
   {
       if ((points == NULL) && (point_count != 0U)) {
           return (iec104_send_result_t){ .status = IEC104_SEND_INVALID };
       }

       if (!iec104_can_send_data()) {
           return (iec104_send_result_t){ .status = IEC104_SEND_BUSY };
       }

       const iec104_asdu_header_t header = make_data_header(cause);

       return send_m_dp_tb_1(&header, points, point_count);
   }
   ```

   ```c
   /**
    * @brief M_DP_TB_1 (zaman etiketli cift nokta) gonderir; diziyi gerekirse birden fazla I cercevesine boler.
    * @param[in] cause Iletim nedeni.
    * @param[in] points Gonderilecek noktalar (SQ=0).
    * @param[in] point_count Nokta sayisi.
    * @return Bkz. iec104_send_result_t.
    */
   iec104_send_result_t iec104_send_m_dp_tb_1(uint8_t cause, const iec104_m_dp_tb_1_t *points, size_t point_count);
   ```

   Eski başlıkta `iec104_send_M_DP_TB_1_spontan()` bildirimi vardır; istasyon modülü bunu gerçeklemez ve ürün çağırmaz. Ürün bu adı kullanacaksa istasyon modülünde yeni işlevle gerçeklenmesi ayrı karardır.
6. **İstasyon tamponuna ekleyin (istasyon bu tipte küme verecekse).** `data_objects_t` birleşimine `iec104_m_dp_tb_1_t m_dp_tb_1[DATA_SET_MAX_OBJECTS];` üyesi eklenir; küme Senaryo A ile bağlanır.
7. **Akış haritalarını ve belgeleri güncelleyin.** `iec104.c` akış haritasındaki `iec104_send_m_*()` bölümü, `iec104_asdu_builder.h` dosya başlığındaki tip listesi, tasarım belgesi 3.6 (kodlama kuralları ve sınırlar), 3.10 ("Veri" satırındaki tip listesi) ve genel işlev eklendiyse 7.2 tablosu güncellenir (kural 3.9).

### B.2 Doğrulama (testler)

- `test/iec104/test_iec104_asdu_builder.c`: Tel vektörü testi eklenir. Örnek: COT=3, OA=7, CA=1, IOA=0x010203, DPI=2 (ON), kalite IV ve kaynağı geçersiz zaman için beklenen baytlar (onaltılık) `1F 01 03 07 01 00 03 02 01 82 00 00 80 00 00 00 00` olur (17 bayt; elle hesaplandı, test yazılınca doğrulanmalıdır). Geçerli bir zamanla SU bitinin korunması ayrıca denetlenir.
- Aynı dosyada geçersiz girdi testi: 23 nokta, DPI=4, ayrılmış DIQ biti (0x04), IOA=0x1000000, `INVALID_FIELDS` zaman, bir bayt kısa tampon ve `NULL` dizi 0 döndürmeli ve hedef tampon değişmemelidir (`test_m_me_nc_1_rejects_invalid_input_without_writing` örneği). 22 nokta 6 + 22 × 11 = 248 bayt yazmalıdır.
- `test/iec104/test_iec104.c`: Genel işlev eklendiyse bölme (23 nokta 22 + 1 nesnelik iki çerçeve), pencere dolunca kabul edilen sayının dönmesi, kapı kapalıyken 0 dönmesi ve kodlanamayan noktanın atlanması denetlenir (`test_send_m_sp_tb_1_splits_points_into_frames`, `test_send_reports_accepted_count_when_window_fills`, `test_send_skips_unencodable_point_and_continues` örnekleri).
- `test/iec104/test_iec104_command.c`: Sorgu portu yeni tipi verdiğinde ACT_CON, veri ve olumlu ACT_TERM sırası; büyük kümenin bölünmesi denetlenir (`test_interrogation_splits_large_data_set_into_frames` örneği).

### B.3 Kontrol listesi

- [ ] En büyük sayı sabiti 243 baytlık gövdeden hesaplanıyor; testte sayısal değeri sabitleniyor.
- [ ] Kodlayıcı hatada hedef tampona yazmıyor.
- [ ] `send_m_<tip>()` bölüm 5'te, `send_data_set()` içinde `case` var.
- [ ] `iec104_port.h` tip listesi yorumu güncel.
- [ ] Genel işlev yalnız gerekiyorsa eklendi; eklendiyse başlıkta bildirildi.
- [ ] İstasyon birleşimine üye eklendi (gerekiyorsa).
- [ ] Akış haritası, kodlayıcı dosya başlığı ve tasarım belgesi güncellendi.

### B.4 Sık hatalar

- `send_data_set()` içine `case` eklenmez; kodlayıcı testleri geçer ama sorgu olumsuz ACT_TERM ile biter.
- En büyük sayı SQ=1 düzenine göre hesaplanır, kodlayıcı SQ=0 yazar; ASDU 249 baytı aşar ve kodlama her parçada başarısız olur.
- Tip numarası yerine nesne boyutu karıştırılır; `objects` dizisi yanlış tipe çevrilir. `type_id` ile `objects` tipi aynı `case` içinde eşleşmelidir.
- Kodlayıcı nesneleri yazarken denetler; hatalı nesnede tamponda yarım ASDU kalır.

## 6. Senaryo C: Yeni komut tipi

**Amaç:** SCADA'dan gelen yeni bir komut tipini denetlemek, uygulamaya iletmek ve yanıtlamak. Örnek `C_DC_NA_1` (çift komut, tip 46) üzerinden verilir; `C_SE_NC_1` farkları C.2'dedir.

### C.1 Adımlar

0. **Tipi ürünün destek listesine ekleyin.** `iec104_station.c` içindeki `iec104_is_type_supported()` `switch`'ine `case` eklenir. Eklenmezse kütüphane tipi işleyebilse de komut COT 44 ile reddedilir.
1. **Yapısal başlık denetimini kontrol edin.** `is_command_header_valid()` tek nesne şartını oturum kabulünden önce uygular; ihlal bağlantıyı `INVALID_FRAME` ile kapatır. Şart, `get_command_rule()` içinde kuralı olan tiplere kendiliğinden uygulanır; ayrı liste yoktur. `C_DC_NA_1` kuralı eklenene kadar bu işlevde adıyla geçer; kural eklenince o koşul kaldırılır.
2. **Komut kuralını ekleyin** (`get_command_rule()`). Gövde boyu sabiti dosya başındaki gruba eklenir: `#define C_DC_NA_1_BODY_LEN (IEC104_IOA_LEN + 1U)`. Genel adres (65535) kabul edilmeyecekse `accepts_broadcast` false kalır; tek komutta da böyledir.

   ```c
           case IEC104_ASDU_TYPE_C_DC_NA_1:
               /* IOA'yi uygulama tanir (handle_c_dc_na_1). */
               rule->body_len = C_DC_NA_1_BODY_LEN;
           break;
   ```

   Ortak ret sırası kodda sabittir ve yeni tip için de geçerlidir: tip (COT 44), CA (46), gövde boyu (44), COT (45), T veya P/N biti (olumsuz ACT_CON), IOA (47). Tipe özel IOA reddi işleyicide yapılır.
3. **İşleyiciyi yazın** (`handle_c_dc_na_1()`, bölüm 3). Sıra `handle_c_sc_na_1()` ile aynıdır: IOA (port tanımıyorsa COT 47), niteleyici, SBO, uygulama çağrısı, yanıt. DCO'da QU ve S/E bitleri SCO ile aynı yerdedir; `SCO_QUALIFIER_SHIFT`, `SCO_QUALIFIER_MASK` ve `SCO_SELECT_BIT` kullanılabilir. DCS 0 ve 3 izinli değildir.

   ```c
   /* DCO (cift komut) bitleri: bit0-1 DCS, bit2-6 QU, bit7 select. DCS 0 ve 3 izinli degildir. */
   #define DCO_STATE_MASK          0x03U
   #define DCS_OFF                 1U
   #define DCS_ON                  2U

   static void handle_c_dc_na_1(iec104_asdu_header_t *reply, uint32_t now_ms)
   {
       const uint32_t ioa         = iec104_frame_read_ioa(reply->payload);
       const uint8_t  dco         = reply->payload[IEC104_IOA_LEN];
       const uint8_t  state       = dco & DCO_STATE_MASK;
       const uint8_t  qualifier   = (dco >> SCO_QUALIFIER_SHIFT) & SCO_QUALIFIER_MASK;
       const uint8_t  originator  = reply->originator_address;
       const bool     value       = (state == DCS_ON);
       const bool     is_select   = (dco & SCO_SELECT_BIT) != 0U;
       const char     *outcome    = "kabul";
       bool           is_accepted = false;

       if (!iec104_is_c_dc_na_1_supported(ioa))
       {
           IEC104_LOG_WARN("IEC104 C_DC_NA_1: IOA=%lu tanimli degil, COT=47\r\n", (unsigned long)ioa);
           (void)send_reply(reply, IEC104_FRAME_COT_UNKNOWN_IOA, true, false);

           return;
       }

       if (((state != DCS_OFF) && (state != DCS_ON)) ||
           ((qualifier != QU_NO_PULSE_DEFINED) && (qualifier != QU_PERSISTENT_OUTPUT)))
       {
           outcome = "DCS veya QU desteklenmiyor";
       }
       else if (is_select && !context.config.is_sbo_active)
       {
           outcome = "SBO kapali";
       }
       else if (is_select)
       {
           is_accepted = save_select(ioa, originator, value, now_ms);
           outcome     = is_accepted ? "secildi" : "select tablosu dolu";
       }
       else if (context.config.is_sbo_active && !take_select(ioa, originator, value))
       {
           outcome = "eslesen select yok";
       }
       else
       {
           is_accepted = iec104_execute_c_dc_na_1(ioa, value);
           outcome     = is_accepted ? "uygulandi" : "uygulama reddetti";
       }

       IEC104_LOG("IEC104 C_DC_NA_1: IOA=%lu DCS=%u select=%u OA=%u: %s\r\n", (unsigned long)ioa, (unsigned int)state,
             (unsigned int)is_select, (unsigned int)originator, outcome);
       (void)send_reply(reply, IEC104_FRAME_COT_ACT_CON, !is_accepted, is_accepted && !is_select);
   }
   ```

   **ÖNEMLİ:** `select_t` kaydı Type ID tutmaz. Aynı IOA hem `C_SC_NA_1` hem `C_DC_NA_1` ile kabul edilecekse bir tipin select'i diğer tipin execute'u ile eşleşir. Bu durumda `select_t` yapısına tip alanı eklenmeli ve `save_select()` ile `take_select()` tipi karşılaştırmalıdır (kural 3.1).
4. **İşleyiciyi dağıtıma bağlayın** (`handle_command()` Adım 3).

   ```c
           case IEC104_ASDU_TYPE_C_DC_NA_1:
               handle_c_dc_na_1(&reply, now_ms);
           break;
   ```

   Yeni tip için `is_command_header_valid()` de denetlenmelidir (adım 1). İşlev 150 satır sınırına yaklaşırsa kural tablosu ayrı bir `static` işleve alınır.
5. **Yanıtı doğru seçin.** Yanıt her zaman `send_reply()` ile yanıt yuvasından gider; yuva doluyken gelen yeni I çerçevesi bağlantıyı `REPLY_OVERLOAD` ile kapatır.
   - Kabul: `COT 7` (ACT_CON), P/N=0.
   - Uygulama veya niteleyici reddi: `COT 7`, P/N=1.
   - ACT_TERM: `send_reply()` son parametresi `true` ise oturum, olumlu ACT_CON TX'e kabul edilince aynı ASDU'yu `COT 10` ile gönderir. Tek komutta yalnız kabul edilen execute ACT_TERM alır; select, saat, test ve reset komutları almaz. Yeni tipte bu seçim kural 3.1'e tabidir.
   - Olumsuz COT'lar: 44 bilinmeyen tip veya hatalı gövde boyu, 45 bilinmeyen COT, 46 bilinmeyen CA, 47 bilinmeyen IOA. Değerler `iec104_frame_cot_t` içindedir.
6. **Port işlevlerini ekleyin** (`iec104_port.h`). Komut portunun adı Type ID'yi taşır (dosya başlığındaki kural). Doxygen `iec104_is_c_sc_na_1_supported()` ve `iec104_execute_c_sc_na_1()` örneğini izler; `@pre` satırı (beklemeden döner, oturuma yeniden girilmez) korunur.

   ```c
   bool iec104_is_c_dc_na_1_supported(uint32_t ioa);
   bool iec104_execute_c_dc_na_1(uint32_t ioa, bool value);
   ```

   Port sözleşmesi değişikliğidir (kural 3.1).
7. **Varsayılanı ekleyin** (`iec104/iec104_port.c`). Yeni port işlevi `IEC104_PORT_DEFAULT` ile, `false` döndüren gövdeyle ve port edilirken neye bağlanacağını anlatan tek satırlık yorumla eklenir.
8. **İstasyonda gerçekleyin** (`iec104_station.c`, "iec104_port.h gerceklemesi" bölümü). `iec104_is_c_sc_na_1_supported()` örneği izlenir: IOA 0 kullanılmıyor sayılır, IOA yerel ayarda tanımlı olmalıdır, `is_relay_or_din_ioa_used()` benzeri çakışma denetimi yapılır, uygulama callback'i (`iec104_station_io_t`) yoksa `false` döner. Yeni callback eski API değişikliğidir. Komutun IOA'sı Senaryo A adım 1-2 ile ayar yapısına ve `is_ioa_used()` listesine eklenir.
9. **Akış haritalarını ve belgeleri güncelleyin.** `iec104.c` akış haritasındaki `handle_command()` altına yeni işleyici, `iec104_station.c` akış haritasındaki port listesine yeni port eklenir. Tasarım belgesine komut için bölüm 3.5 veya 3.7 benzeri bir alt bölüm eklenir (kural 3.9).

### C.2 `C_SE_NC_1` farkları

- Gövde IOA[3] + IEEE 754 değer[4] + QOS[1] = 8 bayttır. QOS bit 7 S/E, bit 0-6 QL'dir.
- `iec104_frame.h` içinde kayan nokta okuyucu yoktur. Değer `memcpy` ile, little-endian sırayla okunmalıdır (CS-9.12); kodlayıcıdaki `write_float_little_endian()` karşılığı bir okuyucu eklenir.
- NaN ve sonsuz değer `isfinite()` ile reddedilmelidir (CS-5.4).
- `select_t` yalnız `bool value` tutar. Ayar noktası için SBO gerekiyorsa select kaydına değer alanı eklenmesi bir tasarım kararıdır (kural 3.1).
- Tip `is_command_header_valid()` listesinde yoktur; eklenmezse çok nesneli istek bağlantıyı kapatmaz, gövde boyu farkıyla COT 44 alır.

### C.3 Doğrulama (testler)

- `test/iec104/test_iec104_command.c`: `setUp` içindeki port `_Stub` listesine yeni port işlevleri eklenir; eklenmezse CMock beklenmeyen çağrıda testi düşürür. Kabul (ACT_CON ve ACT_TERM), uygulama reddi (olumsuz ACT_CON, ACT_TERM yok), tanımsız IOA (COT 47, port execute çağrılmaz), DCS 0 ve 3, desteklenmeyen QU, SBO açıkken select/execute eşleşmesi ve süre dolumu denetlenir (`test_select_then_execute_runs_command_once_when_sbo_on`, `test_unsupported_qualifier_and_reserved_bit_are_rejected` örnekleri).
- Aynı dosyada ret sırası: tip, CA, gövde boyu, COT, T/P/N ve IOA hatalarından birden fazlası aynı anda varken ilk kuralın COT'u döner (`test_clock_sync_reject_order`, `test_reset_reject_order` örnekleri).
- Çok nesneli istek: bağlantı `INVALID_FRAME` ile kapanır (adım 1 uygulandıysa).
- `test/iec104/test_iec104_port.c`: Varsayılanın yeni işlevleri reddettiği denetlenir (`test_unimplemented_single_command_port_rejects_commands` örneği).
- `test/iec104/test_iec104_station.c`: Gerçek port gerçeklemesiyle tanımsız IOA, IOA 0 ve IOA çakışmasında komutun reddedildiği, geçerli IOA'da servisin (`relay_set()`) doğru kanal ve değerle çağrıldığı denetlenir (`test_relay_overlap_rejects_both_relays`, `test_unconfigured_relay_is_not_driven_by_ioa_zero` örnekleri).

### C.4 Kontrol listesi

- [ ] `is_command_header_valid()`, `handle_command()` Adım 1 ve Adım 3'te `case` var.
- [ ] Gövde boyu sabiti dosya başındaki grupta.
- [ ] ACT_TERM, SBO ve genel adres davranışı için onay alındı.
- [ ] Select kaydının tip veya değer ayrımı gerekip gerekmediği değerlendirildi.
- [ ] Tip `iec104_is_type_supported()` listesinde.
- [ ] Port bildirimi, zayıf varsayılan ve istasyon gerçeklemesi eklendi; `setUp` stub'ları güncel.
- [ ] Akış haritaları ve tasarım belgesi güncellendi.

### C.5 Sık hatalar

- Yalnız Adım 3'e `case` eklenir; Adım 1'de `is_type_supported` false kalır ve komut COT 44 alır.
- IOA reddi COT 47 yerine olumsuz ACT_CON ile verilir (veya tersi). Reset komutunda IOA hatası bilerek olumsuz ACT_CON'dur; diğer komutlarda COT 47'dir.
- Port işlevi uzun süren bir işi bekleyerek yapar; port sözleşmesi beklemeden dönmeyi şart koşar.
- Select'ten sonra izin kalkarsa execute'un da reddedildiği unutulur; destek sorusu her komutta yeniden sorulmalıdır.

## 7. Senaryo D: Yeni kalıcı kayıt türü (onaya bağlı teslim)

**Amaç:** Bağlantı koptuğunda kaybolmaması gereken bir olayı kalıcı olay günlüğüne yazmak ve SCADA onayına kadar yeniden göndermek.

### D.1 Kalıcı kayıt düzeni (onay gerekir)

Kayıt `Application/libiec104/iec104_event_log.h` içindeki `iec104_event_record_t` yapısıdır: `kind` (1 bayt), türe göre birleşim (`payload`) ve `crc` (4 bayt). Yapı paketlidir ve iki yerde `_Static_assert` ile 25 bayta sabitlenmiştir (`iec104_event_log.h` ve `iec104_event_log.c`). Birleşimin en büyük üyesi 20 bayttır (`iec104_alarm_ack_record_t` ile aynı); günlük kapasitesi bu boydan hesaplanır.

Yeni tür kalıcı düzen değişikliğidir. Yük 20 baytı aşmasa da eski yazılım yeni `kind` değerini geçersiz sayar. Kural 3.1 ve 3.2 uygulanmalıdır.

### D.2 Adımlar

1. **Kayıt türünü tanımlayın** (`iec104_event_log.h`). `iec104_event_kind_t` sonuna yeni değer (`IEC104_EVENT_<TUR> = 4`), paketli yük yapısı ve boy `_Static_assert`'i eklenir; yapı `payload` birleşimine üye olarak girer. Kayıt boyunun 25 bayt kaldığı mevcut assert'lerle doğrulanır.
2. **Günlük işlevlerini güncelleyin** (`iec104_event_log.c`).
   - `iec104_event_log_add_din()` örneğiyle `iec104_event_log_add_<tur>()` yazılır: girdi denetlenir, kayıt `add_durable_record()` ile eklenir.
   - `visit_one()` geçerlilik denetimi `IEC104_EVENT_DIN_CHANGE >= v->out->kind` biçimindedir. Yeni tür son değer olduğunda bu karşılaştırma yeni değere çevrilmelidir; aksi hâlde kayıt okunurken geçersiz sayılır ve hiç gönderilmez.
   - `visit_dump()` bilinmeyen türü arıza kaydı gibi yazdırır; yeni tür için ayrı dal eklenir.
3. **Kaydı üretin.** Ürün tarafında `Application/iec104_replay.c` içindeki `iec104_report_din_change()` örneği izlenir: kayıt günlüğe eklenir. Yeni kayıt türünde üretici kaydı ekledikten sonra yalnız `iec104_replay_notify()` çağırır; kaydı replay süreci gönderir. DIN değişimi bunun tek ayrığıdır ve bağlantı açıksa kaydı doğrudan da gönderir.
4. **Nesneleri kurun** (`iec104_station.c`). `build_din_objects()` örneğiyle `build_<tur>_objects()` yazılır ve `build_record_objects()` içindeki `switch`'e `case` eklenir. İşlev `record_action_t` döndürür:

   | Dönüş | Ne zaman | Sonuç |
   |---|---|---|
   | `RECORD_SEND` | Nesneler kuruldu | Gönderilir; son ASDU'nun onayı izlenir. |
   | `RECORD_SKIP` | Kayıt yapısal olarak geçersiz (aralık dışı fider, faz, kanal) | Uyarı loglanır, `on_done` hemen çağrılır, kayıt gönderilmiş sayılır. |
   | `RECORD_WAIT` | Şimdilik gönderilemez (IOA tanımsız veya çakışıyor) | `iec104_station_send_event_record()` `false` döner; replay yeniden dener. |

   `RECORD_SKIP` kaydı kalıcı olarak düşürür; yalnız düzelmesi mümkün olmayan kayıtta kullanılmalıdır. `RECORD_WAIT` replay sürecinde başarısız deneme sayılır; `REPLAY_MAX_CONSEC_FAIL` (150) art arda başarısızlıkta replay durur.
5. **Kodlanabilirliği koruyun.** `iec104_station_send_event_record()` kurulan her nesnenin kodlanabildiğini varsayar: IOA 24 bit, kalite yalnız IV, zaman `convert_timestamp()` çıktısı. Gönderim işlevi kodlanamayan nesneyi atlayıp işlenmiş saydığı için bu kural bozulursa kayıt eksik gönderilip onaylanmış sayılır. Yeni `build_*` işlevi aynı üç koşulu sağlamalıdır.
6. **Sınırı denetleyin.** Bir kayıt en fazla iki ASDU olarak gider:
   - `record_objects_t` en fazla `RECORD_OBJECT_COUNT` (2) `M_ME_TF_1` ölçümü ve 2 `M_SP_TB_1` noktası tutar.
   - İlk ASDU ölçümlerdir (yoksa noktalar); tamamı kabul edilmezse kayıt `false` ile reddedilir ve hatta hiçbir şey gitmemiş olur.
   - İkinci ASDU noktalardır; pencereye sığmazsa `tracked_record_t.rest_points` içinde saklanır ve `poll_tracked_record()` gönderir. Onay izlemesi (`iec104_track_ack()`) son ASDU gidince başlar.

   Daha fazla nesne, üçüncü bir ASDU veya başka bir tip (ör. `M_DP_TB_1`) gerekiyorsa `record_objects_t`, `tracked_record_t` ve `iec104_station_send_event_record()` birlikte değişir. Bu bir tasarım kararıdır (kural 3.1).
7. **Replay tarafını kontrol edin.** Replay süreci (`iec104_replay_process`) en yeni gönderilmemiş kaydı `iec104_event_log_read_newest_unsent()` ile okur ve `iec104_station_send_event_record()`'a verir. Onay gelince `record_done()` kaydı gönderildi işaretler. Yeni tür için replay değişmez; yalnız DIN değişiminden sonra güncel DIN durumunun gönderilmesi gibi türe özel bir sonraki adım gerekiyorsa `din_replayed` örneği izlenir.
8. **Belgeleri güncelleyin.** `iec104_station.c` akış haritası (kalıcı kayıt bölümü), tasarım belgesi 7.1 ("Kalıcı kayıtların teslimi" ve "Gönderilemeyen kayıt" satırları) ve `iec104_event_log.h` içindeki kapasite yorumu güncellenir (kural 3.9).

### D.3 Doğrulama (testler)

- `test/iec104/test_iec104_event_log.c`: Yeni türün eklenip yeniden başlatmadan sonra okunduğu, geçersiz girdinin günlüğe yazılmadığı ve yeni son türden büyük `kind` değerinin hâlâ atlandığı denetlenir (`test_din_record_requires_valid_channel_and_durable_reservation`, `test_inner_crc_and_unknown_kind_are_skipped_even_with_valid_outer_crc` örnekleri). `test_iec104_event_log_shell.c` döküm çıktısını denetler.
- `test/iec104/test_iec104_station.c`: Teslim (son çerçevenin onayından sonra `on_done`), pencere dolunca ikinci ASDU'nun beklemesi, `RECORD_SKIP` ile hemen tamamlanma, `RECORD_WAIT` ile `false` dönüşü, aktarım başlamadan ret ve soket resetinde kaydın bırakılması denetlenir (`test_fault_record_is_delivered_after_last_frame_ack`, `test_fault_record_second_frame_waits_for_window`, `test_invalid_fault_record_is_skipped`, `test_alarm_ack_record_waits_on_ioa_overlap`, `test_reset_abandons_pending_record` örnekleri).
- Uçtan uca: `test_iec104_replay_after_group_query.c` gerçek replay süreci, kalıcı günlük, istasyon modülü ve kütüphaneyle birlikte çalışır; yeni türün replay sırasında gönderilip işaretlendiği burada denetlenir. `test_iec104_durable_replay_scenario.c` gerçek replay ve günlükle, istasyonu mock ederek çalışır; bağlantı kopması ve taşıma hatasında sıra ve kalıcılık burada denetlenir.

### D.4 Kontrol listesi

- [ ] Kalıcı düzen değişikliği için onay alındı; kural 3.2 uygulandı.
- [ ] `iec104_event_kind_t`, birleşim, `_Static_assert`, `iec104_event_log_add_<tur>()` eklendi.
- [ ] `visit_one()` tür üst sınırı ve `visit_dump()` dalı güncellendi.
- [ ] `build_<tur>_objects()` SEND/SKIP/WAIT kararlarını doğru veriyor; kurulan nesneler kodlanabilir.
- [ ] Kayıt iki ASDU ve 2 + 2 nesne sınırında.
- [ ] Akış haritası ve tasarım belgesi güncellendi.

### D.5 Sık hatalar

- `visit_one()` tür sınırı güncellenmez; kayıt yazılır ama hiç gönderilmez.
- Geçici durum (`RECORD_WAIT` olması gereken) `RECORD_SKIP` ile döner; kayıt onaysız silinmiş olur.
- Kalite alanına IV dışında bit yazılır; nesne atlanır ama kayıt onaylanır.
- Üçüncü bir nesne `record_objects_t` dizisine sığdırılmaya çalışılır; dizi sınırı aşılır.

## 8. Cihazda doğrulanması gerekenler

Host testleri kodun mantığını doğrular; hattaki gerçek zamanlamayı, GSM taşımasını ve SCADA'nın tepkisini doğrulamaz. Aşağıdakiler cihazda ve gerçek SCADA ile denetlenmelidir. Cihaz kuralları `.agents/project/hardware-test-environment.md` ve `hardware-test` iş akışındadır.

- SCADA'nın yeni tipi veya noktayı tanıdığı ve doğru IOA'ya eşlediği.
- Paketlemenin (bir ailenin bütün hatları tek kümede) SCADA tarafında sorun çıkarmadığı (kural 3.6).
- Küçük `k` penceresinde sorgu, periyodik yayın ve replay'in birlikte ilerlediği.
- Yeni komutun fiziksel çıkışı sürdüğü; ACT_CON ve ACT_TERM zamanlamasının SCADA beklentisine uyduğu.
- Yeni kalıcı kaydın güç kesintisinden ve bağlantı kopmasından sonra replay ile gönderildiği.
- Release derlemesinin uyarısız bağlandığı ve Flash/RAM payının bütçe içinde kaldığı.

## 9. Değişiklik geçmişi

| Tarih | Sürüm | Değişiklik |
|---|---|---|
| 2026-12-12 | 0.1 | İlk sürüm: dört senaryo (veri noktası, izleme tipi, komut tipi, kalıcı kayıt türü). |
