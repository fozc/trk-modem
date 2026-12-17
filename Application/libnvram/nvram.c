/*
 * nvram.c
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Bir ayar yapisini iki kopya (A/B) olarak saklar. Kayit bicimi:
 * 16 bayt baslik + veri + CRC-32 + sifir dolgu + commit alani. Commit,
 * baslik, veri ve CRC geri okunup dogrulandiktan sonra en son yazilir.
 * Butun cok baytli alanlar little-endian'dir.
 */

#include "nvram.h"

#include "crc32.h"

#include <string.h>

/* Kayit bicimi sabitleri. */
#define NVRAM_MAGIC           UINT32_C(0x4D52564E)
#define NVRAM_COMMIT_VALUE    UINT32_C(0x5AA5C33C)
#define HEADER_LEN            16U
#define CRC_LEN               4U
#define MIN_COMMIT_LEN        4U
#define MAX_WRITE_ALIGN       16U
#define CHUNK_SIZE            32U
#define ERASED_BYTE           0xFFU
#define SEQUENCE_HALF_RANGE   UINT32_C(0x80000000)

/* Baslik alanlarinin ofsetleri. */
#define MAGIC_OFFSET          0U
#define BLOCK_ID_OFFSET       4U
#define VERSION_OFFSET        6U
#define DATA_LEN_OFFSET       8U
#define SEQUENCE_OFFSET       12U

#define SLOT_COUNT            2U

_Static_assert((CHUNK_SIZE % MAX_WRITE_ALIGN) == 0U, "Parca boyutu her yazma biriminin kati olmali");
_Static_assert((HEADER_LEN % MAX_WRITE_ALIGN) == 0U, "Baslik her yazma biriminin kati olmali");
_Static_assert(NVRAM_MAX_OVERHEAD == (HEADER_LEN + CRC_LEN + (MAX_WRITE_ALIGN - 1U) + MAX_WRITE_ALIGN),
               "NVRAM_MAX_OVERHEAD kayit bicimiyle uyusmali");

typedef enum
{
    SLOT_UNREADABLE = 0,
    SLOT_EMPTY,
    SLOT_INVALID,
    SLOT_COMMITTED
} slot_state_t;

typedef struct
{
    slot_state_t    state;
    uint16_t        version;
    uint32_t        data_len;
    uint32_t        sequence;
    uint32_t        crc;
} slot_info_t;

typedef enum
{
    WRITE_OK = 0,
    WRITE_FAILED,
    WRITE_UNCERTAIN
} write_status_t;

/* Flash'a yazilan akis: baslik + veri + CRC + sifir dolgu; sonu commit ofsetidir. */
typedef struct
{
    uint8_t         header[HEADER_LEN];
    const uint8_t  *data;
    uint32_t        data_len;
    uint8_t         crc[CRC_LEN];
    uint32_t        stream_len;
} record_t;

/* Kayit bicimi little-endian'dir ve islemcinin bayt sirasiyla yazilir.
 * Bayt sirasini bildiren derleyicide big-endian hedef reddedilir. */
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) && (__BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__)
#error "libnvram little-endian islemci gerektirir"
#endif

/* memcpy hizalanmamis tampona da guvenle yazar ve okur. */
static void write_uint16_little_endian(uint8_t *bytes, uint16_t value)
{
    (void)memcpy(bytes, &value, sizeof(value));
}

static void write_uint32_little_endian(uint8_t *bytes, uint32_t value)
{
    (void)memcpy(bytes, &value, sizeof(value));
}

static uint16_t read_uint16_little_endian(const uint8_t *bytes)
{
    uint16_t value;

    (void)memcpy(&value, bytes, sizeof(value));

    return value;
}

static uint32_t read_uint32_little_endian(const uint8_t *bytes)
{
    uint32_t value;

    (void)memcpy(&value, bytes, sizeof(value));

    return value;
}

/* Cagiran, value + align degerinin tasmadigini garanti eder. */
static uint32_t align_up(uint32_t value, uint32_t align)
{
    return ((value + align - 1U) / align) * align;
}

static uint32_t commit_offset(uint32_t data_len, uint32_t write_align)
{
    return align_up(HEADER_LEN + data_len + CRC_LEN, write_align);
}

static uint32_t commit_len(uint32_t write_align)
{
    return (write_align > MIN_COMMIT_LEN) ? write_align : MIN_COMMIT_LEN;
}

static uint32_t slot_addr(const nvram_t *block, size_t slot)
{
    return block->flash_addr + ((uint32_t)slot * block->slot_size);
}

/* Sarmaya dayanikli: fark yarim araliktan kucukse first daha yenidir. */
static bool is_newer(uint32_t first, uint32_t second)
{
    const uint32_t diff = first - second;

    return (diff != 0U) && (diff < SEQUENCE_HALF_RANGE);
}

/* 1, 2, 4, 8 veya 16: ikinin kuvveti ve en fazla MAX_WRITE_ALIGN. */
static bool is_write_align_supported(uint32_t write_align)
{
    return (write_align != 0U) && (write_align <= MAX_WRITE_ALIGN) && ((write_align & (write_align - 1U)) == 0U);
}

static bool is_config_valid(const nvram_t *block)
{
    const nvram_port_t *port = block->port;

    if ((port == NULL) || (port->read == NULL) || (port->program == NULL) || (port->erase == NULL)) {
        return false;
    }

    if ((block->data == NULL) || (block->defaults == NULL) || (block->data == block->defaults) ||
        (block->size == 0U) || (block->id == 0U))
    {
        return false;
    }

    const uint32_t write_align = port->write_align;

    if (!is_write_align_supported(write_align) || (port->erase_size == 0U) ||
        ((port->erase_size % write_align) != 0U) || (port->program_size == 0U) ||
        ((port->program_size % write_align) != 0U))
    {
        return false;
    }

    if ((block->slot_size == 0U) || ((block->slot_size % port->erase_size) != 0U) ||
        ((block->flash_addr % port->erase_size) != 0U))
    {
        return false;
    }

    /* 64 bit hesap: bolge ve kayit boyutu 32 bit adres alanini tasmamalidir. */
    const uint64_t region_end  = (uint64_t)block->flash_addr + ((uint64_t)block->slot_size * SLOT_COUNT);
    const uint64_t record_size = (uint64_t)block->size + NVRAM_MAX_OVERHEAD;

    return (region_end <= ((uint64_t)UINT32_MAX + 1U)) && (record_size <= block->slot_size);
}

static uint32_t calc_crc(const uint8_t *header, const void *data, uint32_t data_len)
{
    crc32_t crc = crc32_init();

    crc = crc32_update(crc, header, HEADER_LEN);
    crc = crc32_update(crc, data, data_len);
    crc = crc32_finalize(crc);

    /* Guvenli: CRC-32 sonucu 32 bite sigar; crc32_t daha genis olabilir. */
    return (uint32_t)crc;
}

static void build_header(const nvram_t *block, uint32_t sequence, uint8_t *header)
{
    write_uint32_little_endian(&header[MAGIC_OFFSET], NVRAM_MAGIC);
    write_uint16_little_endian(&header[BLOCK_ID_OFFSET], block->id);
    write_uint16_little_endian(&header[VERSION_OFFSET], block->version);
    write_uint32_little_endian(&header[DATA_LEN_OFFSET], block->size);
    write_uint32_little_endian(&header[SEQUENCE_OFFSET], sequence);
}

static void build_record(const nvram_t *block, const void *data, uint32_t sequence, record_t *record)
{
    build_header(block, sequence, record->header);
    record->data       = data;
    record->data_len   = block->size;
    record->stream_len = commit_offset(block->size, block->port->write_align);
    write_uint32_little_endian(record->crc, calc_crc(record->header, data, block->size));
}

static uint32_t chunk_len(uint32_t total, uint32_t offset)
{
    const uint32_t remaining = total - offset;

    return (remaining < CHUNK_SIZE) ? remaining : CHUNK_SIZE;
}

/* Akisin [offset, offset + len) araligini tampona doldurur. */
static void fill_stream(const record_t *record, uint32_t offset, uint8_t *buffer, uint32_t len)
{
    const uint32_t data_end = HEADER_LEN + record->data_len;

    for (uint32_t i = 0U; i < len; i++)
    {
        const uint32_t position = offset + i;
        uint8_t        value    = 0U;

        if (position < HEADER_LEN) {
            value = record->header[position];
        } else if (position < data_end) {
            value = record->data[position - HEADER_LEN];
        } else if (position < (data_end + CRC_LEN)) {
            value = record->crc[position - data_end];
        } else {
            value = 0U;
        }

        buffer[i] = value;
    }
}

/* Tamponu program_size sinirinda bolerek programlar. */
static bool program_range(const nvram_port_t *port, uint32_t addr, const uint8_t *buffer, uint32_t len)
{
    while (len > 0U)
    {
        const uint32_t room  = port->program_size - (addr % port->program_size);
        const uint32_t chunk = (len < room) ? len : room;

        if (!port->program(addr, buffer, chunk)) {
            return false;
        }

        addr   += chunk;
        buffer += chunk;
        len    -= chunk;
    }

    return true;
}

/* Kaydin gerektirdigi silme birimlerini siler. */
static bool erase_record_area(const nvram_t *block, uint32_t base, const record_t *record)
{
    const nvram_port_t *port       = block->port;
    const uint32_t      record_end = record->stream_len + commit_len(port->write_align);

    for (uint32_t offset = 0U; offset < record_end; offset += port->erase_size)
    {
        if (!port->erase(base + offset)) {
            return false;
        }
    }

    return true;
}

/* Akisi parca parca programlar, sonra geri okuyup karsilastirir. */
static bool program_and_verify_stream(const nvram_port_t *port, uint32_t base, const record_t *record)
{
    uint8_t expected[CHUNK_SIZE];
    uint8_t readback[CHUNK_SIZE];

    for (uint32_t offset = 0U; offset < record->stream_len; offset += CHUNK_SIZE)
    {
        const uint32_t len = chunk_len(record->stream_len, offset);

        fill_stream(record, offset, expected, len);

        if (!program_range(port, base + offset, expected, len)) {
            return false;
        }
    }

    for (uint32_t offset = 0U; offset < record->stream_len; offset += CHUNK_SIZE)
    {
        const uint32_t len = chunk_len(record->stream_len, offset);

        fill_stream(record, offset, expected, len);

        if (!port->read(base + offset, readback, len) || (memcmp(expected, readback, len) != 0)) {
            return false;
        }
    }

    return true;
}

static write_status_t write_slot(const nvram_t *block, size_t slot, const record_t *record)
{
    const nvram_port_t *port = block->port;
    const uint32_t      base = slot_addr(block, slot);
    uint8_t             commit[MAX_WRITE_ALIGN] = {0U};
    uint8_t             readback[MIN_COMMIT_LEN];

    if (!erase_record_area(block, base, record) || !program_and_verify_stream(port, base, record)) {
        return WRITE_FAILED;
    }

    /* NOTE: Programlama sonucu karar vermez; hata donen bir programlama
     * commit'i yazmis olabilir. Karari geri okunan deger verir. */
    write_uint32_little_endian(commit, NVRAM_COMMIT_VALUE);
    (void)program_range(port, base + record->stream_len, commit, commit_len(port->write_align));

    if (!port->read(base + record->stream_len, readback, MIN_COMMIT_LEN)) {
        return WRITE_UNCERTAIN;
    }

    /* NOTE: Beklenen deger okunmazsa da commit Flash'ta yazilmis olabilir:
     * basarili donen bir okuma yanlis bayt getirebilir. Okunan deger
     * commit'in yazilmadigini kanitlamaz; sonucu acilis kesinlestirir. */
    return (read_uint32_little_endian(readback) == NVRAM_COMMIT_VALUE) ? WRITE_OK : WRITE_UNCERTAIN;
}

static bool is_erased(const uint8_t *bytes, uint32_t len)
{
    for (uint32_t i = 0U; i < len; i++)
    {
        if (bytes[i] != ERASED_BYTE) {
            return false;
        }
    }

    return true;
}

/* Veri alanini RAM'e almadan parca parca okuyarak CRC hesaplar. */
static bool read_data_crc(const nvram_port_t *port, uint32_t addr, const uint8_t *header,
                          uint32_t data_len, uint32_t *crc_out)
{
    uint8_t buffer[CHUNK_SIZE];
    crc32_t crc = crc32_update(crc32_init(), header, HEADER_LEN);

    for (uint32_t offset = 0U; offset < data_len; offset += CHUNK_SIZE)
    {
        const uint32_t len = chunk_len(data_len, offset);

        if (!port->read(addr + offset, buffer, len)) {
            return false;
        }

        crc = crc32_update(crc, buffer, len);
    }

    /* Guvenli: CRC-32 sonucu 32 bite sigar; crc32_t daha genis olabilir. */
    *crc_out = (uint32_t)crc32_finalize(crc);

    return true;
}

/* Basligi, CRC'yi ve commit alanini denetleyerek slotun durumunu bulur. */
static void classify_slot(const nvram_t *block, size_t slot, slot_info_t *info)
{
    const nvram_port_t *port = block->port;
    const uint32_t      base = slot_addr(block, slot);
    uint8_t             header[HEADER_LEN];
    uint8_t             stored[CRC_LEN];
    uint32_t            calculated_crc = 0U;

    *info = (slot_info_t){ .state = SLOT_UNREADABLE };

    if (!port->read(base, header, HEADER_LEN)) {
        return;
    }

    if (is_erased(header, HEADER_LEN)) {
        info->state = SLOT_EMPTY;
        return;
    }

    info->state    = SLOT_INVALID;
    info->version  = read_uint16_little_endian(&header[VERSION_OFFSET]);
    info->data_len = read_uint32_little_endian(&header[DATA_LEN_OFFSET]);
    info->sequence = read_uint32_little_endian(&header[SEQUENCE_OFFSET]);

    if ((read_uint32_little_endian(&header[MAGIC_OFFSET]) != NVRAM_MAGIC) ||
        (read_uint16_little_endian(&header[BLOCK_ID_OFFSET]) != block->id) ||
        (info->data_len > (block->slot_size - NVRAM_MAX_OVERHEAD)))
    {
        return;
    }

    const uint32_t commit_at = commit_offset(info->data_len, port->write_align);

    if (!read_data_crc(port, base + HEADER_LEN, header, info->data_len, &calculated_crc) ||
        !port->read(base + HEADER_LEN + info->data_len, stored, CRC_LEN))
    {
        info->state = SLOT_UNREADABLE;
        return;
    }

    info->crc = read_uint32_little_endian(stored);

    if (info->crc != calculated_crc) {
        return;
    }

    if (!port->read(base + commit_at, stored, MIN_COMMIT_LEN)) {
        info->state = SLOT_UNREADABLE;
        return;
    }

    if (read_uint32_little_endian(stored) == NVRAM_COMMIT_VALUE) {
        info->state = SLOT_COMMITTED;
    }
}

static bool is_current(const nvram_t *block, const slot_info_t *info)
{
    return (info->state == SLOT_COMMITTED) && (info->version == block->version) && (info->data_len == block->size);
}

/* Slotun verisini RAM goruntusune okur; CRC'yi RAM'deki baytlardan dogrular. */
static bool read_into_ram(nvram_t *block, size_t slot, const slot_info_t *info)
{
    uint8_t header[HEADER_LEN];

    if (!block->port->read(slot_addr(block, slot) + HEADER_LEN, block->data, block->size)) {
        return false;
    }

    build_header(block, info->sequence, header);

    return calc_crc(header, block->data, block->size) == info->crc;
}

static void load_defaults(nvram_t *block)
{
    (void)memcpy(block->data, block->defaults, block->size);
    block->health = NVRAM_HEALTH_NOT_PERSISTED;
}

/* Okunamayan slot varken: okunabilen gecerli kopya RAM'e alinir, kayit kilitlenir. */
static nvram_result_t load_with_unreadable_slot(nvram_t *block, const slot_info_t *info)
{
    const size_t readable = (info[0].state == SLOT_UNREADABLE) ? 1U : 0U;

    if ((info[readable].state != SLOT_UNREADABLE) && is_current(block, &info[readable]) &&
        read_into_ram(block, readable, &info[readable]))
    {
        block->sequence                = info[readable].sequence;
        block->is_slot_valid[readable] = true;
        block->health                  = NVRAM_HEALTH_SINGLE_COPY;
    }
    else
    {
        load_defaults(block);
    }

    block->lock = NVRAM_ERR_READ;

    return NVRAM_ERR_READ;
}

/* En yeni gecerli kaydi diger slota ayni sequence ile yazar. */
static void repair_other_slot(nvram_t *block, size_t newest, const slot_info_t *info)
{
    const size_t other = SLOT_COUNT - 1U - newest;

    if (is_current(block, &info[other]) && (info[other].sequence == info[newest].sequence) &&
        (info[other].crc == info[newest].crc))
    {
        block->is_slot_valid[other] = true;
        block->health               = NVRAM_HEALTH_REDUNDANT;
        return;
    }

    record_t record;

    build_record(block, block->data, block->sequence, &record);
    block->is_slot_valid[other] = (write_slot(block, other, &record) == WRITE_OK);
    block->health               = block->is_slot_valid[other] ? NVRAM_HEALTH_REDUNDANT : NVRAM_HEALTH_SINGLE_COPY;
}

/* Karar tablosunu uygular. */
static nvram_result_t load_from_slots(nvram_t *block, slot_info_t *info)
{
    if ((info[0].state == SLOT_UNREADABLE) || (info[1].state == SLOT_UNREADABLE)) {
        return load_with_unreadable_slot(block, info);
    }

    const bool has_committed[SLOT_COUNT] = { (info[0].state == SLOT_COMMITTED), (info[1].state == SLOT_COMMITTED) };

    if (!has_committed[0] && !has_committed[1])
    {
        load_defaults(block);
        return ((info[0].state == SLOT_EMPTY) && (info[1].state == SLOT_EMPTY)) ? NVRAM_DEFAULTS_LOADED
                                                                                : NVRAM_ERR_CORRUPT;
    }

    const size_t newest = (!has_committed[0] || (has_committed[1] && is_newer(info[1].sequence, info[0].sequence)))
                          ? 1U : 0U;

    block->sequence = info[newest].sequence;

    if (!is_current(block, &info[newest]))
    {
        /* Baska surumdeki en yeni kayit, varsayilanlar diger slota
         * dogrulanarak yazilmadan silinmez. */
        load_defaults(block);
        block->is_slot_valid[newest] = true;
        block->lock                  = NVRAM_ERR_VERSION;
        return NVRAM_ERR_VERSION;
    }

    /* RAM'e okuma tutmazsa slot okunamaz sayilir; karar D6/D7 ile verilir. */
    if (!read_into_ram(block, newest, &info[newest]))
    {
        info[newest].state = SLOT_UNREADABLE;
        return load_with_unreadable_slot(block, info);
    }

    block->is_slot_valid[newest] = true;
    repair_other_slot(block, newest, info);

    return NVRAM_OK;
}

nvram_result_t nvram_load(nvram_t *block)
{
    if (block == NULL) {
        return NVRAM_ERR_PARAM;
    }

    block->health           = NVRAM_HEALTH_UNKNOWN;
    block->lock             = NVRAM_OK;
    block->sequence         = 0U;
    block->is_slot_valid[0] = false;
    block->is_slot_valid[1] = false;

    if (!is_config_valid(block)) {
        return NVRAM_ERR_PARAM;
    }

    slot_info_t info[SLOT_COUNT];

    classify_slot(block, 0U, &info[0]);
    classify_slot(block, 1U, &info[1]);

    return load_from_slots(block, info);
}

static uint32_t next_sequence(uint32_t sequence)
{
    const uint32_t next = sequence + 1U;

    return (next == 0U) ? 1U : next;
}

static nvram_result_t save_data(nvram_t *block, const void *new_data)
{
    if ((memcmp(new_data, block->data, block->size) == 0) && (block->health == NVRAM_HEALTH_REDUNDANT)) {
        return NVRAM_OK;
    }

    /* Tek gecerli kopya, diger slot dogrulanmadan silinmez. */
    const size_t   first    = (block->is_slot_valid[0] && !block->is_slot_valid[1]) ? 1U : 0U;
    const size_t   second   = SLOT_COUNT - 1U - first;
    const uint32_t sequence = next_sequence(block->sequence);
    record_t       record;

    build_record(block, new_data, sequence, &record);

    const write_status_t status = write_slot(block, first, &record);

    if (status != WRITE_OK)
    {
        /* RAM degismedi; yalniz iki kopyasi olan veri bir kopyasini kaybeder. */
        block->is_slot_valid[first] = false;

        if (block->health == NVRAM_HEALTH_REDUNDANT) {
            block->health = NVRAM_HEALTH_SINGLE_COPY;
        }

        if (status == WRITE_UNCERTAIN)
        {
            block->lock = NVRAM_ERR_UNCERTAIN;
            return NVRAM_ERR_UNCERTAIN;
        }

        return NVRAM_ERR_WRITE;
    }

    (void)memcpy(block->data, new_data, block->size);
    block->sequence             = sequence;
    block->is_slot_valid[first] = true;
    block->lock                 = NVRAM_OK;

    /* Ilk kopya dogrulandi; ikinci kopyanin sonucu yalniz yedegi etkiler. */
    block->is_slot_valid[second] = (write_slot(block, second, &record) == WRITE_OK);
    block->health = block->is_slot_valid[second] ? NVRAM_HEALTH_REDUNDANT : NVRAM_HEALTH_SINGLE_COPY;

    return NVRAM_OK;
}

nvram_result_t nvram_save(nvram_t *block, const void *new_data)
{
    if ((block == NULL) || (new_data == NULL) || (new_data == block->data)) {
        return NVRAM_ERR_PARAM;
    }

    if (!nvram_can_save(block)) {
        return NVRAM_ERR_LOCKED;
    }

    return save_data(block, new_data);
}

bool nvram_can_save(const nvram_t *block)
{
    return (block != NULL) && (block->health != NVRAM_HEALTH_UNKNOWN) && (block->lock == NVRAM_OK);
}

nvram_result_t nvram_restore_defaults(nvram_t *block)
{
    if (block == NULL) {
        return NVRAM_ERR_PARAM;
    }

    if ((block->health == NVRAM_HEALTH_UNKNOWN) ||
        ((block->lock != NVRAM_OK) && (block->lock != NVRAM_ERR_VERSION)))
    {
        return NVRAM_ERR_LOCKED;
    }

    return save_data(block, block->defaults);
}

nvram_health_t nvram_get_health(const nvram_t *block)
{
    return (block == NULL) ? NVRAM_HEALTH_UNKNOWN : block->health;
}

/*** end of file ***/
