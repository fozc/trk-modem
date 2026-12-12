# IEC 104 yazılım tasarımı

**Sürüm:** 0.57
**Tarih:** 2026-12-12

**Amaç:** IEC 104 kütüphanesindeki çağrı sırasını, tampon sahipliğini, oturum geçişlerini ve zamanlayıcıların başlangıç noktalarını açıklamak.

**Kullanım yeri:** Kütüphaneyi geliştirme, kod inceleme, port uyarlama ve test hazırlama çalışmaları.

**Kapsam:** TCP alımı, APCI ve ASDU başlığı çözümleme, tek komut, istasyon sorgusu, zaman etiketli ve etiketsiz tek nokta bilgisi, STARTDT, STOPDT, TESTFR, I/S sıra numaraları, `k`/`w` pencereleri ve `t1`/`t2`/`t3`. `iec104/` kaynakları Ceedling altında çalışır. Cihaz entegrasyonu için taşıma ve zaman portu ürüne bağlanır.

Zaman sırası diyagramlarında olaylar yukarıdan aşağıya okunur. Olaylar arasındaki boşluklar ölçekli süreyi göstermez. Eşikler `t1`, `t2` ve `t3` ile işaretlenmiştir.

## 1. Bileşenler ve çağrı sırası

APDU, TCP üzerinden taşınan tam IEC 104 çerçevesidir. APCI, APDU’nun başlık ve kontrol alanıdır. I çerçevesi ayrıca uygulama verisini (ASDU) taşır. S çerçevesi onay (ACK), U çerçevesi bağlantı kontrolü taşır.

```mermaid
flowchart LR
    TCP[TCP baytları] --> ENTRY[iec104_receive]
    ENTRY --> RX[assemble_apdu]
    RX -->|Tam APDU| PROC[process_apdu]
    PROC --> APCI[iec104_frame_parse_apci]
    PROC -->|I çerçevesi| ASDU[iec104_frame_parse_asdu_header]
    PROC --> SESSION[iec104_session_handle_apci]
    PROC -->|Kabul edilen I çerçevesi| CMD[handle_command]
    CMD -->|Tipe göre| HANDLER[handle_c_sc_na_1, handle_c_cs_na_1, handle_c_rp_na_1, handle_c_ic_na_1]
    HANDLER -->|Tek komut| EXEC[iec104_execute_c_sc_na_1]
    HANDLER -->|Ret veya komut yanıtı| REPLY[iec104_session_send_reply]
    ENTRY -->|M_EI gönderildiyse| GI[run_interrogation]
    GI -->|Sorgu verisi| APP[iec104_get_interrogation_data]
    GI --> SEND[iec104_session_send_asdu]
    DATA[iec104_send_m_sp_na_1 ve benzerleri] --> SEND
    POLL[iec104_poll] --> SPOLL[iec104_session_poll]
    POLL --> GI
    REPLY --> TX[iec104_send_frame]
    SEND --> TX
    SPOLL --> TX
```

| Blok | Sorumluluk | Sahip olduğu veri |
|---|---|---|
| [Çerçeve](iec104_frame.c) | APDU tel sabitlerini, üç baytlık IOA okumasını ve CP56Time2a çözme, doğrulama ve yazma işlevlerini tanımlar; takvim kuralı tek yerdedir. I, S ve U biçimlerini doğrular, sıra alanlarını veya komutu çözer. I çerçevesindeki ASDU başlığını çözer ve gövdeyi işaret eder. Verilen başlık alanlarını ve gövdeyi yanıt ASDU'su olarak kodlar (`iec104_frame_build_asdu`). | APCI ve başlık sonucu çağırana döner. Gövde RX tamponunda kalır. Kodlanan ASDU çağıranın tamponuna yazılır. |
| [Oturum](iec104_session.c) | Veri aktarım durumunu, sıra numaralarını, bekleyen yanıtları ve zaman aşımını yönetir. Gönderilemeyen komut yanıtını tek yanıt yuvasında tutar. | Oturum durumu, tek yanıt yuvası (en fazla 249 bayt) ve uygulamanın ayırdığı gönderim zamanı dizisi. |
| [Veri kodlayıcıları](iec104_asdu_builder.c) | İzleme yönündeki veri ASDU'larını nesne dizilerinden kodlar (3.6): `M_SP_NA_1` ve `M_SP_TB_1` için IOA, değer ve kalite, zamanlı tipte CP56Time2a; `M_ME_TF_1` için IOA, kısa kayan noktalı değer, QDS ve CP56Time2a. İşlev ve nesne tipi adları Type ID'yi taşır (`iec104_asdu_build_m_sp_na_1()`, `iec104_m_sp_na_1_t`). | Kodlanan ASDU çağıranın tamponuna yazılır. |
| [Kütüphane girişi](iec104.c) | Uygulamanın çağırdığı tek dosyadır (7.2) ve bir komutun bütün yolu bu dosyada yukarıdan aşağı okunur. TCP parçalarını birleştirip APDU sınırını bulur (`assemble_apdu`). Her APDU'yu APCI, ASDU başlığı, oturum ve komut adımlarından geçirir (`process_apdu`). Komutta ret sırasını (3.1) uygular (`handle_command`): ilk `switch` tipin gövde boyunu ve ret kurallarını verir, ortak zincir tek yerde kalır, ikinci `switch` denetimden geçen komutu Type ID adını taşıyan işleyiciye verir (`handle_c_sc_na_1` gibi). Yeni komut tipi iki `switch`'e birer `case` ekler. Tek komutta QU, SBO ve uygulama çağrısını yürütür (3.5), genel ve grup sorgusunu sürdürür (`run_interrogation`, 3.10). Başlatma sonunu (`M_EI_NA_1`) gönderir, veri gönderim kapısını tutar, reset onayını bekler ve izleme verisi dizilerini ASDU'lara böler. | Dosya kapsamlı tek bağlam: ayarlar, oturum, APDU tamponu ve alım durumu, iki yerlik select tablosu, sorgu durumu ve gönderim zamanı dizisi. |
| [Port](iec104_port.h) | TX'i, açılıştan beri geçen süreyi (`iec104_get_uptime_ms`), RTC tarih-saatini (`iec104_get_clock`), tek komutları ve saat ayarını (`iec104_set_clock`) platforma bağlar. Tek komut IOA'sının röle, dijital çıkış veya başka bir işlem olduğuna uygulama karar verir. Alınan TCP baytlarını uygulama `iec104_receive()` işlevine verir. | Platform tamponları ve saat kaynağı uygulamaya aittir. |

Uygulama alt modülleri doğrudan çağırmaz; alınan baytları `iec104_receive()` işlevine verir. Bu işlev girdideki bütün APDU'ları sırayla işler; eksik APDU sonraki TCP parçasından tamamlanır. Hatalı başlangıç veya uzunluk baytında oturum `INVALID_FRAME` ile kapanır ve kalan baytlar atılır. `M_SP_NA_1` ve `M_SP_TB_1` çözücüleri ve kodlayıcıları alım akışından bağımsız arayüzlerdir. [Alım testleri](../test/iec104/test_iec104_receive.c) · [Komut testleri](../test/iec104/test_iec104_command.c)

### 1.1 Eski koddan yeni karşılıklara

Kaldırılan eski kütüphanedeki (`Application/libiec104/iec104.c`, 2026-12-12 tarihinde silindi) işlevlerin yeni kütüphanedeki karşılıkları aşağıdadır; tablo geçiş kaydı olarak korunur. "Karşılığı yok" satırları istasyon modülüne veya sonraki adımlara kalan işlerdir.

| Eski | Yeni | Not |
|---|---|---|
| `iec104_station_receive`, `iec104_process_package` | `iec104_receive()`, `assemble_apdu()` ve `process_apdu()` (static) | Girdideki bütün APDU'lar aynı çağrıda işlenir. |
| `is_valid_frame_header` | `iec104_frame_parse_asdu_header()`, `is_command_header_valid()` (static) | Yapısal hata oturum kabulünden önce bağlantıyı kapatır. |
| `iec104_is_i_format`, `iec104_is_s_format`, `iec104_is_u_format` | `iec104_frame_parse_apci()` sonucundaki `format` | |
| `iec104_process_s_frame`, `on_ack_received`, `iec104_process_u_frame` | `iec104_session_handle_apci()` | Sıra, onay ve U komutları oturumda. |
| `iec104_process_i_frame` içindeki tip listeleri ve `switch` | `handle_command()` (static) | `supported_command_types`, `get_type_id_length` ve IOA=0 listesi tek işlevde. |
| `is_command_asdu` ve tek nesne, `C_TS_TA_1` boy ve SQ denetimleri | `is_command_header_valid()` (static) | Oturum kabulünden önce `process_apdu()` Adım 1'de çalışır; hata bağlantıyı kapatır, sıra ilerlemez. |
| `handle_relay_command` | `handle_c_sc_na_1()` (static) | Röle kararı `iec104_execute_c_sc_na_1()` portunda. |
| `iec104_c_cs_na_1_command_handler` | `handle_c_cs_na_1()` (static) | Saat `iec104_set_clock()` portunda. |
| `iec104_c_rp_na_1_command_handler` | `handle_c_rp_na_1()` (static) | Onay TX'e kabul edilince `RESET_CONFIRMED` bildirilir; reboot uygulamada (3.9). |
| `iec104_interrogation_handler`, `poll_interrogation` | `handle_c_ic_na_1()`, `run_interrogation()` (static) | Veri kümesi `iec104_get_interrogation_data()` portundan (3.10). |
| `iec104_send_negative_ack` | `send_reply()` (static) | COT ve P/N parametredir. |
| `send_command_reply`, `poll_command_reply` | `iec104_session_send_reply()` ve yanıt yuvası | 5.1 |
| `make_asdu_header` | `iec104_frame_build_asdu()` | OA ve CA çağıran tarafından verilir; global okunmaz. |
| `make_iframe_control` | `send_i_frame()` (static, oturum) | |
| `iec104_ioa_3byte_to_uint32` | `iec104_frame_read_ioa()`, `iec104_frame_write_ioa()` | |
| `cp56time2a_*` | `iec104_frame_parse_cp56time2a()`, `iec104_frame_is_cp56time2a_valid()`, `iec104_frame_write_cp56time2a()` | |
| `make_siq` | `iec104_asdu_build_m_sp_na_1()` içinde | |
| `close_protocol_session`, `iec104_station_get_close_reason` | `iec104_session_close()`, `session.close_reason` | |
| `iec104_station_tick` (1 s), `iec104_station_poll` zamanlayıcıları | `iec104_session_poll()` | Süreler milisaniye; t1 turda bir kez (6). |
| `iec104_send_test_frame` | `send_testfr_act_if_idle()` (static, oturum) | |
| `iec104_set_sbo_state`, `iec104_get_sbo_state` | `iec104_set_sbo()` | Ayar yalnız yazılır; okuma işlevi yoktur. |
| `iec104_set_common_address` | `iec104_protocol_config_t.common_address` | Bağlantılar arasında `iec104_init()` ile verilir. |
| `iec104_station_is_link_active` | `iec104_is_link_active()` | İstasyon modülü eski adı korumalıdır; dışarıda çağıranlar vardır. |
| `notify_event` | Karşılığı yok | Kütüphane sonucu döndürür. `LINK_ACTIVATED`, soket kapatma ve reset olaylarını istasyon modülü oturum durumundan türetir (7.1). |
| `M_ME_TF_1` gönderimi, `iec104_send_end_of_initialization` | `iec104_asdu_build_m_me_tf_1()` (3.6); M_EI istasyon modülünde (7.1) | Ölçüm kodlayıcısı kütüphanede, başlatma sonu ürün kuralı olarak istasyon modülünde. |
| `make_diq`, arıza kaydı gönderimleri, periyodik yayın | Karşılığı yok | Kodlayıcılar ve istasyon modülü sonraki adımlarda. |
| `iec104_station_send_event_record` (onaya bağlı teslim) | Karşılığı yok | Oturumda yalnız `oldest_unacked_sequence` var; teslim bildirimi ayrıca tasarlanacak. |

## 2. TCP alım bloğu

| RX durumu | İşlem |
|---|---|
| `FRAMESTART` | Başlangıç baytı `0x68` doğrulanır. |
| `FRAMELENGTH` | Uzunluk alanı okunur. Dört kontrol baytını ve varsa ASDU’yu sayan alan 4–253 aralığındadır. Başlangıç ve uzunluk baytlarıyla toplam APDU boyu 6–255 bayttır. |
| `FRAMEBODY` | Tampondaki APDU’yu tamamlayacak kadar bayt alınır. Eksik kısım sonraki TCP parçasından tamamlanır. |

```mermaid
sequenceDiagram
    participant T as TCP
    participant C as Uygulama
    participant R as iec104_receive
    participant P as process_apdu
    T->>C: İlk parça, 68 04 07
    C->>R: Parçayı ver
    Note over R: assemble_apdu: FRAMEBODY, 3/6 bayt
    R-->>C: Dönüş, APDU eksik
    T->>C: İkinci parça, 00 00 00 ve sonraki APDU
    C->>R: Parçayı ver
    R->>P: Tam APDU, 6 bayt (STARTDT_ACT)
    P-->>R: Oturum adımları tamam
    Note over R: Kalan baytlarla sonraki APDU aynı çağrıda işlenir
    R-->>C: Dönüş
```

Uygulama tüketilen bayt sayısını izlemez; `iec104_receive()` girdinin tamamını işler. Geçersiz başlangıç veya uzunlukta oturum `INVALID_FRAME` ile kapanır, kalan baytlar atılır ve `CLOSED` olayı bir kez bildirilir. Oturum kapalıyken verilen baytlar APDU tamponuna yazılmaz. Alım durumu (`FRAMESTART`, `FRAMELENGTH`, `FRAMEBODY`) dosyaya özeldir. [Giriş sözleşmesi](iec104.h) · [Parçalı ve birleşik alım testleri](../test/iec104/test_iec104_receive.c)

## 3. APCI çözümleme bloğu

APCI çözümleme, tam APDU elde edildiğinde tek çağrıda yapılır. I ve S biçimlerindeki çok baytlı sıra alanları little-endian (düşük bayt önce) okunur. Bit 0 en düşük anlamlı bittir.

```mermaid
flowchart TD
    IN[Tam APDU] --> SIZE{Toplam boy ve uzunluk alanı geçerli mi?}
    SIZE -->|Hayır| BADLEN[INVALID_LENGTH]
    SIZE -->|Evet| FORMAT{Kontrol biçimi}
    FORMAT -->|I| I["ASDU başlığına yer var mı ve N(R) ayrılmış biti sıfır mı?"]
    FORMAT -->|S| S[Altı bayt ve geçerli S kontrol alanı mı?]
    FORMAT -->|U| U[Altı bayt ve tanımlı U kodu mu?]
    I -->|Geçerli| OKI[I ve iki sıra numarası]
    S -->|Geçerli| OKS[S ve alım sıra numarası]
    U -->|Geçerli| OKU[U ve komut]
    I -->|Hata| ERR[Uzunluk veya kontrol alanı hatası]
    S -->|Hata| ERR
    U -->|Hata| ERR
```

Çağıran, çözülmüş alanları yalnız `IEC104_APCI_OK` sonucunda kullanır. `iec104_frame_parse_apci()` ile `iec104_session_handle_apci()` ayrı çağrılardır. Bu sınır sayesinde çerçevenin biçimi, oturum ve TX durumundan bağımsız olarak sınanabilir. [Çerçeve sözleşmesi](iec104_frame.h) · [Referans çerçeve testleri](../test/iec104/test_iec104_frame.c)

### 3.1 ASDU başlığı ve oturum kabulü

I çerçevesinde ASDU, APDU’nun 6. ofsetinde başlar. Başlık çözümleyicisi 6–249 bayt aralığındaki girdinin ilk altı baytını okur. VSQ alanında nesne sayısı sıfırsa başlığı reddeder.

| Başlık alanı | Çözümlenen alanlar |
|---|---|
| Type ID | `type_id` |
| VSQ | `object_count` ve dizilim bayrağı `is_sequence` (`SQ`) |
| COT | `cause`, `is_test` ve `is_negative` |
| OA ve CA | `originator_address` ve little-endian ortak adres `common_address` |

```mermaid
sequenceDiagram
    participant C as process_apdu
    participant A as APCI
    participant H as ASDU başlığı
    participant O as Oturum
    participant K as handle_command
    Note over C: Adım 1: çözümleme ve yapısal denetim
    C->>A: iec104_frame_parse_apci
    A-->>C: Çerçeve biçimi veya hata
    alt I çerçevesi
        C->>H: iec104_frame_parse_asdu_header, APDU ofset 6
        H-->>C: Başlık alanları ve gövde görünümü veya hata
        Note over C: is_command_header_valid
        alt Başlık geçersiz
            C->>O: iec104_session_close, INVALID_FRAME
            Note over O: Sayaçlar ilerlemez
        end
    end
    Note over C: Adım 2: oturum
    C->>O: iec104_session_handle_apci
    O-->>C: ACCEPTED veya REJECTED
    C->>O: Oturum açıksa send_pending (t1 kararı yok)
    Note over C: Adım 3: süresi dolan select kayıtları silinir, STOPDT_ACT hepsini siler
    Note over C: Adım 4: kabul edilen I çerçevesi değilse dönüş
    Note over C: Adım 5: yanıt yuvası doluysa REPLY_OVERLOAD ile kapanış
    Note over C: Adım 6: reset onayı denetimi, sonra komut
    C->>K: ASDU başlığı
```

`IEC104_ASDU_HEADER_OK` sonucunda başlık alanları değer olarak döner. `payload` ve `payload_len` ASDU’nun kalan bölümünü gösterir. Bu adres APDU tamponunu gösterir ve yalnız o APDU işlenirken geçerlidir. Uygulama kapanış bilgisini `iec104_is_link_active()` ve `iec104_get_close_reason()` ile okur. [Giriş sözleşmesi](iec104.h)

| Girdi | Karar |
|---|---|
| Komut tipinde nesne sayısı `!= 1` | `INVALID_FRAME` ile sıra denetiminden önce kapanış. Bu kontrol `C_SC_NA_1`, `C_DC_NA_1`, `C_IC_NA_1`, `C_CS_NA_1`, `C_RP_NA_1` ve `C_TS_TA_1` için geçerlidir. |
| `C_TS_TA_1`, `SQ != 0` veya APDU uzunluk alanı `!= 22` | `INVALID_FRAME` ile sıra denetiminden önce kapanış. Uzunluk alanındaki 22 bayt, 4 kontrol, 6 ASDU başlığı ve 12 gövde baytından oluşur. |
| Yapısal başlığı geçerli, fakat Type ID desteklenmiyor | APCI kabul ederse oturum açık kalır ve alım sırası ilerler. `COT=44` yanıtını `handle_command()` verir. |
| Yapısal başlığı geçerli, fakat komutun tipe özgü gövde boyu hatalı | APCI kabul ederse oturum açık kalır ve alım sırası ilerler. Eski ürünün olumsuz `COT=44` yanıtını `handle_command()` verir. `C_TS_TA_1` için yukarıdaki erken kapanış kuralı uygulanır. |

Komut başlığı denetimi `IEC104_ASDU_TYPE_*` sabitlerini kullanır. Tip işleme `switch`’i aynı sabitleri kullanmalıdır. [Komut başlığı denetimi](iec104.c) · [Üründeki erken başlık ve gövde kontrolleri](../Application/libiec104/iec104.c)

`C_SC_NA_1` için üç bayt IOA ve bir bayt SCO okunur. Tek nesne için `SQ=0` ve `SQ=1` aynı gövde düzeniyle çözülür. Komut değeri, QU, S/E ve SCO’nun ayrılmış biti `handle_c_sc_na_1()` içinde gövdeden okunur; `C_IC_NA_1` için IOA ve QOI ortak zincirde ve `handle_c_ic_na_1()` içinde okunur. Ayrı çözücü işlevi yoktur. [Komut işleyicileri](iec104.c)

Komutu kullanan katman, aşağıdaki kontrolleri ürünün komut davranışına göre ve bu sırayla yapmalıdır. Bu sıra [kütüphane girişinde](iec104.c) tek işlevde (`handle_command`) uygulanır. Sıra yalnız erken çerçeve ve komut başlığı denetimlerini geçmiş, oturumun kabul ettiği I çerçevelerinde başlar. Erken denetimde bağlantıyı kapatan çerçeve bu listeye girmez (3.1). `handle_command()` bu kararlar için ASDU başlığını ve tipin kurallarını (gövde boyu, genel adres izni, IOA=0 koşulu) birlikte kullanır. Gövde durumu CA’dan sonra okunur; böylece CA’sı yanlış ve gövdesi kısa bir istek `COT=46` alır. [Üründeki adres ve komut denetimleri](../Application/libiec104/iec104.c)

| Sıra | Çağıranın denetimi | Ürün yanıtı |
|---|---|---|
| 1 | Type ID desteklenmiyor | `COT=44`, `P/N=1` |
| 2 | CA geçersiz. `65535`, `C_IC_NA_1`, `C_CS_NA_1` ve `C_RP_NA_1` için genel adres sayılır ve yanıtın CA alanına istasyon adresi yazılır. `C_SC_NA_1` için reddedilir. | `COT=46`, `P/N=1` |
| 3 | Tipe özgü gövde boyu hatalı | `COT=44`, `P/N=1` |
| 4 | `COT != ACT` | `COT=45`, `P/N=1` |
| 5 | T veya P/N biti set | Olumsuz `ACT_CON` (`COT=7`, `P/N=1`) |
| 6 | Tipe özgü IOA geçersiz (sorgu, saat ve test komutunda `IOA != 0`, rölede tanımsız IOA) | `COT=47`, `P/N=1` |

Bu sıradan geçen `C_SC_NA_1` için SCO ayrılmış biti set ise veya QU desteklenmiyorsa olumsuz `ACT_CON` (`COT=7`, `P/N=1`) döner.

Yanıt, istek başlığının kopyasından kodlanır. Çağıran `cause`, `is_negative` ve gerekiyorsa `common_address` alanlarını değiştirip `iec104_frame_build_asdu()` işlevine verir. Gövde istekteki gibi kopyalanır; `COT=44` yanıtında hatalı gövde de geri gönderilir. Kodlayıcı alan sınırlarını (COT en fazla 63, nesne sayısı 1–127, ASDU en fazla 249 bayt) ve hedef tampon boyunu denetler. Sığmayan yanıtta `false` döner ve tampona yazmaz. Hedef tampon, gövdenin bulunduğu RX tamponuyla çakışmamalıdır. [Kodlayıcı sözleşmesi](iec104_frame.h) · [Kodlayıcı testleri](../test/iec104/test_iec104_frame.c)

### 3.2 Oturum kabulünden istasyon sorgusu nesnesine

`C_IC_NA_1` (Type ID 100) tek nesne taşır. RTU çözücüsü `SQ=0` ve `SQ=1` için aynı gövde düzenini kullanır. ASDU başlığından sonraki dört bayt, sırasıyla üç baytlık bilgi nesnesi adresi (Information Object Address, IOA) ve bir baytlık sorgu niteleyicisidir (Qualifier of Interrogation, QOI). IOA düşük bayt önce okunur ve sıfır olmalıdır. Örneğin `00 00 00 14` gövdesi genel istasyon sorgusunu gösterir (`IOA=0`, `QOI=20`). [C_IC_NA_1 tel biçimi](https://infosys.beckhoff.com/content/1033/tf6500_tc3_iec60870_5_10x/984526987.html)

| Girdi | Karar |
|---|---|
| Gövde boyu `!= 4` | Olumsuz `COT=44`. |
| `IOA != 0` (en yüksek bayt dahil) | Olumsuz `COT=47`. |
| Geçerli gövde | QOI teldeki değeriyle `handle_c_ic_na_1()` işlevine gelir; QOI denetimi ve sorgunun yürütülmesi 3.10'dadır. |

Bu denetimler oturum I çerçevesini kabul ettikten sonra yapılır; ret, daha önce kabul edilen sıra ve ACK geçerliliğini değiştirmez. Kabul `IEC104_LOG` ile QOI ve OA'yı, ret `CSLOG_WARN` ile nedenini gösterir. [Komut işleyicileri](iec104.c) · [Alım testleri](../test/iec104/test_iec104_receive.c)

### 3.3 Çok nesneli tek nokta bilgisi

Kontrollü istasyon `M_SP_NA_1` almaz; bu tip yalnız gönderilir. Çözücü 0.37 sürümünde kaldırıldı. Tel biçimi ve kodlama kuralları 3.6'dadır.

### 3.4 Zaman etiketli tek nokta bilgisi

Kontrollü istasyon `M_SP_TB_1` almaz; bu tip yalnız gönderilir. Çözücü 0.37 sürümünde kaldırıldı. Her SIQ baytını o noktaya ait yedi baytlık CP56Time2a etiketi izler; kodlama kuralları 3.6'dadır.

### 3.5 Tek komut ve SBO

Standart `C_SC_NA_1` için bir IOA'ya iki durumlu bir değer gönderildiğini tanımlar. IOA'nın röle, dijital çıkış veya bir işlem (örneğin modem reset) olduğu projenin nokta listesine bağlıdır. Bu yüzden kütüphane IOA listesini tutmaz. Ret sırası, QU, SBO ve yanıtlar kütüphanede kalır; IOA'nın tanımlı olup olmadığı ve komutun ne yapacağı iki port işlevinden sorulur. [Port sözleşmesi](iec104_port.h)

Ret sırasından (3.1) geçen `C_SC_NA_1` komutu `handle_c_sc_na_1()` içinde aşağıdaki sırayla işlenir. Yanıtlar istek başlığının kopyasından `iec104_frame_build_asdu()` ile kodlanır ve `iec104_session_send_reply()` ile gönderilir. [Komut işleyicileri](iec104.c) · [Komut testleri](../test/iec104/test_iec104_command.c)

```mermaid
flowchart TD
    IN[İşlenen APDU] --> STOP{Kabul edilen STOPDT_ACT mı?}
    STOP -->|Evet| CLEAR[SBO seçimlerini hemen temizle]
    STOP -->|Hayır| KIND{asdu_type NONE mı?}
    KIND -->|Evet| IGNORE[IGNORED, tek komut portu çağrılmaz]
    KIND -->|Hayır| ORDER[Ret sırası: 44, 46, 44, 45, T/PN, 47]
    ORDER -->|Ret| NEG[Olumsuz yanıt]
    ORDER -->|C_IC_NA_1| REQ[Sorgu: 3.10]
    ORDER -->|C_SC_NA_1| SUP{iec104_is_c_sc_na_1_supported}
    SUP -->|Hayır| NIOA[COT=47, P/N=1]
    SUP -->|Evet| QU{QU 0 veya 3 ve ayrılmış bit 0 mı?}
    QU -->|Hayır| NCON[Olumsuz ACT_CON]
    QU -->|Evet| SE{Select mi?}
    SE -->|Evet, SBO kapalı| NCON
    SE -->|Evet, SBO açık| SEL{Seçim tablosunda yer var mı?}
    SEL -->|Evet| SELOK[Seçimi kaydet, ACT_CON]
    SEL -->|Hayır| NCON
    SE -->|Hayır, SBO açık| MATCH{Aynı IOA, değer, OA ve süre eşleşiyor mu?}
    MATCH -->|Hayır| NCON
    MATCH -->|Evet| CONSUME[Seçimi tüket]
    SE -->|Hayır, SBO kapalı| EXEC[iec104_execute_c_sc_na_1]
    CONSUME --> EXEC
    EXEC -->|true| DONE[ACT_CON ve ACT_TERM]
    EXEC -->|false| NCON
```

**Kurallar:**

| Durum | Davranış |
|---|---|
| IOA izni | `iec104_is_c_sc_na_1_supported(ioa)` her komutta, select ve execute için, ret sırasının IOA adımında sorulur. `false` ise `COT=47` döner ve komut uygulanmaz. Select'ten sonra izin kalkarsa execute de `COT=47` alır. |
| SBO açık, select | Seçim IOA, değer, OA ve zamanla kaydedilir. Olumlu `ACT_CON` gider, komut uygulanmaz. Aynı IOA'nın etkin seçimi güncellenir; yoksa boş veya süresi dolmuş yer kullanılır. İki etkin seçim varken başka IOA'ya gelen select olumsuz `ACT_CON` alır ve mevcut seçimler korunur. |
| SBO açık, execute | Aynı IOA için değer ve OA eşleşmeli, select üzerinden `select_timeout_ms` geçmemiş olmalıdır. Eşleşen seçim uygulama çağrısından önce tüketilir. Değeri veya OA'sı uyuşmayan execute olumsuz `ACT_CON` alır ve süresi dolmamış seçimi korur. |
| SBO kapalı, execute | Ret sırasından ve QU denetiminden geçen execute doğrudan `iec104_execute_c_sc_na_1()` işlevine verilir. Süre kullanılmaz. |
| SBO kapalı, select | Uygulama çağrılmadan olumsuz `ACT_CON` döner. |
| Uygulama sonucu | `iec104_execute_c_sc_na_1()` `true` ise `ACT_CON` ve ardından `ACT_TERM` gider. `true`, uygulamanın komutu kabul ettiğini gösterir; fiziksel işlemin tamamlandığını doğrulamaz. `false` ise yalnız olumsuz `ACT_CON` gider; seçim tüketilmiş kalır ve yeni execute için yeniden select gerekir. |
| Seçimin temizlenmesi | Kabul edilen `STOPDT_ACT` seçimleri `STOPDT_CON` beklenmeden temizler. Yeni TCP bağlantısında `iec104_open()` select tablosunu siler. Komut taşımayan APDU'lar dahil her APDU'da süresi dolan seçimler silinir; böylece 32 bit milisaniye sayacı tur attığında (yaklaşık 49,7 gün) eski seçim yeniden geçerli olmaz. Bağlantıda hiç APDU gelmezse (`t3=0` ve karşı taraf sessiz) silme bir sonraki alıma kalır. |
| Çalışma anında SBO ayarı | `iec104_set_sbo()` SBO'yu açar veya kapatır ve select süresini değiştirir. Ayar değişirse bekleyen seçimler silinir; aynı değerlerle çağrı seçimleri korur. SBO açıkken süre 0 verilirse `false` döner, önceki ayar ve seçimler korunur. Üründe ayar `iec104_station_set_sbo()` ile verilir: web ayarı değişince `iec104_process_config_changed()` bu işlevi hemen çağırır ve SBO açık oturumda da geçerli olur; diğer ayarlar soket kapanınca uygulanır. SBO kapatıldıktan sonra gelen execute, önce select alınmış olsa bile doğrudan uygulanır; SBO açıldıktan sonra select'siz execute reddedilir. İstasyon adresi yalnız `iec104_init()` ile verilir. Reset IOA'sı kütüphane ayarı değildir; `iec104_is_c_rp_na_1_supported()` portu karar verir. |
| Yanıt gönderilemezse | Oturum yanıtı kabul etmezse hata `IEC104_LOG_ERR` ile yazılır. Komut bu noktada uygulamaya verilmiş olabilir; uygulama aynı execute'u yeniden denememelidir. |

SBO ayarı web arayüzündeki **SBO etkin** kutusundan gelir. NVRAM varsayılanı (`IEC104_DEFAULT_SBO_STATE = 0`) değiştirilmemiştir; bu ayarla seçimsiz gelen geçerli execute doğrudan uygulanır. Ürünün fabrikadan SBO açık çıkması ayrı bir ürün kararıdır. [Web arayüzü kılavuzu](../doc/WEB_ARAYUZU_KULLANIM_KILAVUZU.md) · [Eski röle işleyicisi](../Application/libiec104/iec104.c)

Bu adımda mevcut reset yolu (`C_RP_NA_1`, olumlu yanıt TX'e kabul edildikten sonra yeniden başlatma) değiştirilmez. Tek komut portu ileride reset gibi bir işleme bağlanırsa bu sıralama ayrıca ele alınmalıdır. [Eski reset akışı](../Application/libiec104/iec104.c)

`C_IC_NA_1` sorgusunu `run_interrogation()` yürütür; kurallar 3.10'dadır.

### 3.6 İzleme bilgisinin kodlanması

RTU izleme yönünde `M_SP_NA_1` ve `M_SP_TB_1` gönderir. Kodlayıcılar `iec104_asdu_build_m_sp_na_1()` ve `iec104_asdu_build_m_sp_tb_1()`, nesne tipleri `iec104_m_sp_na_1_t` ve `iec104_m_sp_tb_1_t` adını taşır. [Kodlayıcı sözleşmesi](iec104_asdu_builder.h) · [Kodlayıcı testleri](../test/iec104/test_iec104_asdu_builder.c)

Ölçümler `M_ME_TF_1` (zaman etiketli kısa kayan noktalı ölçüm) ile gönderilir. `iec104_asdu_build_m_me_tf_1()` her nesne için IOA, IEEE 754 değeri little-endian, QDS ve CP56Time2a yazar. QDS'nin OV, BL, SB, NT ve IV bitleri korunur, ayrılmış bitler (0x0E) reddedilir. Zaman kuralları `M_SP_TB_1` ile aynıdır. Tek ASDU `SQ=0` ile 16, `SQ=1` ile 20 ölçüm taşır; ürün eski motor gibi `SQ=0` kullanır. Değer aralığı denetlenmez. RTU ölçüm almadığı için çözücü yoktur. İstasyon sorgusu yanıtında zaman etiketsiz `M_ME_NC_1` kullanılır: `iec104_asdu_build_m_me_nc_1()` her ölçüm için IOA, değer ve QDS yazar, yalnız `SQ=0` ile kodlar ve tek ASDU'da en fazla 30 ölçüm taşır. [Kodlayıcı sözleşmesi](iec104_asdu_builder.h) · [Kodlayıcı testleri](../test/iec104/test_iec104_asdu_builder.c)

```mermaid
flowchart LR
    APP[Uygulama noktaları] --> CHECK{Bütün noktalar geçerli mi?}
    CHECK -->|Hayır| ZERO[0 döner, tampona yazılmaz]
    CHECK -->|Evet| HEAD[iec104_frame_build_asdu ile başlık]
    HEAD --> BODY[IOA, SIQ ve varsa CP56Time2a]
    BODY --> SEND[iec104_session_send_asdu]
```

**Kurallar:**

| Konu | Kural |
|---|---|
| Başlık | COT, T, SQ, OA ve CA çağıranın verdiği başlıktan alınır. Type ID işlevden, nesne sayısı `point_count` değerinden yazılır. COT seçimi (`3` kendiliğinden, `20` istasyon sorgusu) uygulamaya aittir. |
| SQ | `SQ=0` ile her noktadan önce IOA yazılır. `SQ=1` ile IOA'lar ardışık olmalıdır ve yalnız ilk IOA yazılır. Zamanlı tipte SQ yalnız IOA'yı etkiler; her noktanın yedi baytlık zamanı ayrı yazılır. |
| Kalite | `quality` yalnız SIQ üst dört bitini (BL, SB, NT, IV) taşır. Alt bitlerden biri doluysa kodlama reddedilir. |
| Zaman | `VALID` ise takvim alanları doğrulanır ve SU korunur. `SOURCE_INVALID` ise giriş alanları kullanılmaz ve etiket `00 00 80 00 00 00 00` yazılır (eski ürünle aynı). `INVALID_FIELDS` reddedilir. |
| Sınırlar | Tek ASDU en fazla `M_SP_NA_1` için SQ=0 ile 60, SQ=1 ile 127; `M_SP_TB_1` için SQ=0 ile 22, SQ=1 ile 30 nokta taşır. Fazlasını uygulama birden çok ASDU'ya böler. |
| Hata | Bütün noktalar yazmadan önce doğrulanır. Hatada `0` döner ve hedef tampon değişmez. Başarıda yazılan bayt sayısı döner. |
| Gönderim | Uygulama ASDU'yu `iec104_session_send_asdu()` ile verir. `false` dönerse (aktarım başlamamış, pencere dolu veya komut yanıtı bekliyor) olayı kendi kuyruğunda tutar. Sorgu sürerken kendiliğinden olay gönderilmemesi kararı genel sorgu adımına aittir. |

### 3.7 Test komutu (C_TS_TA_1)

Gövde IOA[3], TSC[2] ve CP56Time2a[7] olmak üzere 12 bayttır; APDU uzunluk alanı 22, başlangıç ve uzunluk baytlarıyla toplam çerçeve 24 bayttır. `SQ=1` veya farklı gövde boyu oturumdan önce `CLOSED / INVALID_FRAME` ile bağlantıyı kapatır. [Komut işleyicileri](iec104.c) · [Komut testleri](../test/iec104/test_iec104_command.c)

| Konu | Kural |
|---|---|
| Ret | Ortak sıra uygulanır: genel adres (65535) `COT=46`, `COT != ACT` `45`, T veya P/N biti olumsuz `ACT_CON`, `IOA != 0` `47`. |
| Yanıt | İsteğin kopyası `COT=7` ile gönderilir; IOA, TSC ve yedi zaman baytı aynen döner. Zaman alanları doğrulanmaz, saat ayarlanmaz, `ACT_TERM` gönderilmez. |
| Uygulama | Uygulama komut portu çağrılmaz; yanıt TX portundan gider. Gönderilemeyen yanıt tek yanıt yuvasında bekler (5.1). |

### 3.8 Saat senkronu (C_CS_NA_1)

Gövde IOA[3] ve CP56Time2a[7] olmak üzere 10 bayttır. [Komut işleyicileri](iec104.c) · [Port sözleşmesi](iec104_port.h) · [Komut testleri](../test/iec104/test_iec104_command.c)

| Konu | Kural |
|---|---|
| Ret | Ortak sıra uygulanır. Genel adres (65535) kabul edilir ve yanıtta istasyon adresi kullanılır. `COT != ACT` (SPONT dahil) `45`, kısa veya uzun gövde `44`, `IOA != 0` `47` alır; bu durumlarda saat ayarlanmaz. |
| Zaman | Zaman ret durumu değildir. IV=1 veya hatalı takvim alanında saat portu çağrılmaz ve olumsuz `ACT_CON` gider. |
| Uygulama | Geçerli zaman `iec104_set_clock()` ile verilir. `true` olumlu, `false` olumsuz `ACT_CON` üretir. Ürün kuralları (örneğin 2026 alt sınırı) ve son eşitleme kaydı uygulamaya aittir. |
| Yanıt | Olumlu ve olumsuz `ACT_CON` istekteki gövdeyi aynen taşır; yalnız COT, P/N ve gerekirse CA değişir. `ACT_TERM` yoktur. Uygulamanın yanıttaki zamanı değiştirmesi ertelenmiştir (lib60870 tablosu). |

### 3.9 Reset komutu (C_RP_NA_1)

Gövde IOA[3] ve QRP[1] olmak üzere 4 bayttır. [Komut işleyicileri](iec104.c) · [Komut testleri](../test/iec104/test_iec104_command.c)

| Konu | Kural |
|---|---|
| Ret | Ortak sıra uygulanır. Genel adres (65535) kabul edilir ve yanıtta istasyon adresi kullanılır. `COT != ACT` `45`, 4 bayttan farklı gövde `44`, T veya P/N biti olumsuz `ACT_CON` alır. |
| IOA | Kabulü uygulama verir: `iec104_is_c_rp_na_1_supported(ioa)`. İstasyon modülü IOA 0 ve `ioa_modem_reset` için `true` döner. Kabul edilmeyen IOA `47` değil olumsuz `ACT_CON` alır (eski ürün). Port reseti uygulamaz; fiziksel reset olumlu `ACT_CON` gittikten sonra `RESET_CONFIRMED` olayında yapılır. |
| QRP | Yalnız `1` (genel reset) kabul edilir. `2` (olay tamponu) arşive dokunmadan, diğer değerler tanımsız olarak olumsuz `ACT_CON` alır. |
| Yanıt | Gövde istekteki gibi döner, `ACT_TERM` yoktur. Olumlu `ACT_CON` oturuma kabul edilirse reset isteği saklanır; `send_reply` reddederse reset istenmez. |
| Uygulama | Reset, olumlu `ACT_CON` TX'e kabul edilince `RESET_CONFIRMED` olayıyla bildirilir. Kütüphane isteği saklar ve yanıt yuvası boşaldığında bir kez bildirir (`notify_reset_when_confirmed`); denetim her `poll` turunda, her APDU'dan sonra ve yeni komut işlenmeden önce yapılır. Onay TX'e kabul edilmeden oturum kapanırsa istek silinir. Yanıt yuvasını yalnız kütüphane doldurduğu için oturuma reset bayrağı gerekmez. Fiziksel reset uygulamaya aittir. |

### 3.10 Genel ve grup sorgusu (C_IC_NA_1)

Sorgunun sırasını kütüphane yönetir, veriyi uygulama sağlar. Eski üründeki `poll_interrogation()` aşamaları korunur. [Sorgu yürütme](iec104.c) · [Port sözleşmesi](iec104_port.h) · [Komut testleri](../test/iec104/test_iec104_command.c)

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> CONFIRM: QOI destekleniyor ve sorgu yok
    CONFIRM --> DATA: ACT_CON TX'e kabul edildi
    DATA --> DATA: Veri ASDU'su kabul edildi, index + 1
    DATA --> TERMINATE: Port END (olumlu) veya ERROR (olumsuz)
    TERMINATE --> IDLE: ACT_TERM TX'e kabul edildi
    CONFIRM --> IDLE: Oturum CLOSED veya iec104_open()
    DATA --> IDLE: Oturum CLOSED veya iec104_open()
    TERMINATE --> IDLE: Oturum CLOSED veya iec104_open()
```

| Konu | Kural |
|---|---|
| QOI | `IEC104_FRAME_QOI_STATION` (20) ile `IEC104_FRAME_QOI_GROUP_16` (36) arasında olmalıdır; bu aralık dışı uygulamaya sorulmadan olumsuz `ACT_CON` alır. Aralık içindeki QOI'yi `iec104_is_interrogation_supported()` kabul etmezse olumsuz `ACT_CON` gider. Kütüphane ön tanımlı grup listesi tutmaz. |
| İkinci sorgu | Sorgu IDLE değilken gelen sorgu olumsuz `ACT_CON` alır (yanıt yuvasından). Süren sorgunun QOI ve OA değerleri değişmez. |
| Kabul | `handle_c_ic_na_1()` yalnız sorgu durumunu kurar, çerçeve göndermez. Olumlu `ACT_CON` yanıt yuvasına girmez; `CONFIRM` aşamasından `run_interrogation()` ile gönderilir. M_EI gönderilmişse ilk deneme aynı alım çağrısında yapılır. Böylece onay beklerken gelen ikinci sorgu `REPLY_OVERLOAD` ile bağlantıyı kapatmaz. |
| Veri | Uygulama yalnız veriyi seçer: `iec104_get_interrogation_data(qoi, data_index, &data)` sıradaki veri kümesinin tipini (`M_SP_NA_1`, `M_SP_TB_1`, `M_ME_NC_1` veya `M_ME_TF_1`), nesne dizisini ve nesne sayısını verir. Başlığı kütüphane yazar: COT sorgu yanıtıdır (sayısal olarak QOI ile aynı), OA sorgudan, CA istasyon adresinden alınır. Kütüphane diziyi kodlar ve tek ASDU'ya sığmayan kümeyi birden fazla I çerçevesine böler. Sorgu durumu iki sayaç tutar: `index` sıradaki kümeyi, `offset` o kümede işlenen nesne sayısını gösterir; ikisi de yalnız nesneler gönderime kabul edilince veya atlanınca ilerler. TX veya `k` penceresi dolarsa aynı `qoi` ve `data_index` sonraki `poll`'da tekrar istenir ve gönderim `offset`'ten sürer; bu yüzden aynı `data_index` için nesnelerin sırası ve sayısı değişmemelidir. Kodlanamayan nesne loglanır ve atlanır. `OK` ile `object_count = 0` gelirse küme atlanır ve sıradaki `data_index` istenir. Port nesne bildirip `NULL` dizi veya gönderilmeyen tip verirse sorgu olumsuz `ACT_TERM` ile biter. Her `poll` en fazla `k` ASDU gönderir. |
| Sonlandırma | `END` olumlu, `ERROR` olumsuz (`P/N=1`) `ACT_TERM` üretir. `ACT_TERM` yalnız son veriden sonra gider ve TX kabul edene kadar aynı P/N ile tekrar denenir; sorgu ancak o zaman IDLE olur. |
| STOPDT ve kapanış | Aktarım `STARTED` değilken veya yanıt yuvası doluyken aşama, `index` ve `offset` korunur, veri portu çağrılmaz; sorgu `STARTDT` sonrasında sürer. `STOPDT_ACT` ve `iec104_set_sbo()` yalnız SBO seçimlerini temizler. Oturum `CLOSED` ise `run_interrogation()` sorguyu temizler; yeni bağlantıda `iec104_open()` sorguyu ve seçimleri temizler. |
| Kendiliğinden olaylar | Eski ürünle aynı kural: sorgu sürerken `iec104_can_send_data()` `false` döner ve gönderim işlevleri veri kabul etmez (7.2). |
| Çağrı sırası | `iec104_poll()` ve `iec104_receive()`, oturum işleminden sonra `run_interrogation()` çağırır; bekleyen komut yanıtı sorgu çerçevelerinden önce gider. |
| T biti | Sorgunun T biti `ACT_CON` ve `ACT_TERM`'de korunur. |

**İstasyon modülündeki eşleme:** `iec104_is_interrogation_supported()` QOI 20-24 için `true` döner. `iec104_get_interrogation_data()` veri kümelerini eski motorun `poll_interrogation()` sırasıyla verir; `data_index` küme numarasıdır:

| `data_index` | Veri kümesi | QOI 20 | QOI 21 | QOI 22 |
|---|---|---|---|---|
| 0 | Anlık akım; kullanılan her hat için üç faz | `M_ME_NC_1` | `M_ME_TF_1` | Yok |
| 1, 2, 3 | Enerji, yük akımı ve RF haberleşme var/yok | `M_SP_NA_1` | Yok | `M_SP_TB_1` |
| 4 | Açma başarısız alarmı; `get_trip_failed` yoksa küme boştur | `M_SP_NA_1` | Yok | `M_SP_TB_1` |
| 5 | Batarya uyarısı; IOA 0 ise küme boştur | `M_SP_NA_1` | Yok | `M_SP_NA_1` |
| 6 | Dijital girişler; röle/DIN IOA'sı çakışıyorsa küme boştur | `M_SP_NA_1` | Yok | Yok |

- İstasyon sorgusu (QOI 20) eski motor gibi zaman etiketsiz tipleri, grup sorguları zaman etiketli tipleri kullanır.
- Sorguya girmeyen veya verisi olmayan küme `object_count = 0` ile döner; kütüphane sıradaki kümeyi ister.
- Callback tanımlı değilse veya alanı doldurmazsa nokta geçersiz kalite (IV=1) ve geçersiz zaman etiketiyle gönderilir.
- Alanları bozuk zaman etiketi kodlanamaz. Nesne atlanmasın diye istasyon modülü böyle etiketi kaynağı geçersiz (IV=1) olarak gönderir.
- Eski motor her hat için üç nesnelik ayrı ASDU gönderirdi. Yeni yapıda bir küme bütün hatları taşır ve kütüphane ASDU sınırına göre böler; nesneler ve sıraları aynıdır.
- **Geçici karar (2026-12-12):** Bu paketleme ve RF durumu gönderimindeki sıra (önce bütün RF, sonra bütün açma başarısız noktaları) şimdilik kalır. Gerçek GSM ve SCADA testlerinde sorun çıkarsa eski motorun düzenine (hat başına ayrı ASDU, faz başına RF ve açma başarısız art arda) dönülecektir. Arıza kaydı sorgularında fark yoktur.
- **Açık risk (2026-12-12):** Bağımsız test master'ı (`c104`) iki davranışa itiraz eder; ikisi de eski motordan gelir ve cihaz testinin sonucunu değiştirmez. `INVALID_COT`: grup sorguları (QOI 21-24) zaman etiketli tipleri (`M_SP_TB_1`, `M_ME_TF_1`) sorgu yanıtı nedeniyle gönderir. `MISMATCHED_TYPE_ID`: aynı IOA istasyon sorgusunda zaman etiketsiz, grup sorgusu, periyodik yayın ve olaylarda zaman etiketli tiple gider. Gerçek SCADA testinde şunlar denetlenmelidir: grup sorgularının verisi kabul ediliyor mu, periyodik yayın nokta değerini güncelliyor mu, arıza kayıtlarının zamanı doğru görünüyor mu. SCADA itiraz ederse seçenekler: QOI 21 ve 22 ile hat noktalarının zaman etiketsiz gönderilmesi veya zaman etiketli veriye ayrı IOA verilmesi. Karar kullanıcıya aittir.
- Arıza kaydı sorgularında (QOI 23 geçici, QOI 24 kalıcı) `data_index = (hat × faz sayısı + faz) × 4 + alan` biçiminde numaralanır; alan sırası akım, süre (`M_ME_TF_1`), yük akımı, enerji (`M_SP_TB_1`). Her küme bir hattın bir fazındaki kayıtların tek alanıdır, en yeni kayıt önce gelir ve en fazla 15 nesne taşır; ASDU sınırları eski motorla aynıdır. Kullanılmayan hat ve kaydı olmayan faz boş küme döner.

## 4. Oturum ve U çerçeveleri

```mermaid
stateDiagram-v2
    [*] --> CLOSED: Sıfırlanmış oturum
    STOPPED --> STARTED: STARTDT_CON TX kabulü
    STOPPED --> STOPPING: STOPDT_ACT
    STARTED --> STOPPING: STOPDT_ACT
    STOPPING --> STOPPED: STOPDT_CON TX kabulü
    STOPPED --> CLOSED: t1 veya protokol hatası
    STARTED --> CLOSED: t1 veya protokol hatası
    STOPPING --> CLOSED: t1 veya protokol hatası
    CLOSED --> STOPPED: Yeni TCP için iec104_session_open
```

| Durum | Davranış |
|---|---|
| `STOPPED` | TCP açık olabilir. STARTDT ve bağlantı testi işlenir. |
| `STARTED` | I ve S trafiği işlenir. Bekleyen U yanıtları gönderim sırasına göre ele alınır. |
| `STOPPING` | Yeni I trafiği durur. Önceden gönderilmiş I çerçeveleri için S onayları işlenir. Bekleyen alım onayı `w` veya `t2` beklenmeden gönderime sunulur. |
| `CLOSED` | Enum'un sıfır değeridir. Sıfırlanmış ama açılmamış oturum da bu durumdadır, nedeni `NONE`'dır ve her isteği reddeder. Kapanışta ilk neden `close_reason` alanında kalır ve çağıran TCP bağlantısını kapatır. |

`iec104_session_handle_apci()` sonucu `ACCEPTED` veya `REJECTED` olur. Beklenmeyen `TESTFR_CON` `REJECTED` döner ve oturum açık kalır. Hatalı `N(S)` oturumu `SEQUENCE_ERROR`, hatalı `N(R)` ise `INVALID_ACK` ile kapatır. Veri aktarımı kapalıyken gelen I/S `NOT_STARTED` ile kapanışa gider. `STOPPING` sırasında daha önce gönderilen I çerçevelerinin S onayları kabul edilir. Yeni TCP bağlantısı açıldığında neden `NONE` olur. [Oturum sözleşmesi](iec104_session.h)

```mermaid
sequenceDiagram
    participant S as SCADA
    participant O as Oturum
    participant T as TX portu
    S->>O: STARTDT_ACT
    O->>T: poll: STARTDT_CON
    T-->>O: Çerçeve kabul edildi
    Note over O: STARTED
    S->>O: STOPDT_ACT
    Note over O: STOPPING, yeni I trafiği durur
    opt RTU alım onayı bekliyor
        O->>T: poll: S onayı
        T-->>O: Çerçeve kabul edildi
    end
    opt SCADA onayı bekleniyor
        S->>O: Son S onayı
    end
    O->>T: poll: STOPDT_CON
    T-->>O: Çerçeve kabul edildi
    Note over O: STOPPED, sıra numaraları korunur
```

`STOPDT_ACT`, henüz TX’e kabul edilmemiş `STARTDT_CON` yanıtını iptal eder. `STOPDT_CON` iki yöndeki onaylar tamamlanınca gönderime verilir. RX tarafında gelen `TESTFR_ACT`, oturum durumunu koruyarak `TESTFR_CON` yanıtı bekletir. Oturumun kendi TESTFR isteği §6’dadır. [Oturum geçişleri](iec104_session.c) · [STARTDT ve gelen TESTFR testleri](../test/iec104/test_iec104_session.c)

`poll()` süresi dolmuş işlemleri denetler, sonra `send_pending()` ile sırasıyla `TESTFR_CON`, `STARTDT_CON`, komut yanıtı, S onayı ve `STOPDT_CON` yanıtlarına bakar. Yerel bağlantı testi (t3) yalnız `poll()` içinde, bu işlemlerden sonra değerlendirilir. Alım akışı APDU'dan sonra yalnız `send_pending()` çağırır.

## 5. I/S sıraları ve onay zamanı

| Alan | Anlamı |
|---|---|
| `send_sequence` | Bir sonraki giden I çerçevesinin `N(S)` değeri. TX kabul ettiğinde ilerler. |
| `oldest_unacked_sequence` | Gönderilmiş ve onayı beklenen ilk I çerçevesinin sıra numarası. Geçerli `N(R)` ile ilerler. |
| `receive_sequence` | Alınması beklenen bir sonraki I sıra numarası. Geçerli I çerçevesiyle ilerler ve giden I/S çerçevelerine `N(R)` olarak yazılır. |
| `unacked_tx_count` | Gönderilmiş ve karşı taraftan onay bekleyen I çerçevesi sayısı. |
| `unacked_rx_count` | Alınmış ve yerel TX üzerinden onaylanmayı bekleyen I çerçevesi sayısı. |
| `first_unacked_rx_ms` | Onayı bekleyen ilk I çerçevesinin alınma zamanı. |
| `k`, `w` | `k` giden onaysız I çerçevesi sınırı, `w` alım onayının gönderim eşiği. |

Sıra numaraları `32767 → 0` biçiminde sarar. `N(R)=1`, `N(S)=0` olan çerçeveyi onaylar. Gelen I çerçevesinde `N(S)` ve `N(R)` denetimleri bitmeden sayaçlar güncellenmez.

```mermaid
sequenceDiagram
    participant S as SCADA
    participant O as Oturum
    participant T as TX portu
    S->>O: İlk geçerli I, N(S)=0
    Note over O: İlk alım onayının saati kaydedilir
    S->>O: Sonraki geçerli I, N(S)=1
    Note over O: İlk zaman damgası korunur
    alt w eşiği veya t2 doldu
        O->>T: S onayı, N(R)=2
    else Bu arada uygulama I gönderiyor
        O->>T: I ve beraberinde N(R)=2
    end
    T-->>O: Çerçevenin tamamı kabul edildi
    Note over O: Bekleyen alım onayı tamamlandı
```

Gönderilen her I çerçevesinin zaman damgası TX kabulünde `send_times_ms` halka dizisine yazılır. Kısmi ACK, `oldest_send_time_index` indeksini ilerletir. Kalan zaman damgaları korunur. Dizi en az `k` adet `uint32_t` yuva içerir. Örneğin `k=64` için 256 bayt gerekir.

`t1` denetimi gelen ACK işlenmeden önce yapılır. Tam sınırda gelen ACK reddedilir. İlk bekleyen kontrol yanıtı ve ilk bekleyen alım onayı da `t1` ile sınırlandırılır. TX reddinde bekleyen alım onayı korunur ve yeniden denemede güncel `N(R)` kullanılır. [Sıra ve zaman aşımı testleri](../test/iec104/test_iec104_session_sequence.c)

### 5.1 Komut yanıtı yuvası

Komut yanıtı (`ACT_CON` veya olumsuz yanıt) `iec104_session_send_reply()` ile verilir. Oturum yanıtı önce kendi yuvasına kopyalar, sonra göndermeyi dener. `true` dönüşü yanıtın TX’e kabul edildiğini veya oturumun sorumluluğu aldığını gösterir; çağıran kaynak tamponu (örneğin RX tamponu) bu dönüşten sonra yeniden kullanabilir. [Yanıt sözleşmesi](iec104_session.h)

| Kural | Davranış |
|---|---|
| Kabul koşulu | Yeni yanıt yalnız `STARTED` durumunda alınır. Yanıt kabul edilen bir I çerçevesinden doğduğu için normal akışta bu koşul sağlanır. |
| `ACT_TERM` | `should_send_act_term=true` yalnız olumlu `ACT_CON` (`COT=7`, `P/N=0`) ile verilebilir. `ACT_CON` TX’e kabul edilince aynı kare `ACT_TERM` olur: COT 10, T biti korunur, P/N sıfır. Yanıtın süresi, giden I çerçevesinin `t1` süresi gibi TX kabulünden sonra okunan saatle yeniden başlar. |
| Gönderim sırası | `send_pending`, yuvayı `STARTDT_CON` bloğundan sonra ve S onayından önce dener. Yuva doluyken `iec104_session_send_asdu()` olay göndermez; komut yanıtı olaylardan önce gider. |
| Dolu yuvaya yeni yanıt | Oturum `REPLY_OVERLOAD` ile kapanır, çağrı `false` döner. |
| Dolu yuvayla kabul edilen I çerçevesi | Alım girişi `send_pending` sonrasında yuvayı denetler. Yuva tamamen boşalmadıysa komut uygulamaya verilmez ve oturum `REPLY_OVERLOAD` ile kapanır. `k=1` iken `ACT_CON` gidip `ACT_TERM` yuvada kalabilir; bu durumda da kapanış olur. Denetim yalnız oturumun kabul ettiği I çerçevelerine uygulanır; S ve U çerçeveleri etkilenmez. |
| Süre | Yanıt `t1` içinde gönderilemezse oturum `REPLY_TIMEOUT` ile kapanır. Süre aktarım durmuşken de işler. |
| STOPDT ve STARTDT | `STOPDT_CON` yuvayı beklemez; yuvadaki yanıt henüz gönderilmiş bir I çerçevesi değildir. Yanıt aktarım durmuşken gönderilmez. `STARTDT_CON` TX’e kabul edildikten sonra aynı `poll` içinde denenir. |

```mermaid
sequenceDiagram
    participant S as SCADA
    participant R as RTU
    Note over R: k=1, olay N(S)=0 onay bekliyor, ACT_CON yuvada
    S->>R: STOPDT_ACT
    Note over R: STOPPING, olayın onayı bekleniyor
    S->>R: S onayı, N(R)=1
    R->>S: STOPDT_CON (yanıt yuvada kalır)
    alt STARTDT t1 dolmadan gelir
        S->>R: STARTDT_ACT
        R->>S: STARTDT_CON
        R->>S: ACT_CON, N(S)=1
    else t1 önce dolar
        Note over R: CLOSED / REPLY_TIMEOUT
    end
```

[Yanıt yuvası testleri](../test/iec104/test_iec104_session_reply.c)

## 6. Bağlantı testi ve zamanlayıcılar

`iec104_session_open()` yeni TCP bağlantısında oturum durumunu sıfırlar ve `last_rx_ms` değerini başlatır. Oturumun kabul ettiği her APDU bu değeri yeniler. Bu süre boyunca başka bir APDU kabul edilmezse `send_testfr_act_if_idle()` `TESTFR_ACT` gönderime sunar. `t3_ms=0` olduğunda oturum kendi bağlantı testini başlatmaz.

```mermaid
sequenceDiagram
    participant S as SCADA
    participant O as Oturum
    participant T as TX portu
    Note over O: TCP açılışı veya son kabul edilen APDU
    Note over O: Alım olmadan t3 doldu
    O->>T: poll: TESTFR_ACT
    alt TX hemen kabul eder veya t1 süresi içinde açılır
        T-->>O: Çerçeve kabul edildi
        Note over O: testfr_sent_ms kaydedilir ve yanıt için t1 başlar
        alt TESTFR_CON t1 dolmadan gelir
            S->>O: TESTFR_CON
            Note over O: Test tamamlanır, yeni t3 aralığı başlar
        else TESTFR_CON gelmez veya tam sınırda gelir
            Note over O: CLOSED, TESTFR_TIMEOUT
        end
    else TESTFR_ACT t3 artı t1 sınırına kadar kabul edilmez
        Note over O: CLOSED, TESTFR_TIMEOUT
    end
```

`should_send_testfr_con`, karşı tarafın testine verilecek yanıtı tutar. `is_waiting_testfr_con`, yerel testin sonucunu bekler. Başka bir geçerli APDU alım boşluğunu yeniler ve yerel testin `t1` süresi işlemeye devam eder. Eşleşen `TESTFR_CON`, yerel testi tamamlar.

| Süre | Başlangıç | Sınırda yapılan işlem |
|---|---|---|
| `t1_ms` | Giden I’nin veya yerel `TESTFR_ACT` isteğinin TX kabulü. İlk bekleyen alım onayı ve kontrol yanıtı için beklemenin başladığı an. | Oturum `CLOSED` olur. Neden aşağıdaki `t1` tablosundan belirlenir. |
| `t2_ms` | İlk onaysız I çerçevesinin alındığı an. | `w` eşiğine ulaşılmamışsa S onayı gönderime sunulur. |
| `t3_ms` | TCP açılışı veya son kabul edilen APDU. | Yerel `TESTFR_ACT` gönderime sunulur. TX kabulüne en fazla bir `t1` süresi verilir. |

| `t1` denetimi | `close_reason` | Eski ürün ve olay kaydı karşılığı |
|---|---|---|
| Gönderilen en eski I için ACK gelmedi | `ACK_TIMEOUT` | `iec104_station_poll()` gönderim ACK süresi. `IEC104_ELOG_DISC_ACK_TIMEOUT`. |
| Gönderilen `TESTFR_ACT` için `TESTFR_CON` gelmedi | `TESTFR_TIMEOUT` | `iec104_station_poll()` bağlantı testi yanıt süresi. `IEC104_ELOG_DISC_TESTFR_TIMEOUT`. |
| Bekleyen `STARTDT_CON`, `STOPDT_CON` veya `TESTFR_CON` gönderilemedi | `REPLY_TIMEOUT` | `poll_command_reply()` ile aynı yerel yanıt bekleme sınıfı. `IEC104_ELOG_DISC_REPLY_TIMEOUT`. |
| Yuvadaki komut yanıtı (`ACT_CON`, olumsuz yanıt veya `ACT_TERM`) gönderilemedi | `REPLY_TIMEOUT` | `poll_command_reply()` komut yanıtı süresi. `IEC104_ELOG_DISC_REPLY_TIMEOUT`. |
| Alınan I için yerel S onayı TX’e verilemedi | `REPLY_TIMEOUT` | Yerel yanıt bekleme sınıfı. Ürün olay kaydında `IEC104_ELOG_DISC_REPLY_TIMEOUT`. |
| Yerel `TESTFR_ACT`, `t3 + t1` sınırına kadar TX’e verilemedi | `TESTFR_TIMEOUT` | Bağlantı testi başlamadan süre doldu. Ürün olay kaydında `IEC104_ELOG_DISC_TESTFR_TIMEOUT`. |

Yeni kütüphanede `REPLY_TIMEOUT`, eski üründeki bekleyen komut yanıtı sınıfına ek olarak, TX’e verilemeyen yerel U yanıtlarını ve S onayını kapsar. `REPLY_OVERLOAD` (5.1) eski ürünle aynı anlamda eklendi. `INIT_TIMEOUT` ve `RX_OVERFLOW` eski üründeki diğer kapanış nedenleridir. [Eski zaman aşımı yolları](../Application/libiec104/iec104.c) · [Ürün olay kodları](../Application/iec104_process.c)

Saat ölçümü `iec104_get_uptime_ms()` ile yapılır. Geçen süre işaretsiz milisaniye farkıyla hesaplanır, böylece 32 bit saatin sıfıra dönmesi zamanlayıcıyı yeniden başlatmaz. [t3 ve TESTFR sınır testleri](../test/iec104/test_iec104_session_sequence.c)

**Tur kuralı:** t1 kararı her turda bir kez, turun girişinde verilir: alım turunda `iec104_session_handle_apci()` girişinde, periyodik turda `iec104_session_poll()` girişinde. `process_apdu()` APDU'dan sonra `poll` yerine t1 kararı vermeyen `iec104_session_send_pending()` çağırır; ACK ile açılan pencere ve bekleyen yanıt aynı turda gider. `iec104_session_send_asdu()` ve `iec104_session_send_reply()` t1 denetlemez; kapalı veya başlamamış oturumu durumdan reddeder. Normal uygulama döngüsü önce `poll`, sonra `send_asdu` çağırır.

| Durum | Sonuç |
|---|---|
| Tur t1 dolmadan başladı, süre tur içinde doldu | Turdaki ACK ve gönderimler tamamlanır. Oturum bir sonraki turun girişinde kapanır. |
| Tur t1 dolduktan sonra başladı | Gelen ACK oturumu kurtaramaz. Oturum girişte kapanır, sayaçlar ilerlemez. |
| Oturum alım ile kontrol arasında kapandı | Kontrol `IGNORED` döner; komut işlenmez, yanıt denenmez. |

Her işlev saati kendisi okur; tur zamanı parametre olarak taşınmaz. Standart t1, t2 ve t3 sürelerini 1 saniye çözünürlükle tanımlar, eski ürün de 1 saniyelik `protocol_tick` ile karar verir. Bu yüzden bir tur içindeki milisaniye farkları önemsizdir. Uygulama, veri gelmediğinde de zamanlayıcıların işlemesi için `iec104_session_poll()` işlevini periyodik çağırmalıdır. [Tur testleri](../test/iec104/test_iec104_session_sequence.c)

## 7. Port ve bağlantı yaşam döngüsü

```mermaid
sequenceDiagram
    participant A as Uygulama
    participant O as IEC 104 oturumu
    participant P as Port
    A->>O: Yeni TCP için iec104_session_open
    alt Yapılandırma geçerli
        O->>P: iec104_get_uptime_ms
        P-->>O: Monoton milisaniye
        O-->>A: true
    else Yapılandırma hatalı
        O-->>A: false, oturum CLOSED
    end
    A->>O: Başarılı açılıştan sonra alım veya periyodik poll
    O->>P: iec104_send_frame, APDU ve boy
    P-->>O: Tam kabul veya sıfır bayt kabul
```

**Kurallar:**

- Uygulama, yeni TCP bağlantısında `iec104_open()` çağırmalıdır. Bu işlev alım durumunu sıfırlar ve `iec104_session_open()` ile oturumu açar; sıfırlanmayan alım durumu, önceki bağlantıdan kalan yarım APDU'ya yeni baytları eklerdi.
- Açılış bütün ayarları bir kez denetler: `k` ve `w` 1–32.767 aralığında, `0 < t2_ms < t1_ms`, `send_times_ms` boş değil ve `send_time_capacity >= k`. `t3_ms=0` bağlantı testini kapatır. Ayarlar oturuma kopyalanır, zaman dizisinin adresi TCP bağlantısı boyunca geçerli kalmalıdır.
- Açılış `false` döndürürse oturum `CLOSED` olur ve uygulama alımı başlatmamalıdır. Önceki kapanış nedeni ve sayaçlar okunabilir kalır.
- Aynı oturum tek yürütme bağlamından kullanılmalıdır. Port işlevleri beklemeden dönmeli ve aynı oturuma çağrı içinden yeniden girilmemelidir.
- TX portu bütün APDU’yu kabul ettiğinde `true`, sıfır bayt kabul ettiğinde `false` döndürmelidir. Gönderim tamponu çağrı süresince geçerlidir. Karşı tarafın protokol onayı §5’te işlenir.
- `iec104_get_uptime_ms()` RTC ayarlarından bağımsız, açılıştan beri geçen monoton milisaniyeyi döndürmelidir; yalnız geçen süre (t1, t2, t3, SBO süresi) için kullanılır. Tarih-saat `iec104_get_clock()` ile RTC'den okunur; RTC geçersizse `SOURCE_INVALID` döner ve zaman etiketi IV=1 ile yazılır.
- Tek komut portu (`iec104_execute_c_sc_na_1`) beklemeden dönmeli ve `true` ile yalnız komutun kabul edildiğini bildirmelidir. IOA'ya göre röle, dijital çıkış veya başka bir işlem seçilir.
- Saat portu (`iec104_set_clock`) beklemeden dönmeli ve yalnız takvim olarak geçerli zamanla çağrılır. `true` saatin ayarlandığını bildirir.
- Ayarlar `iec104_init()` ile verilir; başarısız init sonrasında `iec104_open()` `false` döner ve hiçbir komut işlenmez. Web arayüzünden değişen SBO ayarı `iec104_set_sbo()` ile uygulanır; `init`'i yeniden çağırmak gerekmez. Çağrı, komutları işleyen aynı uygulama bağlamında yapılmalıdır; ayar yazımı ile seçimlerin silinmesi arasına execute girmemelidir. **Entegrasyonda yapılacak:** mevcut bekleyen yapılandırma akışı (`iec104_process.c`) bu çağrının yeridir.
- **Entegrasyonda yapılacak (reset):** Reset IOA'sını `iec104_is_c_rp_na_1_supported()` portu `ioa_modem_reset` ayarından denetler. İstek tüketildiğinde mevcut `iec104_reboot_process` başlatılır; bu süreç onayın hatta çıkmasını bekler, soketi kapatır ve en son fiziksel reseti yapar. Uygulama döngüsü 3.9'daki denetim sırasını korumalıdır; korunamıyorsa belirli yanıtın TX'e kabul edildiğini bildiren bir mekanizma tasarlanmalıdır.
- **İstasyon modülünde yapıldı (saat, 7.1):** `iec104_set_clock()`, eski `apply_clock_time()` gibi zamanı `rtc_t` yapısına çevirip `rtc_sync_with_source(..., RTC_SOURCE_IEC104)` çağırmalıdır. 2026 alt sınırı ve son eşitleme kaydı bu işlevde kalır.
- **İstasyon modülünde yapıldı (tek komut, 7.1); ürün tarafında sınanacak:** `iec104_is_c_sc_na_1_supported()`, röle IOA'larını tanımalı ve eski üründeki röle ve DIN IOA çakışma denetimini (`configured_ioa_overlaps`) tek bir uygulama girişinden çağırmalıdır. Çakışma varsa iki röle IOA'sı için de `false` döner. Gerçek bir DIN çakışmasının portu `false` döndürdüğü ürün tarafında ayrıca sınanmalıdır. Eski ürünün `sbo_execute_timeout = 0 → 60 s` dönüşümü uygulamada yapılır. Zaman etiketi RTC'den uygulamada üretilir ve `iec104_cp56time2a_t` yapısına çevrilir; RTC geçerli değilse durum `SOURCE_INVALID` verilir. Eski `cp56time2a.c` modülü `bsp.h` ve RTC'ye bağlı olduğu için kütüphaneye alınmaz.

`iec104_send_frame()` ve `iec104_get_uptime_ms()` zorunludur ve varsayılanları yoktur. Diğer portların zayıf (weak) varsayılanı `iec104_port.c` içindedir: hiçbir komut tipini, IOA'yı, reseti ve sorguyu desteklemez, saati ayarlamaz, saat okumasında geçersiz kaynak döndürür. Ürün aynı adla kendi işlevini yazar. Zayıf tanım yalnız ELF hedefinde etkindir; başka nesne biçiminde varsayılan dosya, portlarını kendisi yazan uygulamayla birlikte derlenmemelidir. [Port sözleşmesi](iec104_port.h) · [Varsayılan portlar](iec104_port.c)

### 7.1 İstasyon modülü

[İstasyon modülü](../iec104_station/iec104_station.c) ürünün IEC 104 uygulamasıdır. Ürün dosyaları yalnız [`iec104_station.h`](../iec104_station/iec104_station.h) arayüzünü (`iec104_station_` önekli işlevler) kullanır; kütüphane başlıklarını içermez. Modül kütüphane portlarını (`iec104_port.h`) ürün servisleriyle gerçekler. [İstasyon modülü testleri](../test/iec104/test_iec104_station.c)

**Firmware derlemesi (2026-12-12):** `.cproject` içinde `iec104/` ve `iec104_station/` kaynak yolu olarak eklidir; Eski motor (`Application/libiec104/iec104.c/.h`) depodan kaldırılmıştır; aynı dizindeki ayar, günlük, zaman ve yardımcı dosyalar kullanılmaya devam eder. `iec104/iec104_port.c` derlenir ve isteğe bağlı portların zayıf varsayılanlarını verir; port işlevlerini istasyon modülü gerçekler ve bağlamada onun tanımları seçilir. `iec104_application.c` içindeki grup 3 ve 4 sorgu süreçleri kaldırılmıştır. Kütüphane işlevlerindeki geçici `_1` soneki kaldırılmıştır; Type ID adlarındaki `_1` (`m_sp_na_1` gibi) standarda aittir ve kalır.

| Konu | Kural |
|---|---|
| Alım | `iec104_station_receive()` eski motordaki gibi yalnız 1280 baytlık tampona ekler; komutlar `iec104_station_poll()` içinde, IEC 104 sürecinde işlenir. Tampon taşarsa bağlantı `RX_OVERFLOW` ile kapanır. |
| Oturum açılışı | Oturum, soketin ilk verisinden sonraki ilk `poll` çağrısında açılır; boş bağlantıda açılmadığı için TCP yokken t3 işlemez. Eski motor t3'ü ilk STARTDT'den sonra başlatır; yeni oturum ilk veriden sonra başlatır. Protokol kapanışından sonra soket reseti (`iec104_station_reset()`) gelene kadar yeni veri işlenmez ve oturum yeniden açılmaz. |
| Kapanış | Yeni oturum nedenleri eski `iec104_close_reason_t` değerlerine açık `switch` ile eşlenir (sayısal değerler farklıdır). `RX_OVERFLOW` istasyon modülünün kendi nedenidir. İlk neden soket reseti gelene kadar korunur; `REQUEST_SOCKET_CLOSE` bağlantı başına bir kez bildirilir. |
| Olaylar | Kütüphane olayları `iec104_handle_event()` portunda eski olaylara çevrilir: `LINK_STARTED` → `LINK_ACTIVATED`, `RESET_CONFIRMED` → `REBOOT_REQUESTED`, `CLOSED` → kapanış nedeni eşlenir ve `REQUEST_SOCKET_CLOSE` bir kez bildirilir. Olayların ne zaman üretildiği 7.2'dedir. |
| Portlar | `iec104_send_frame` → `io.send` (0 başarı, -1 ret); `iec104_get_uptime_ms` → `bsp_get_tick()`; tek komut → yerel IO röle IOA'ları ve `io.set_relay`; eski `configured_ioa_overlaps()` kuralındaki iki röleyi birlikte reddetme korunur; sıfır tabanlı arıza blokları her hatta atlanır. `is_relay_or_din_ioa_used()` her röle ve DIN IOA'sını `is_ioa_used()` ile sorar; batarya, modem reset ve kullanılan hatların noktaları eşitlikle, arıza kayıtları ise taban + hat × blok boyu adresinden başlayan 180 IOA'lık bloklar olarak denetlenir. Denetim komut anında yapılır, çünkü web kaydında hat IOA'ları hemen, röle/DIN/batarya IOA'ları soket kapanınca devreye girer ve açık bağlantıda geçici bir çakışma oluşabilir. Ürün geçişinde bütün IOA ayarları tek bir etkin yapılandırma olarak devreye alınırsa çakışma açılışta ve ayar uygulanırken bir kez denetlenir, komut başına tarama kaldırılır. Saat portları eski `cp56time2a` modülü ve `rtc_sync_with_source(..., RTC_SOURCE_IEC104)` üzerinden çalışır. |
| Ayarlar | `iec104_station_set_config()` ve `iec104_station_set_io_map()` yalnız oturum yokken uygulanır; web değişikliği soket kapanışında devreye girer. SBO ayarı bunun dışındadır: `iec104_station_set_sbo()` oturum açıkken de hemen uygulanır (3.5). İstasyon röle ve DIN haritası boş başlar; varsayılan adresler NVRAM'dedir ve haritayı uygulama verir. IOA'sı 0 olan röle veya DIN tanımsızdır: röle komutu `COT=47` alır, DIN noktası sorguda ve durum gönderiminde yer almaz, DIN değişim kaydı harita düzeltilene kadar bekler (`RECORD_WAIT`). Açılışta harita reddedilirse istasyon bu boş haritayla çalışır. Yeni oturumun veya kontrolün kabul etmediği ayar (`t2 >= t1`, `k` veya `w` sıfır, CA 0 ya da 65535) `iec104_station_set_config()` tarafından kopyalanmadan reddedilir; önceki ayar çalışmaya devam eder. `iec104_station_init()` verilen ayarı eski motordaki gibi olduğu gibi saklar (port, SBO ve adresler korunur), geçersizse kurulumu reddeder. GSM katmanı TCP bağlantısını kabul edebilir; istasyon modülü ilk veriden sonraki `poll()` çağrısında IEC 104 oturumunu açmadan soketin kapatılmasını bir kez ister (neden `NONE`, açıklama CSLOG'da). Komut işlenmez, röle sürülmez. Web'den düzeltilen ayar soket kapanışında uygulanır. Ürün yolunda bu duruma bozuk NVRAM ya da kod hatası dışında ulaşılmaz; web aynı alanları kayıttan önce denetler. Aralık dışındaki t3, eski motordaki gibi init sırasında saklanan ayara varsayılan olarak yazılır; oturum ve `iec104_station_get_t3_timeout()` aynı değeri görür. SBO süresi saniyedir, 0 ise 60 s. |
| Başlatma sonu ve kapı | Kütüphanededir (7.2). İstasyon modülü M_EI göndermez, yanıt yuvasına ve sorgu durumuna bakmaz. |
| Batarya uyarısı | `iec104_can_send_data()` doğruysa ve kapatma isteği yoksa `iec104_station_poll()` sonunda denenir; `iec104_send_m_sp_na_1()` ile `M_SP_NA_1`, tek nesne, COT 3, IOA `ioa_aku_uyarisi`. IOA 0 ise gönderilmez. Nokta güç kartı özetinden (`power_board_get_snapshot()`) okunur; özet yoksa veya alarm alanı geçerli değilse IV=1 gider. Bağlantıda bir kez, sonra yalnız hattaki SIQ baytı değişince gider (yalnız kalite biti değişse de). Son değer gönderim 1 döndürünce güncellenir; 0 dönerse sonraki turda yeniden denenir. Soket reseti gönderildi bilgisini temizler. İstasyon sorgusundaki (COT 20) batarya nesnesi GI veri kümeleri adımındadır. |
| Röle IOA'sı 0 | IOA'sı 0 bırakılmış röle kullanılmıyor sayılır; IOA=0 taşıyan `C_SC_NA_1` röleyi sürmez ve `COT=47` alır. |
| Sorgu verisi | QOI 20, 21 ve 22 için veri kümeleri ürün servislerinden doğrudan okunur (3.10): hat verisi `rf_get_phase_data()`, batarya `power_board_get_snapshot()`, dijital girişler `digital_input_get_all()`. Röle komutu `relay_set()` çağırır. Eski `iec104_station_io_t` yapısından yalnız `send` ve `on_event` kullanılır. |
| Periyodik yayın | `periodical_send_interval` saniyede bir, kullanılan hatların akım (`M_ME_TF_1`), enerji, yük akımı ve RF haberleşme (`M_SP_TB_1`) değerleri COT 3 ile gönderilir. Aralık 0 ise yayın kapalıdır. Süreyi `iec104_station_tick()` (1 s) sayar; sayaç aralığa ulaşınca durur ve yayın tamamlanınca sıfırlanır. Sayaç bağlantının ilk STARTDT'sinden önce işlemez, STOPDT sırasında işlemeye devam eder (eski motorla aynı). Yayını `iec104_publish()` yürütür: aileleri `iec104_get_publish_data()` portu sırayla verir, bölmeyi ve kaldığı yeri kütüphane yönetir. TX veya pencere dolarsa yayın kaldığı nesneden sonraki turda sürer. Yayın hatayla bırakılırsa da sayaç sıfırlanır ve sonraki aralık beklenir. Bağlantı reseti ve ayar değişikliği sayacı ve yayın yapısını (`iec104_publish_t`) sıfırlar. |
| Ürünün çağırdığı gönderimler | `iec104_station_send_din_states()` dört DIN noktasını `M_SP_NA_1` ile gönderir: kapı kapalıysa veya TX reddederse `false`, gönderilecek veri yoksa `true` döner. `iec104_station_send_rf_communication_states()` RF haberleşme ve açma başarısız ailelerini `M_SP_TB_1` ile gönderir; hepsi gidince `true` döner, aksi hâlde sonraki çağrı kaldığı nesneden sürer. Eski motor iki aileyi faz başına sırayla yazardı; yeni yapıda önce RF, sonra açma başarısız ailesi gider. |
| Kalıcı kayıtların teslimi | `iec104_station_send_event_record()` aynı anda tek kaydı gönderir ve SCADA onayını izler. Arıza kaydı iki ASDU'dur: akım ve süre `M_ME_TF_1`, enerji ve yük akımı `M_SP_TB_1`. Açma başarısız alarmı, alarm onayı (IOA 300000 + fider × 3 + faz) ve DIN değişimi tek `M_SP_TB_1` taşır. Nesnelerin hepsi gönderimden önce kurulur. İkinci ASDU pencereye sığmazsa istasyon modülünde saklanır ve `iec104_station_poll()` gönderir. Son ASDU gidince `iec104_track_ack()` çağrılır; oturum, bu çerçeveyi kapsayan geçerli N(R) geldiğinde tek bir işaret koyar ve `on_done` sonraki `poll` turunda çağrılır. İşaret oturum kapansa da korunur: onay ile kapanış aynı TCP parçasında gelirse kayıt teslim edilmiş sayılır. Soket reseti bekleyen kaydı geri çağrı yapmadan bırakır; kayıt gönderilmemiş kalır. |
| Gönderilemeyen kayıt | Yapısal olarak geçersiz kayıt (arıza veya alarm kaydında geçersiz fider ya da faz, bilinmeyen kayıt türü) uyarı loguyla atlanır ve `on_done` hemen çağrılır. Kalıcı günlük yalnız en yeni kaydı ilerletebildiği için atlanan kayıt da gönderilmiş işaretlenir; aksi hâlde arkasındaki kayıtlar gitmez. IOA'sı tanımsız alarm, aralığı çakışan alarm onayı ve geçersiz kanallı DIN kaydı eski motordaki gibi reddedilir (`false`) ve replay yeniden dener. |
| Kodlanamayan kayıt (`INVALID`) | İstasyon gönderim sonucunda `BUSY` ile `INVALID` durumunu ayırır. `BUSY`: kayıt bekler, çağıran aynı kaydı yeniden verir; ikinci ASDU ise saklanır ve `poll_tracked_record()` yeniden dener. İlk ASDU `INVALID` dönerse hatta hiçbir çerçeve yoktur; kayıt hata loguyla atlanır ve `on_done` çağrılır (yapısal olarak geçersiz kayıtla aynı gerekçe: arkadaki kayıtlar tıkanmasın). Arıza kaydının ikinci ASDU'su `INVALID` dönerse ikinci ASDU hata loguyla bırakılır, giden ilk ASDU'nun onayı izlenir ve kayıt o onayla tamamlanır; SCADA bu kayıtta akım ve süreyi alır, enerji ve yük akımı durumunu almaz. Hiçbir dalda kayıt sonsuza kadar beklemez. **Erişilebilirlik (kaynak incelemesi, 2026-12-12):** Mevcut ürün verisiyle bu iki dal oluşmaz. Kayıt IOA'ları `ioa_3byte_t` alanlarından gelir ve 24 biti aşamaz; kalite yalnız IV bitini taşır; zaman etiketi `convert_timestamp()` çıktısıdır (geçerli zaman veya "kaynak geçersiz" işareti, ikisi de kodlanır); kodlayıcı ölçüm değerini denetlemez; iletim nedeni sabit `COT=3`'tür. Dallar, bu kurallardan biri ileride bozulursa kaydın gönderilmiş sayılmaması ve beklemede kalmaması için durur. Batarya uyarısı ve DIN durumu gönderiminde de `INVALID` yeniden denenmez; yalnız `BUSY` yeniden denenir. |
| Replay beklemesi | Kayıt gönderimi ortak gönderim kapısından geçer; süren sorgu, bekleyen komut yanıtı ve gönderilmemiş `M_EI` kaydı reddeder. Replay süreci art arda retleri hata saydığı için `iec104_station_is_replay_blocked()` bu durumlarda da `true` döner ve replay hata saymadan bekler. Eski motorda aynı beklemeyi arıza sorgusu süreçlerinin tuttuğu semafor sağlıyordu; semaforun başka kullanıcısı kalmadığı için kaldırılmıştır. Pencere doluluğu eski motordaki gibi hata sayılır. Gerçek replay süreciyle küçük `k` penceresindeki sınama devreye almada yapılır. |
| Kalıcı kayıtların üretimi | Arıza, alarm ve alarm onayı kayıtlarını IEC 104'e yalnız replay süreci gönderir; DIN değişimi ayrıktır (satır sonu). Üretici (`rf_events.c`, `rf_alarm.c`, `iec104_report_fault_event()`) kaydı `iec104_event_log_add*()` ile ekler ve `iec104_replay_notify()` çağırır; bağlantı durumunu, gönderim uygunluğunu ve SCADA onayını bilmez. Bağlantı açıksa ve replay çalışmıyorsa bildirim süreci 15 saniyelik başlangıç beklemesini atlayarak uyandırır; bağlantı kapalıysa kayıt sonraki STARTDT'yi bekler. Dört kayıt türü de aynı yazım sırasını kullanır: önce gönderilmemiş aralık NVRAM'de ayrılır, sonra kayıt Flash'a yazılır ve geri okunarak doğrulanır. Böylece yazım ile senkronizasyon arasında enerji kesilirse kayıt replay aralığının dışında kalmaz. Flash okuma hatası (SPI zaman aşımı) hata olarak döner: aralık ve okuma imleci değişmez, sonraki deneme aynı kaydı okur. DIN değişimi ayrıktır: `iec104_report_din_change()` kaydı ekledikten sonra bağlantı açıksa doğrudan gönderir; replay yolundan giderse her canlı değişimden sonra güncel DIN durumu da yeniden yayınlanırdı. |
| Arıza kaydı sorguları | QOI 23 geçici, QOI 24 kalıcı arıza kayıtlarını arıza günlüğünden okur (3.10). `ACT_CON`, veri ve `ACT_TERM` sırasını kütüphane yürütür; eski motorda bu işi ürün süreçleri yapıyordu. |
| Taşınmayan eski işlevler | Arıza sorgusunu kütüphane yürüttüğü için fider arıza gönderimi ve sorgu onayı işlevleri yoktur. İzlenmeyen kayıt gönderimi ve `M_DP_TB_1` gönderimini ürün çağırmadığı için taşınmamıştır. |

### 7.2 Kütüphane girişi

**Port sınıfları (0.50):** `iec104_send_frame()` ve `iec104_get_uptime_ms()` zorunludur; varsayılanları yoktur ve eksikse bağlama hatası oluşur. Diğer portlar isteğe bağlıdır: `iec104_port.c` zayıf (weak) varsayılan verir ve varsayılan hiçbir komut tipini, IOA'yı, reseti ve sorguyu desteklemez, saati ayarlamaz, veri üretmez. Ürünün desteklediği komut tipleri `iec104_station.c` içindeki `iec104_is_type_supported()` işlevinde tek `switch` ile yazılıdır. Tipin protokol kuralları (gövde boyu, CA, COT, IOA, SBO, yanıt) kütüphanede kalır. Windows host derleyicisi ayrı nesne dosyasındaki zayıf tanımı bağlamadığı için host testinde varsayılanlar normal tanımdır ve yalnız `test_iec104_port.c` ile derlenir.

**Amaç:** Uygulamanın protokol sırasını bilmeden kütüphaneyi kullanmasını sağlamak.

**Kullanım yeri:** Uygulama yalnız [`iec104.h`](iec104.h) ve [`iec104_port.h`](iec104_port.h) başlıklarını kullanır. Oturum, çerçeve ve kodlayıcı modülleri kütüphanenin iç parçalarıdır; alım ve komut işleme giriş dosyasının içindedir. [Giriş testleri](../test/iec104/test_iec104.c) · [Alım testleri](../test/iec104/test_iec104_receive.c) · [Komut testleri](../test/iec104/test_iec104_command.c)

Kütüphane girişleri `iec104_init()`, `iec104_open()`, `iec104_receive()`, `iec104_poll()` ve `iec104_close()` işlevleridir; ayar tipi `iec104_protocol_config_t` adını taşır (`iec104_config_t` NVRAM tipidir).

| İşlev | Ne zaman çağrılır | Ne yapar |
|---|---|---|
| `iec104_init()` | Açılışta ve ayar değişince, bağlantı yokken | Ayarları denetler ve saklar. `false` dönerse `iec104_open()` da `false` döner. |
| `iec104_open()` | Yeni TCP bağlantısında | Alım durumunu, select tablosunu, sorguyu ve bayrakları sıfırlar, oturumu açar. |
| `iec104_close()` | Soket kapanınca | Oturumu kapatır; olay bildirmez. |
| `iec104_set_sbo()` | SBO ayarı çalışma anında değişince | SBO'yu açar veya kapatır, select süresini değiştirir (3.5). |
| `iec104_receive()` | TCP verisi gelince | Aşağıdaki alım adımlarını her APDU için sırayla yürütür. |
| `iec104_poll()` | Her döngü turunda | Zamanlayıcılar, bekleyen yanıt, M_EI yeniden denemesi ve süren sorgu. |
| `iec104_can_send_data()` | Veri hazırlamadan önce | Kapı: oturum `STARTED`, M_EI gönderilmiş, yanıt yuvası boş, süren sorgu yok. |
| `iec104_send_m_sp_na_1()`, `iec104_send_m_sp_tb_1()`, `iec104_send_m_me_tf_1()` | Kapı açıkken | Diziyi ASDU'lara böler (60, 22 ve 16 nesne), her ASDU'yu ayrı I çerçevesiyle gönderir. |
| `iec104_publish()` | Çok kümeli yayın için, her turda | Kümeleri `iec104_get_publish_data()` portundan sırayla alır ve COT 3 ile gönderir. Kaldığı yer çağıranın `iec104_publish_t` yapısındadır; kütüphane yayın durumu tutmaz. Sonuç `PENDING`, `DONE` veya `ERROR` olur. |

**Alım adımları (`iec104_receive()`, her APDU için):**

1. `assemble_apdu()` baytları APDU tamponunda birleştirir; APDU tamamlanmadıysa işlev döner.
2. `process_apdu()` APDU'yu çözer, oturuma verir ve kabul edilen I çerçevesindeki komutu `handle_command()` ile işler (3.1). Bekleyen reset onayı yanıt yuvasından çıktıysa komuttan önce `RESET_CONFIRMED` bildirilir.
3. M_EI gönderilmişse `run_interrogation()` süren sorguyu ilerletir.
4. `handle_session_changes()` oturum değişikliklerini işler: ilk `STARTED` geçişinde M_EI gönderilir, her `STARTED` geçişinde `LINK_STARTED`, kapanışta bir kez `CLOSED` bildirilir.

**Kurallar:**

- Gönderim işlevleri (`iec104_send_m_sp_na_1()`, `_m_sp_tb_1()`, `_m_me_nc_1()`, `_m_me_tf_1()`) `iec104_send_result_t` döndürür. `sent` yalnız TX'e kabul edilen nesneleri sayar; `status` neden durulduğunu söyler.

  | `status` | Anlamı | Uygulama |
  |---|---|---|
  | `IEC104_SEND_OK` | Bütün nesneler TX'e verildi. | Onay gerekiyorsa `iec104_track_ack()` çağırır. |
  | `IEC104_SEND_BUSY` | Aktarım kapalı, kapı kapalı, `k` penceresi dolu veya taşıma reddetti. | Sonraki turda `&objects[sent]` adresinden sürdürür. |
  | `IEC104_SEND_INVALID` | `objects[sent]` kodlanamıyor (IOA 24 biti aşıyor, kalitede ayrılmış bit, geçersiz zaman) veya çağrı geçersiz (`NULL` dizi, geçersiz iletim nedeni). | Nesneyi atlamaya (`sent + 1`) veya gönderimi bırakmaya kendisi karar verir. Geçersiz iletim nedeninde atlamak sonucu değiştirmez. |

- Genel gönderim kodlanamayan nesnede durur; arkasındaki nesneler denenmez. Parça kodlanamazsa bozuk nesne, parçadaki nesneler tek tek denenerek bulunur; bu durumda ondan önceki sağlam nesneler tek nesnelik ASDU'larla gider. Kodlanamayan bir kayıt gönderilmiş sayılmaz: uygulama sonucu `OK` ile sınadığı sürece onay izlemesi başlamaz.
- Sorgu ve yayın kodlanamayan nesnede takılmaz: `send_data_set()` nesneyi loglar, atlar ve işlenmiş sayar; arkasındakiler gider. Atlama kararı yalnız buradadır.
- Kütüphane izleme verisini kuyruğa almaz ve kullanıcı verisi saklamaz; gönderilemeyen verinin yeniden denenmesi, saklanması ve teslim politikası uygulamanındır.
- Kapı kapalıyken gönderim işlevleri `BUSY` ve `sent = 0` döndürür. Uygulama, veriyi okumadan önce `iec104_can_send_data()` ile sorabilir.
- Yayın (`iec104_publish()`): uygulama sıfırlanmış bir `iec104_publish_t` yapısı ve kendi belirlediği yayın kimliğiyle çağırır; yapının alanlarını okumaz ve değiştirmez. Kapı kapalıysa veya pencere dolduysa `PENDING` döner ve sonraki çağrı kaldığı nesneden sürer. Port `END` dönünce `DONE`, port hatası, dizi vermeyen küme, gönderilemeyen tip veya küme sınırının aşılması durumunda `ERROR` döner; iki durumda da yapı sıfırlanır. `DONE`, bütün nesnelerin işlendiğini söyler: kodlanamayan nesne yukarıdaki kuralla atlanır. Ayrı yapılarla yürütülen yayınlar birbirinden bağımsız ilerler ve yayın gönderim kapısını kapatmaz.
- Veri portları (`iec104_get_interrogation_data()`, `iec104_get_publish_data()`) ortak tipleri kullanır: `iec104_data_set_t` ve `iec104_data_status_t`. Bir sorguda veya yayında en fazla `IEC104_MAX_DATA_SET_COUNT` (256) küme istenir; bu sırada `END` dönmeyen port hatalı sayılır. Sınır, hiç `END` dönmeyen veya sürekli boş küme veren portun turu kilitlemesini önler.
- **Açık iş (2026-12-12):** Veri portları aynı küme yeniden istendiğinde nesne sırasının ve sayısının değişmemesini şart koşar. Hat ayarı (`in_use` ve hat IOA'ları) web kaydında oturum açıkken hemen devreye girer (`json_config.c`, `iec104_set_line_config()`). Yarım kalmış bir sorgu veya yayın sırasında hat eklenir ya da çıkarılırsa o gönderimde bir nesne atlanabilir veya yinelenebilir; sonraki gönderim doğrudur. Çözüm, hat ayarının devreye girme zamanının tutarlı hâle getirilmesindedir ve ayrı bir iş olarak ele alınacaktır.
- OA ve CA `iec104_init()` ayarlarından yazılır; uygulama ASDU başlığı doldurmaz.
- `M_EI_NA_1` (tip 70, `COT=4`, IOA 0, COI 0) her TCP oturumunun ilk `STARTED` geçişinde bir kez gönderilir. Gönderilemezse her `poll` turunda aynı N(S) ile yeniden denenir; oturumun açıldığı andan itibaren t1 içinde gönderilemezse oturum `INIT_TIMEOUT` ile kapanır. Aynı bağlantıda STOPDT sonrası STARTDT yeni M_EI göndermez. `LINK_STARTED`, M_EI TX'e kabul edilmese de bildirilir.
- M_EI beklerken kabul edilen sorgunun hiçbir çerçevesi (olumlu `ACT_CON`, veri, `ACT_TERM`) gönderilmez. `handle_c_ic_na_1()` sorguyu yalnız kabul eder; bu çerçeveler `run_interrogation()` içinden çıkar. Reddedilen sorgunun (desteklenmeyen QOI, süren sorgu varken gelen ikinci sorgu) olumsuz `ACT_CON` yanıtı ile tek komut, saat ve test yanıtları yanıt yuvasından gider ve M_EI'yi beklemez.
- Eski motorun sayacı INIT_TIMEOUT süresini ilk STARTDT'den sayar; kütüphane oturumun açıldığı andan sayar. SCADA genellikle ilk çerçeve olarak STARTDT gönderdiği için fark küçüktür.
- Kütüphane tek bağlantıyı ve tek yürütme bağlamını destekler; bağlam dosya kapsamlı tek nesnedir.

## 8. Teşhis ve doğrulama

Kütüphane yalnız `iec104_log.h` içindeki üç makroyla loglar: `IEC104_LOG` akış adımlarını, `IEC104_LOG_WARN` geçersiz girdiyi, `IEC104_LOG_ERR` zaman aşımı gibi oturum hatalarını yazar. Varsayılanda makrolar derlemeden kalkar; argümanları hesaplanmaz. Uygulama include yoluna `iec104_log_config.h` koyup `IEC104_LOG(...)` tanımlayınca loglar açılır (başlık `__has_include` ile aranır; bu operatörü tanımayan derleyicide `IEC104_LOG_CONFIG` derleme tanımı gerekir). Modemde bu başlık `iec104_station/iec104_log_config.h` dosyasıdır ve makroları `CSLOG` ailesine bağlar; konsolda `LOG_MOD_IEC104` altında önce `IEC104 RX`, sonra `IEC104 APCI` ve `IEC104 Oturum` mesajları izlenebilir.

```powershell
cd test
ruby -S ceedling 'test:pattern[iec104]'
```

Çağrı akışı, durum geçişi, zaman sınırı veya port sözleşmesi değiştiğinde ilgili bölüm, diyagram ve değişiklik geçmişi aynı değişiklikte güncellenmelidir. Kaynakta açıklama, kararın gerekçesini veya sıradaki çağrının sorumluluğunu göstermelidir.

### 8.1 lib60870 ile farklar

Karşılaştırma, lib60870’nin IEC 104 sunucu alım yolunu kapsar. GPLv3 referansı yalnız davranış karşılaştırması için kullanılır. Kod aktarımı yapılmaz. Tablodaki COT yanıtları RTU’nun uygulama katmanı kararlarıdır. Yeni alım girişi karar için gerekli başlığı ve çözümleme sonucunu döndürür. Yanıt `iec104_frame_build_asdu()` ile kodlanır. [lib60870 projesi](https://github.com/mz-automation/lib60870) · [Sunucu kaynağı](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c)

| Durum | lib60870 davranışı | RTU davranışı | Gerekçe |
|---|---|---|---|
| `C_IC_NA_1`, `COT=8` (`DEACT`) | `ACT` ve `DEACT` isteklerini sorgu işleyicisine iletir. [Sorgu işleyicisi](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c) | Eski ürün gibi yalnız `ACT` (`COT=6`) kabul edilir. `DEACT`, `COT=45` ile reddedilir. | **Ertelenmiş özellik.** Sorgu iptali, ilgili oturum akışı ve `DEACT_CON` (`COT=9`) yanıtıyla birlikte eklenebilir. |
| Tek nesneli komutta nesne sayısı `> 1` | Bildirilen nesneler için asgari boy sağlanırsa, yerleşik istasyon sorgusu gibi komut yolları ilk nesneyi işler ve kalanlarını yok sayar. [Boy doğrulaması](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs101/cs101_asdu.c#L362-L382) · [Komut yolu](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c) | Komut başlığı sıra denetiminden önce `INVALID_FRAME` ile bağlantıyı kapatır. | Eski ürünün sıkı kontrolü korunur. İkinci komutun sessizce kaybolması önlenir. |
| Komut gövdesinde fazla bayt | ASDU oluşturucu asgari boyu denetler. Nesne çözücüsü kendi alanlarını okur ve sondaki fazla baytları işlemez. [ASDU oluşturucu](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs101/cs101_asdu.c#L362-L382) · [Nesne çözücüleri](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs101/cs101_information_objects.c) | Tam gövde boyu aranır ve fazla bayt varsa komut reddedilir. | Eski ürünün sıkı kontrolü korunur. Örneğin sonuna çöp bayt eklenmiş `C_RP_NA_1` cihazı yeniden başlatmamalıdır. [Eski ürünün boy denetimi](../Application/libiec104/iec104.c) |
| Tipe göre eksik gövde | Sabit boylu tipte asgari gövde eksikse `CS101_ASDU_createFromBufferEx()` `NULL` döndürür. IEC 104 sunucusu `Invalid ASDU` kaydıyla bağlantıyı kapatır. [ASDU oluşturucu](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs101/cs101_asdu.c#L362-L382) · [Bağlantı akışı](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c) | Başlık geçerliyse ve oturum I çerçevesini kabul etmişse, tip katmanı `COT=44` ile olumsuz yanıt verir ve oturum açık kalır. `C_TS_TA_1` için 3.1’deki erken boy denetimi uygulanır. | **Kayıtlı karar `36ca192`.** SCADA reddi görür ve bağlantı açık kalır. [Eski ürünün karar notu](../Application/libiec104/iec104.c) |
| Yanıt gönderilemezse | Kütüphanenin kendi ürettiği olumsuz yanıtlarda (`responseNegative`) gönderim sonucu kullanılmaz; yüksek öncelikli kuyruk doluysa yanıt kaybolur. Uygulamaya açık `sendACT_CON` ve `sendACT_TERM` sonucu `bool` olarak döndürür. [Gönderim yardımcıları](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c) | Eski ürün gibi tek yanıt yuvası (5.1). Dolu yuvaya ikinci yanıt gelirse bağlantı `REPLY_OVERLOAD` ile kapanır. Yanıt `t1` içinde gitmezse `REPLY_TIMEOUT`. | Yanıt sessizce kaybolmaz. SCADA ya yanıtı ya da bağlantı kapanışını görür. |
| `STARTDT_ACT` geldiğinde bekleyen yanıt | `STARTDT_ACT` işlenirken yüksek öncelikli kuyruk temizlenir (`HighPriorityASDUQueue_resetConnectionQueue`); aktarım durmadan önce gönderilemeyen yanıtlar kaybolur. [STARTDT akışı](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c) | Eski ürün gibi yanıt yuvada kalır ve `STARTDT_CON` sonrasında gönderilir. `t1` aktarım durmuşken de işler. | Referans daha gevşek: komut onayı sessizce kaybolur ve SCADA komutun sonucunu öğrenemez. Eski ürünün davranışı korunur. |
| `C_SC_NA_1` ve SBO | Tek komut genel ASDU işleyicisine düşer; SBO, değer eşleşmesi ve röle çıkışı uygulamaya bırakılır. [Komut yönlendirmesi](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c#L2484-L2496) · [Komut yöntemleri](https://github.com/mz-automation/lib60870/blob/master/user_guide.adoc#command-procedures) | SBO ayarına göre doğrudan execute veya select-before-operate (3.5). Eski ürünün seçim, tüketim ve QU kuralları korunur. | Referansta eski üründe olmayan bir `C_SC_NA_1` davranışı yoktur. SBO ayarına uyum, kılavuzdaki ayar tanımından gelir. |
| `C_SC_NA_1`, `COT=8` (`DEACT`) | Uygulamaya bırakılır. | `COT=45` ile reddedilir. | **Ertelenmiş özellik.** Seçim iptali gerekirse `DEACT_CON` ile birlikte eklenebilir. |
| Başlatma sonu (`M_EI_NA_1`) | Kütüphane M_EI'yi kendiliğinden göndermez; uygulama ASDU'yu düşük öncelikli kuyruğa koyar, COI'yi ve zamanı uygulama seçer. M_EI'yi kuyruğun başında öne alan özel yol yalnız IEC 62351-5 güvenli uç bloğunda çalışır. Başlatma zaman aşımı yoktur. [Gönderim yolu](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c#L3179-L3195) | Eski ürün gibi her TCP oturumunun ilk STARTDT'sinde COI=0 ile gönderilir; gönderilemezse `INIT_TIMEOUT` (7.1). | Eski ürünün davranışı korunur. Standart M_EI'yi istasyon başlatıldıktan sonra bir kez ve uzaktan resette COI=2 ile ister; COI=2 için reset nedeninin yeniden başlatmadan sonra hatırlanması gerekir, bu ayrı bir iştir. |
| İzleme ASDU'sunda SQ ve zaman | `M_SP_NA_1` ve `M_SP_TB_1` nesnelerini SQ'ya göre yazar; SQ=1'de yalnız ilk IOA yazılır, zamanlı tipte her noktanın zamanı ayrı taşınır. Zaman alanlarını kodlarken denetlemez. [Bilgi nesnesi kodlayıcıları](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs101/cs101_information_objects.c) | SQ=1 kodlaması eklendi (eski ürün yalnız SQ=0 gönderiyordu). Hatalı takvim alanı ve kalite alt bitleri reddedilir. | Referanstaki SQ=1 desteği alınır; alan denetiminde sıkı davranış korunur. |
| `C_TS_TA_1` ret sırası | Genel adresi ilk CA filtresinden geçirir; hatalı COT'u `handleASDU()` içindeki erken denetimde `45` ile reddeder. Tip işleyicisinde IOA'yı COT'tan önce denetler. [Erken COT denetimi](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c) | Eski ürünün ortak sırası korunur: `CA=65535` ve hatalı COT birlikte gelirse `46` döner. CA geçerliyken COT ve IOA birlikte hatalıysa iki uygulama da `45` döner. | Eski ürünün sırası korunur. |
| `C_CS_NA_1` geçersiz zaman | Zamanı doğrulamadan `clockSyncHandler` işlevine verir. [Saat senkronu işleyicisi](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c) | IV=1 veya hatalı takvim alanında port çağrılmaz, olumsuz `ACT_CON` gider. | Eski ürünün sıkı denetimi korunur. |
| `C_RP_NA_1` IOA | `IOA != 0` için `47` gönderir. | IOA'yı uygulama portu kabul eder (üründe IOA 0 veya `ioa_modem_reset`); başka IOA olumsuz `ACT_CON` alır. | Eski ürünün ürüne özgü reset IOA'sı ve yanıtı korunur. |
| `C_RP_NA_1` QRP | QRP'yi `resetProcessHandler` ile uygulamaya verir. | Kütüphane yalnız QRP=1'i kabul eder; diğerleri olumsuz `ACT_CON` alır. Reset uygulamaya `RESET_CONFIRMED` olayıyla bildirilir. | Eski ürünle aynı; QRP=2 olay arşivini korumak için desteklenmez. |
| `C_CS_NA_1` yanıttaki zaman | İşleyici zamanı değiştirebilir; olumlu yanıt değiştirilmiş zamanı taşır. | **Ertelendi:** yanıt istekteki gövdeyi aynen taşır (eski ürünle aynı), port `const` zaman alır. Üründe bu ihtiyaç yok; her yanıtta yeniden kodlama ayrılmış bitleri değiştirebilir. | Gerekirse ayrı API kararı olarak ele alınır. |
| Uyumlu davranışlar | `N(S)` / `N(R)` hatası ve aktarım başlamadan gelen I çerçevesi bağlantıyı kapatır. Bilinmeyen tip `COT=44`, bilinmeyen CA `COT=46`, genel sorguda `IOA != 0` ise `COT=47` ile reddedilir. [Sunucu kaynağı](https://github.com/mz-automation/lib60870/blob/master/lib60870-C/src/iec60870/cs104/cs104_slave.c) | Aynı kapanış kuralları ve COT kararları geçerlidir. | Mevcut sıra, aktarım durumu ve adres denetimleri korunur. [Oturum kodu](iec104_session.c) · [Eski ürünün COT kararları](../Application/libiec104/iec104.c) |

**Sonraki adımlar için kurallar:**

- Her davranış önerisi hem eski ürün koduyla hem lib60870 ile karşılaştırılmalıdır. Eski üründe bulunmayan referans davranışı, uygulama kararı verilmeden önce öneriye eklenmelidir.
- Referans daha gevşekse eski ürünün sıkı denetimi korunmalı ve fark, gerekçesiyle bu tabloya yazılmalıdır.
- Referans davranışı kayıtlı kullanıcı kararıyla çelişirse uygulamadan önce kullanıcıya sorulmalıdır.

## 9. Değişiklik geçmişi

| Tarih | Sürüm | Etkilenen bölüm |
|---|---|---|
| 2026-12-10 | 0.1 | İlk akış rehberi. RX, APCI, oturum, sıra numaraları ve `t1`/`t2`. |
| 2026-12-10 | 0.2 | Yazılım tasarımı, blok ve zaman diyagramları, TCP açılışı ve `t3` bağlantı testi. |
| 2026-12-10 | 0.3 | Gönderim ve alım onayı alanlarının, ilk alım zamanının ve `TESTFR_ACT` işlevinin adları güncellendi. |
| 2026-12-10 | 0.4 | ASDU başlık çözümlemesi ve APCI’den oturum kabulüne kadar çağrı sırası eklendi. |
| 2026-12-10 | 0.5 | İstasyon sorgusunun IOA ve QOI çözümlemesi ile oturum sonrası çağrı sırası eklendi. |
| 2026-12-10 | 0.6 | `M_SP_NA_1` için iki SQ biçiminde çok nesneli çözümleme akışı eklendi. |
| 2026-12-10 | 0.7 | `M_SP_TB_1` için SIQ, CP56Time2a ve zaman geçerliği akışı eklendi. |
| 2026-12-10 | 0.8 | Tek kapanış durumu, kapanış nedenleri ve oturum öncesi komut başlığı denetimi eklendi. |
| 2026-12-10 | 0.9 | Çağrı başına tek APDU işleyen RTU alım girişi, tek komut çözümlemesi ve açılışta alım ayarı denetimi eklendi. |
| 2026-12-10 | 0.10 | Kapalı oturumda kalan baytları atma, çağıran döngüsü ve istasyon sorgusunda `SQ=1` kabulü eklendi. |
| 2026-12-10 | 0.11 | lib60870 davranış farkları, kayıtlı kararlar ve sonraki adımların karşılaştırma kuralları eklendi. |
| 2026-12-10 | 0.12 | Oturum ayarları ayrı yapılandırma tipine alındı ve açılışta denetlenir. Açılmamış oturum `CLOSED` sayılır. APCI ve ASDU başlığı `iec104_frame` modülünde birleşti. Kullanılmayan RX port işlevi kaldırıldı. |
| 2026-12-10 | 0.13 | RX bayt birleştirmesi ve alım akışı tek `iec104_rx` modülünde birleşti. Bayt birleştirme `static receive_frame()` adımı oldu, tek giriş noktası `iec104_process_rx_data()`. |
| 2026-12-10 | 0.14 | İsim ve biçim adımı: giriş `iec104_rx_process()`, çerçeve çözücüleri `iec104_frame_parse_*`, nesne çözücüleri `iec104_asdu_parse_*`, oturum sonucu `iec104_session_result_t`. İstasyon sorgusu ve tek komut `iec104_asdu_command` modülünde birleşti; komut durumları `OK`, `INVALID_ARGUMENT`, `INVALID_LENGTH`, `INVALID_IOA` oldu. IOA okuması `iec104_frame.h` içinde ortak. Test dosyaları modüllere göre birleşti. Oturum yardımcıları ve alanları ne yaptıklarını söyleyen adlar aldı (`update_sequence_numbers`, `close_if_t1_expired`, `should_send_*_con`, `oldest_unacked_sequence` ...). |
| 2026-12-10 | 0.15 | Gönderim A adımı: `iec104_frame_cot_t` COT değerleri ve `iec104_frame_build_asdu()` yanıt ASDU kodlayıcısı eklendi. Çağıranın ret sırası altı adım olarak yazıldı. lib60870 tablosuna yanıt gönderim sonucu satırı eklendi. |
| 2026-12-10 | 0.16 | Gönderim B adımı: oturuma tek komut yanıtı yuvası ve `iec104_session_send_reply()` eklendi (5.1). `ACT_CON` sonrası `ACT_TERM` devri, dolu yuva için `REPLY_OVERLOAD`, yuva süresi için `REPLY_TIMEOUT`. Alım girişi dolu yuvayla gelen I komutunu uygulamaya vermez. COT bayt düzeni sabitleri `iec104_frame.h` içinde public oldu. lib60870 tablosuna `STARTDT` satırı eklendi. |
| 2026-12-10 | 0.17 | Tek komut adımı: `iec104_control` modülü ret sırasını, QU, SBO (ayara göre, IOA'ya göre iki yerlik tablo) ve uygulama çağrısını tek akışta uygular (3.5). Süresi dolan seçimler her alım sonucunda silinir. Porta `iec104_is_c_sc_na_1_supported()` ve `iec104_execute_c_sc_na_1()` eklendi; IOA'nın neye karşılık geldiğine uygulama karar verir. Alım sonucu çözülen APCI'yi taşır. lib60870 tablosuna `C_SC_NA_1` satırları eklendi. |
| 2026-12-11 | 0.18 | İzleme kodlayıcıları: `iec104_asdu_build_single_points()` ve `iec104_asdu_build_timed_single_points()` eklendi (3.6). SQ=1 desteği, sabit geçersiz zaman etiketi, ortak CP56Time2a doğrulaması. COT enum'una `SPONTANEOUS` (3) ve `INTERROGATED_STATION` (20) eklendi. |
| 2026-12-11 | 0.19 | Kontrol katmanında ret zinciri tip bazında `switch` ile düzenlendi; davranış ve yanıt baytları değişmedi. Alım sonucundaki `asdu_kind` yerine Type ID taşıyan `asdu_type` geldi. `iec104_asdu_type_t` eski ürünün `iec104_data_types.h` listesinden alındı ve `iec104_command_type_t` ile `M_SP_*_TYPE_ID` sabitlerinin yerini aldı. `NONE` tel aralığının dışında (256) tutulur; böylece telden gelen Type ID 0 da `COT=44` alır. Fonksiyon uzunluk sınırı 150 satıra çıkarıldı. İşaretçilerde `_ptr` soneki kullanılabilir (CS-7.1 revizyonu): alımda `data_ptr`, tek nokta çözücülerinde `payload_ptr`. |
| 2026-12-11 | 0.20 | `C_TS_TA_1` eklendi (3.7): `iec104_asdu_parse_test_command()`, alım sonucunda `test_command` üyesi ve kontrolde ortak ret sırasından sonra istekteki gövdeyi aynen döndüren olumlu `ACT_CON`. lib60870 ile genel adres ve COT sırası farkı tabloya yazıldı. |
| 2026-12-11 | 0.21 | `C_CS_NA_1` eklendi (3.8): `iec104_asdu_parse_clock_sync()`, alım sonucunda `clock_sync` üyesi, `iec104_set_clock()` portu ve P/N sonucu. Geçersiz zamanda port çağrılmaz. CP56Time2a tipi ve işlevleri çerçeve modülüne taşındı. Yanıttaki zamanın uygulamaca değiştirilmesi ertelendi. `iec104_get_time_ms()` adı `iec104_get_uptime_ms()` oldu; RTC'den tarih-saat okuyan `iec104_get_clock()` portu eklendi. |
| 2026-12-11 | 0.22 | Tur kuralı (6): t1 kararı turda bir kez, `handle_apci` veya `poll` girişinde verilir. `poll` gövdesinden t1 kararı vermeyen `iec104_session_send_pending()` ayrıldı; RX bunu çağırır. `send_asdu` ve `send_reply` t1 denetimini bıraktı. Süre tur içinde dolarsa komut yanıtı tamamlanır ve oturum sonraki turda kapanır. Oturum alım ile kontrol arasında kapandıysa kontrol `IGNORED` döner. |
| 2026-12-11 | 0.23 | `C_RP_NA_1` eklendi (3.9): `iec104_asdu_parse_reset_process()`, alım sonucunda `reset_process` üyesi, kontrolde `reset_ioa` ayarı ve `RESET_REQUEST` sonucu. Reset, uygulama çağrı sırasıyla olumlu `ACT_CON` TX'e kabul edildikten sonra başlatılır. `IEC104_IOA_MAX` ortak sabite taşındı. Reset beklerken `iec104_session_send_reply()` işlevinin başka yoldan çağrılmaması entegrasyon kuralıdır. |
| 2026-12-11 | 0.24 | Çalışma anında SBO ayarı için `iec104_control_set_sbo()` eklendi (3.5). Çağrı komutları işleyen bağlamdan yapılır; entegrasyonda bekleyen yapılandırma akışına bağlanır (7). |
| 2026-12-11 | 0.25 | Genel ve grup sorgusu (3.10): sıra kütüphanede (`CONFIRM`, `DATA`, `TERMINATE`), veri `iec104_build_interrogation_asdu()` portundan. QOI değerleri `iec104_frame_qoi_t` ile tanımlandı; sorgu `index`'i `size_t` ve taşmada olumsuz `ACT_TERM`; grup desteğine `iec104_is_interrogation_supported()` karar verir. `INTERROGATION_REQUEST` yerine `INTERROGATION_STARTED`; `iec104_control_poll()` ve `iec104_control_is_interrogation_active()` eklendi. `STOPDT_ACT` ve SBO değişikliği yalnız seçimleri temizler. |
| 2026-12-11 | 0.26 | Alım sonucu gövdeyi taşımaz; kontrol gövdeyi tipine göre çözer, `is_ioa_supported()` kalktı, tek komutun IOA sorgusu `handle_single_command()` ilk adımı oldu, `C_CS_NA_1` ve `C_RP_NA_1` gövdeleri `handle_*` işlevlerine taşındı. `iec104_frame_write_ioa()` çekirdeğe alındı. Eski koddan yeni karşılıklara tablosu (1.1) eklendi. |
| 2026-12-11 | 0.27 | Ürün adaptörü iskeleti (7.1): eski `iec104.h` adları yeni kütüphane üzerinde, kök `iec104_adapter/` dizininde. Eski başlıkla aynı dosyada derlenebilmesi için `IEC104_START_BYTE` adı `IEC104_FRAME_START_BYTE` oldu. |
| 2026-12-11 | 0.28 | Başlatma sonu (7.1): adaptör `M_EI_NA_1`'i her TCP oturumunun ilk STARTDT'sinde gönderir, gönderilemezse yeniden dener ve t1 sonunda `INIT_TIMEOUT` ile kapatır. Kütüphaneye `IEC104_FRAME_COT_INITIALIZED` eklendi. lib60870 tablosuna M_EI satırı eklendi. |
| 2026-12-11 | 0.29 | Port API'si: komut portlarının adı Type ID'yi taşır (`iec104_is_c_sc_na_1_supported()`, `iec104_execute_c_sc_na_1()`); ileride eklenecek komut tipleri kendi port işlevlerini alır. Sorgu verisi portu `iec104_interrogation_request_t` (`qoi`, `asdu_index`, `response_header`) alır; QOI artık COT alanında örtük taşınmaz. Davranış değişmedi. |
| 2026-12-11 | 0.30 | `M_ME_TF_1` kodlayıcısı (3.6, yeni `iec104_asdu_measured_value` modülü). 7.1'de eski motorun `INIT_TIMEOUT` sayacının ilk STARTDT'den başladığı düzeltildi. |
| 2026-12-11 | 0.31 | Ürün adaptörü `iec104_station` olarak yeniden adlandırıldı (kök `iec104_station/`, 7.1): modül kontrollü istasyonun gönderdiği veriyi ve komutlarını ürüne bağlar; `iec104_application` adı üründe kullanılıyor. Public işlev adları ve davranış değişmedi. |
| 2026-12-11 | 0.32 | IOA çakışma denetimi IOA başına soruya çevrildi (`is_ioa_used`, `is_relay_or_din_ioa_used`, 7.1); kalıcı arıza bloğu kendi uzunluğuyla hesaplanır. Denetimin neden komut anında yapıldığı yazıldı. Eski kuraldan tek fark: tabanı 0 olan arıza bloğu her hatta kullanılmıyor sayılır; eski kod bunu yalnız hat 0'da atlıyor, hat 1'de 180..359 aralığını kullanılıyor sayıyordu. Web kullanılan hatta 0 tabanı reddeder; fark yalnız web doğrulamasından geçmemiş kayıtlı ayarda (ör. bozuk NVRAM) görülür. |
| 2026-12-11 | 0.33 | Eski API'de iki ad değişti: `iec104_apply_config` → `iec104_set_config`, `iec104_apply_local_io` → `iec104_set_io_map` (eski motor, `iec104.h`, `iec104_process.c` ve istasyon modülünde birlikte). İstasyon modülünün iç adları: `handle_session_changes`, `handle_reset_request`, `build_session_config`, `map_close_reason`. Davranış değişmedi. |
| 2026-12-11 | 0.34 | Kendiliğinden gönderimlerin ortak kapısı ve batarya uyarısı (7.1): eski motorun koşulları ve tetik kuralı, gönderim bağlantı durumu işlendikten sonra. |
| 2026-12-11 | 0.35 | Kütüphane girişi (`iec104_1.c`, 7.2): çağrı sırası, M_EI, gönderim kapısı ve reset onayı istasyon modülünden kütüphaneye taşındı; dizi alan `iec104_send_m_sp_na_1()`, `iec104_send_m_sp_tb_1()` ve `iec104_send_m_me_tf_1()` eklendi. Porta `iec104_handle_event()` eklendi. Sorgu kabulü artık çerçeve göndermez; kabul edilen sorgunun çerçeveleri (olumlu `ACT_CON` dahil) M_EI kapısından geçer. IOA'sı 0 bırakılmış röle IOA=0 komutuyla sürülmez. Oturum kapanış nedenlerine `INIT_TIMEOUT` eklendi. |
| 2026-12-11 | 0.36 | Alım, kontrol ve komut çözücü modülleri kütüphane girişinde (`iec104_1.c`) birleşti; `iec104_rx`, `iec104_control` ve `iec104_asdu_command` dosyaları kalktı. Bir komutun yolu tek dosyada okunur: `assemble_apdu()`, `process_apdu()`, `handle_command()` ve Type ID adını taşıyan işleyiciler (`handle_c_sc_na_1` gibi). `iec104_reset_1()` adı `iec104_close()` oldu, `iec104_set_sbo()` girişe eklendi. Alım sonucu ve kontrol sonucu yapıları kalktı; uygulama durumu olaylardan ve `iec104_get_close_reason_1()` ile okur. Hattaki baytlar değişmedi. Testler `test_iec104_1_receive.c` ve `test_iec104_1_command.c` dosyalarına taşındı. |
| 2026-12-11 | 0.37 | Kodlayıcılar tek modülde (`iec104_asdu_builder`) birleşti; işlev ve nesne tipi adları Type ID'yi taşır (`iec104_asdu_build_m_sp_na_1()`, `iec104_m_sp_na_1_t` gibi). Kullanılmayan `M_SP_NA_1` ve `M_SP_TB_1` çözücüleri kaldırıldı (3.3, 3.4). `iec104_send_frame()` portundan ve oturum ayarından taşıma bağlamı parametresi kaldırıldı; kütüphane tek bağlantıyı destekler. Hattaki baytlar değişmedi. |
| 2026-12-11 | 0.38 | Sorgu verisi portu `iec104_get_interrogation_data(qoi, data_index, &data)` oldu: uygulama yalnız tipi ve nesne dizisini seçer; başlığı kütüphane yazar, diziyi kodlar ve böler (3.10). Sorgu durumuna küme içi `offset` eklendi; `SIZE_MAX` indeks koruması kaldırıldı. Gönderim işlevleri ve sorgu ortak `send_data()` döngüsünü kullanır. Kodlanamayan nesne loglanır ve atlanır; gönderim işlevlerinin dönüşü işlenen nesne sayısıdır (7.2, kullanıcı kararı). |
| 2026-12-11 | 0.39 | Sorgu verisi istasyon modülüne bağlandı (3.10): QOI 20, 21 ve 22 desteklenir; veri kümeleri eski motorun sırasıyla ürün callback'lerinden okunur. `M_ME_NC_1` kodlayıcısı eklendi (3.6). Boş veri kümesi (`object_count = 0`) hata sayılmaz, atlanır. QOI 23 ve 24 arıza kayıtlarıyla birlikte bağlanacak. |
| 2026-12-11 | 0.40 | İstasyon modülüne periyodik yayın ile `iec104_send_din_states()` ve `iec104_send_rf_communication_states()` eklendi (7.1). Veri kümesi doldurma işlevleri sorgu, periyodik yayın ve kendiliğinden gönderimde ortaktır. `M_DP_TB_1` ürün tarafından çağrılmadığı için eklenmedi. |
| 2026-12-11 | 0.41 | Periyodik yayın sayacı bağlantının ilk STARTDT'sine bağlandı (7.1); önceki sürümde bağlantı yokken de sayıyordu. |
| 2026-12-11 | 0.42 | Kalıcı kayıtların SCADA onayına bağlı teslimi eklendi (7.1): oturumda tek onay işareti (`iec104_session_track_ack()`), kütüphanede `iec104_track_ack()` ve `iec104_is_tracked_ack_received()`, istasyon modülünde dört kayıt türü ve atlama yolu. |
| 2026-12-11 | 0.43 | Arıza kaydı sorguları (QOI 23 ve 24) sorgu portuna bağlandı (3.10, 7.1). Gerçeklenmeyen eski API işlevleri listelendi. |
| 2026-12-11 | 0.44 | `iec104_event_ack_pending()` gönderim kapısı geçici olarak kapalıyken de `true` döner; replay sorgu boyunca hata saymadan bekler (7.1). |
| 2026-12-11 | 0.45 | Genel gönderim döngüsü (`send_data()`, tip numarası ve boyut tablosu) kaldırıldı; `iec104_1.c` içinde her tip kendi gönderim işlevine sahiptir (`send_m_sp_na_1()`, `send_m_sp_tb_1()`, `send_m_me_nc_1()`, `send_m_me_tf_1()`). Davranış ve hattaki baytlar değişmedi. |
| 2026-12-12 | 0.46 | Paketleme düzeninin geçici karar olduğu ve GSM/SCADA testlerinden sonra eski düzene dönülebileceği not edildi (3.10). Bozuk zaman etiketinin IV=1 ile gönderilmesi onaylandı. |
| 2026-12-12 | 0.47 | Yeni yığın firmware derlemesine alındı; eski motor ve şablon port dosyası dışlandı, ürünün grup 3 ve 4 sorgu süreçleri kaldırıldı (7.1). Gerçek replay süreciyle K=1 senaryosu host testine eklendi. |
| 2026-12-12 | 0.48 | Grup 2 sorgusu (QOI 22) eski motor gibi akım kümesini göndermez; cihaz testinde görülen fark düzeltildi (3.10). Yeni veri türü ekleme adımları ayrı rehbere alındı: `YENI_VERI_TURU_EKLEME.md`. |
| 2026-12-12 | 0.49 | Test master'ının tip ve iletim nedeni itirazları (`INVALID_COT`, `MISMATCHED_TYPE_ID`) açık risk olarak not edildi; SCADA testinde bakılacak maddeler yazıldı (3.10). |
| 2026-12-12 | 0.50 | Uygulama arayüzü sadeleştirildi (7.2): `iec104_is_type_supported()` ile komut tipi desteğini uygulama bildirir, desteklenmeyen tip COT 44 alır. Reset kabulü `iec104_is_c_rp_na_1_supported()` portuna taşındı; `reset_ioa` ayarı kaldırıldı. `iec104_port.c` isteğe bağlı portların zayıf (weak) varsayılanlarını verir ve firmware'de derlenir; taşıma ve süre sayacı portları zorunludur. İstasyon modülünde saat ayarı tel biçimine geri çevrilmeden doğrudan RTC alanlarına yazılır. Kayıt teslimi, onay izleme ve periyodik yayın değişmedi. |
| 2026-12-12 | 0.51 | İstasyon modülü ürün verisini servislerden doğrudan okur: `iec104_io_t` içindeki sekiz veri ve komut callback'i kullanılmaz, `iec104_process.c` içindeki okuma işlevleri kaldırıldı. Kalite ve zaman kuralları `fill_currents()` ve `read_state()` içindedir ve eski okuma işlevleriyle aynıdır. Servislere geçen süre `bsp_get_tick()` ile verilir; bu sayaç `HAL_GetTick()` ile aynı TIM17 kesmesinde artar. Callback'in `NULL` olabildiği durumlar (açma başarısız ailesinin atlanması, DIN'in gönderilmemesi) üründe hiç oluşmadığı için kalktı. Protokol davranışı, periyodik yayın, onay izleme ve kayıt teslimi değişmedi. |
| 2026-12-12 | 0.52 | Eski motor (`Application/libiec104/iec104.c/.h`) ve ona özgü testler kaldırıldı. İstasyon modülü kendi arayüzünü tanımlar (`iec104_station.h`, `iec104_station_` öneki); DIN ve RF gönderiminden COT parametresi kalktı, `on_ack` `on_done`, onay bekleme sorgusu `iec104_station_is_replay_blocked()` oldu. Kütüphane dosyası `iec104.c/.h`, girişler `iec104_init`, `iec104_receive`, `iec104_poll`, ayar tipi `iec104_protocol_config_t` oldu. Protokol davranışı değişmedi (7.1, 7.2). |
| 2026-12-12 | 0.53 | Periyodik yayın ve RF durumu gönderimi `iec104_publish()` ile yürütülür: aileleri `iec104_get_publish_data()` portu verir, kaldığı yeri kütüphane `iec104_publish_t` yapısında yönetir; yapıyı istasyon saklar. İstasyondaki gönderim imleçleri (`send_cursor_t`, `send_currents()`, `send_states()`) kaldırıldı. Veri portu tipleri `iec104_data_set_t` ve `iec104_data_status_t` adını aldı. Sorgu ve yayın için `IEC104_MAX_DATA_SET_COUNT` küme sınırı eklendi. Gönderim kapısı, öncelikler, onay izleme, replay ve tel çıktısı değişmedi. Oturum açıkken hat ayarı değişikliği açık iş olarak kaydedildi (7.2). |
| 2026-12-12 | 0.54 | `iec104_station_set_io_map()` 24 biti aşan röle veya DIN IOA'sı taşıyan haritayı reddeder ve önceki haritayı korur; `iec104_process.c` reddi hata loguyla bildirir. Neden: kodlanamayan DIN IOA'sıyla kalıcı kayıt çerçeve çıkmadan kabul ediliyor ve bekleyen başka bir çerçevenin onayıyla tüketiliyordu (host testiyle kanıtlandı; web ayarı IOA'yı zaten 24 bitle sınırladığı için normal yapılandırmadan ulaşılmıyordu). `send_data_set()` boş küme ve dizi denetimini üstlendi; yayın için dört sınır testi eklendi. |
| 2026-12-12 | 0.55 | İstasyon röle ve DIN haritası boş başlar; varsayılan adreslerin sahibi NVRAM'dir. IOA'sı 0 olan röle ve DIN kullanılmaz, DIN kaydı `RECORD_WAIT` ile bekler (kullanıcı kararı: açılışta geçersiz haritada varsayılan adreslerle röle komutu kabul edilmez). `iec104_station_set_sbo()` eklendi: SBO ve select süresi oturum açıkken hemen uygulanır, diğer ayarların zamanı değişmedi. Komut tipi kuralları `get_command_rule()` içinde toplandı; ret sırası ve `C_DC_NA_1` davranışı aynı. `iec104_asdu_header_result_t` adı `iec104_asdu_header_t` oldu. |
| 2026-12-12 | 0.56 | Arıza, alarm ve alarm onayı kayıtlarını IEC 104'e yalnız replay süreci gönderir; üreticiler kaydı ekleyip `iec104_replay_notify()` çağırır (7.1). Arıza ve alarm kaydı da gönderilmemiş aralığı yazımdan önce NVRAM'de ayırır. Olay günlüğünde Flash okuma hatası hata olarak döner; aralık ve imleç korunur. Tek kullanıcısı kalan `iec104_tx_sem` ve `iec104_application_init()` kaldırılmıştır. DIN değişiminin doğrudan gönderimi korunmuştur. |
| 2026-12-12 | 0.57 | Gönderim işlevleri `iec104_send_result_t` (`status`, `sent`) döndürür: `sent` yalnız TX'e verilen nesneleri sayar, genel gönderim kodlanamayan nesnede `INVALID` ile durur; sorgu ve yayın atlayıp sürdürür (7.2). Önceki sözleşmede kodlanamayan kayıt gönderilmiş sayılıyor ve onay izlemesi hemen "alındı" dönüyordu. `iec104_send_m_me_nc_1()` dışa açıldı. Log bağımlılığı `iec104_log.h` ile kütüphaneye alındı; varsayılanda loglar derlemeden kalkar (8). `iec104/examples/` altına modemsiz derlenen `minimal.c` ve `application.c` eklendi; `test/integration/iec104_examples` ikisini derler ve çalıştırır. Nesne sayısı 0 olan gönderim bağlantı durumuna bakılmadan `OK` döner. İstasyonun `INVALID` davranışı ve erişilebilirliği 7.1 tablosuna yazıldı. |
