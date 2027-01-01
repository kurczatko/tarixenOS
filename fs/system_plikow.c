/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <fs/system_plikow.h>
#include <include/printf/kprint.h>
#include <drivers/storage/floppy.h>
#include <drivers/storage/plyty.h>
#include <drivers/usb/storage/storage.h>
#include <kernel/memory/paging.h>

#define SECTOR_SIZE    512
#define ENTRIES_PER_SECTOR (SECTOR_SIZE / sizeof(struct fat32_entry))
#define INVALID_LBA    0xFFFFFFFFu
#define DIR_SLOT_SIZE  32

#define ATA_DATA    0x1F0
#define ATA_STATUS  0x1F7
#define ATA_ALT     0x3F6
#define ATA_MAX_CHUNK 128

#define BCACHE_SLOTS 32
#define ZERO_CHUNK   8
#define LIVE_RAM_SECTORS 131072u
#define LIVE_RAM_SECTORS_PER_PAGE 8u
#define LIVE_RAM_PAGE_COUNT (LIVE_RAM_SECTORS / LIVE_RAM_SECTORS_PER_PAGE)
#define LIVE_RAM_IMAGE_BASE 0x02800000u

/*dlugie nazwy*/
#define LFN_MAX_CHARS       255
#define LFN_MAX_PARTS       20
#define LFN_CHARS_PER_PART  13
#define LFN_NAME_BUF        (LFN_MAX_CHARS + 1)

struct fat32_bpb {
    uint8_t jump[3];
    char oem[8];
    uint16_t bytes_per_sector;
    uint8_t sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t fat_count;
    uint16_t root_entries;
    uint16_t small_sectors;
    uint8_t media;
    uint16_t small_fat_size;
    uint16_t sectors_per_track;
    uint16_t heads;
    uint32_t hidden_sectors;
    uint32_t sectors;
    uint32_t fat_size;
    uint16_t flags;
    uint16_t version;
    uint32_t root_cluster;
    uint16_t fs_info;
    uint16_t backup_boot;
    uint8_t reserved[12];
    uint8_t drive;
    uint8_t reserved2;
    uint8_t signature;
    uint32_t serial;
    char label[11];
    char type[8];
} __attribute__((packed));

struct fat32_lfn {
    uint8_t order;
    uint16_t name1[5];
    uint8_t attributes;
    uint8_t type;
    uint8_t checksum;
    uint16_t name2[6];
    uint16_t cluster;
    uint16_t name3[2];
} __attribute__((packed));

/* Stan zbierania wpisow LFN, zanim trafi do nich wpis 8.3 */
struct lfn_acc {
    uint8_t active;
    uint8_t complete;
    uint8_t checksum;
    uint8_t count;
    uint8_t expect;
    uint16_t units[LFN_MAX_PARTS * LFN_CHARS_PER_PART];
};

/* Pozycja slotu w katalogu: klaster, sektor w klastrze, indeks wpisu w sektorze */
struct slot_pos {
    uint32_t cluster;
    uint32_t sec;
    uint32_t idx;
};

/* Opis calej sekwencji wpisow (LFN + wpis 8.3) znalezionej w katalogu */
struct dir_ref {
    struct slot_pos first;
    struct slot_pos self;
    uint32_t lfn_count;
};

static struct fat32_bpb bpb;
static uint32_t current_dir = FAT32_ROOT_CLUSTER;
static uint32_t directory_stack[16];
static uint8_t directory_depth;
static uint32_t first_data_sector;
static uint32_t fat_start;
static uint32_t total_clusters;
static uint32_t next_free_hint = 2;
static uint8_t fs_use_floppy = 0;
static uint8_t fs_use_cdrom = 0;
static uint8_t fs_use_usb = 0;
static uint8_t fs_use_live_ram = 0;
static uint32_t fs_usb_lba_offset = 0;
static uint8_t ata_dirty = 0;
static uint32_t live_ram_source_sectors = 0;
static uint32_t *live_ram_pages[LIVE_RAM_PAGE_COUNT];

#define FS_READY() (total_clusters != 0)

/* ------------------------------------------------------------------ */
/*  Porty i podstawowe operacje ATA                                   */
/* ------------------------------------------------------------------ */

static void outb(uint16_t port, uint8_t value) { __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port)); }
static uint8_t inb(uint16_t port) { uint8_t value; __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port)); return value; }

static inline void insw(uint16_t port, void *addr, uint32_t count)
{
    __asm__ volatile ("cld; rep insw" : "+D"(addr), "+c"(count) : "d"(port) : "memory");
}

static inline void outsw(uint16_t port, const void *addr, uint32_t count)
{
    __asm__ volatile ("cld; rep outsw" : "+S"(addr), "+c"(count) : "d"(port) : "memory");
}

static int memory_compare(const void *left, const void *right, uint32_t count)
{
    const uint8_t *a = left;
    const uint8_t *b = right;
    while (count--) {
        if (*a != *b) return *a - *b;
        a++;
        b++;
    }
    return 0;
}

static void ata_delay(void) { inb(ATA_ALT); inb(ATA_ALT); inb(ATA_ALT); inb(ATA_ALT); }

static int ata_wait_bsy(void)
{
    for (uint32_t i = 0; i < 1000000; i++) {
        uint8_t s = inb(ATA_STATUS);
        if (s == 0xFF) return -1;
        if (!(s & 0x80)) return 0;
    }
    return -1;
}

static int ata_wait_drq(void)
{
    for (uint32_t i = 0; i < 1000000; i++) {
        uint8_t s = inb(ATA_STATUS);
        if (s & 0x80) continue;
        if (s & 0x21) return -1;
        if (s & 0x08) return 0;
    }
    return -1;
}

static int ata_command(uint32_t lba, uint32_t count, uint8_t cmd)
{
    if (ata_wait_bsy()) return -1;
    outb(0x1F6, 0xE0 | ((lba >> 24) & 0x0F));
    outb(0x1F2, (uint8_t)count);
    outb(0x1F3, (uint8_t)lba);
    outb(0x1F4, (uint8_t)(lba >> 8));
    outb(0x1F5, (uint8_t)(lba >> 16));
    outb(ATA_STATUS, cmd);
    ata_delay();
    return 0;
}

static int ata_read(uint32_t lba, uint32_t count, void *buf)
{
    uint8_t *p = (uint8_t *)buf;
    while (count) {
        uint32_t n = count > ATA_MAX_CHUNK ? ATA_MAX_CHUNK : count;
        if (ata_command(lba, n, 0x20)) return -1;
        for (uint32_t i = 0; i < n; i++) {
            if (ata_wait_drq()) return -1;
            insw(ATA_DATA, p, 256);
            p += SECTOR_SIZE;
        }
        lba += n;
        count -= n;
    }
    return 0;
}

static int ata_write(uint32_t lba, uint32_t count, const void *buf)
{
    const uint8_t *p = (const uint8_t *)buf;
    while (count) {
        uint32_t n = count > ATA_MAX_CHUNK ? ATA_MAX_CHUNK : count;
        if (ata_command(lba, n, 0x30)) return -1;
        for (uint32_t i = 0; i < n; i++) {
            if (ata_wait_drq()) return -1;
            outsw(ATA_DATA, p, 256);
            p += SECTOR_SIZE;
        }
        if (ata_wait_bsy()) return -1;
        lba += n;
        count -= n;
    }
    ata_dirty = 1;
    return 0;
}

static void ata_flush(void)
{
    if (ata_wait_bsy()) return;
    outb(0x1F6, 0xE0);
    outb(ATA_STATUS, 0xE7);
    ata_wait_bsy();
    ata_dirty = 0;
}

static void live_ram_reset(void)
{
    for (uint32_t i = 0; i < LIVE_RAM_PAGE_COUNT; i++) {
        if (live_ram_pages[i]) paging_free_frame(live_ram_pages[i]);
        live_ram_pages[i] = 0;
    }
    live_ram_source_sectors = 0;
}

static int live_ram_read_base_sector(uint32_t lba, void *buffer)
{
    if (lba >= live_ram_source_sectors) return -1;
    const uint8_t *source = (const uint8_t *)(LIVE_RAM_IMAGE_BASE + lba * SECTOR_SIZE);
    uint8_t *destination = (uint8_t *)buffer;
    for (uint32_t i = 0; i < SECTOR_SIZE; i++) destination[i] = source[i];
    return 0;
}

uint32_t fs_primary_ata_sector_count(void)
{
    uint16_t identify[256];
    uint8_t status;

    if (ata_wait_bsy()) return 0;
    outb(0x1F6, 0xA0);
    outb(0x1F2, 0);
    outb(0x1F3, 0);
    outb(0x1F4, 0);
    outb(0x1F5, 0);
    outb(ATA_STATUS, 0xEC);
    ata_delay();
    status = inb(ATA_STATUS);
    if (status == 0 || status == 0xFF || ata_wait_bsy()) return 0;
    if (inb(0x1F4) != 0 || inb(0x1F5) != 0 || ata_wait_drq()) return 0;
    insw(ATA_DATA, identify, 256);
    return (uint32_t)identify[60] | ((uint32_t)identify[61] << 16);
}

int fs_primary_ata_write_sectors(uint32_t sector, uint32_t count, const void *buffer)
{
    if (!buffer || count == 0 || count > ATA_MAX_CHUNK) return -1;
    if (ata_write(sector, count, buffer) != 0) return -1;
    return 0;
}

void fs_primary_ata_flush(void)
{
    ata_flush();
}

/* ------------------------------------------------------------------ */
/*  Warstwa urzadzen (surowa)                                         */
/* ------------------------------------------------------------------ */

static int dev_read_raw(uint32_t lba, uint32_t count, void *buf)
{
    uint8_t *p = (uint8_t *)buf;
    if (fs_use_live_ram) {
        if (lba >= live_ram_source_sectors || count > live_ram_source_sectors - lba) return -1;
        for (uint32_t i = 0; i < count; i++) {
            uint32_t sector = lba + i;
            uint32_t *page = live_ram_pages[sector / LIVE_RAM_SECTORS_PER_PAGE];
            uint8_t *destination = p + i * SECTOR_SIZE;
            if (page) {
                const uint8_t *source = (const uint8_t *)page + (sector % LIVE_RAM_SECTORS_PER_PAGE) * SECTOR_SIZE;
                for (uint32_t j = 0; j < SECTOR_SIZE; j++) destination[j] = source[j];
            } else if (live_ram_read_base_sector(sector, destination)) {
                return -1;
            }
        }
        return 0;
    }
    if (fs_use_cdrom) {
        static char temp[2048];
        for (uint32_t i = 0; i < count; i++) {
            if (!plyty_read_sector(lba + i, temp)) return -1;
            for (uint32_t j = 0; j < SECTOR_SIZE; j++) p[i * SECTOR_SIZE + j] = temp[j];
        }
        return 0;
    }
    if (fs_use_floppy) {
        for (uint32_t i = 0; i < count; i++) floppy_read_sector(lba + i, (char *)(p + i * SECTOR_SIZE));
        return 0;
    }
    if (fs_use_usb) {
        return (usb_storage_read_sectors(lba + fs_usb_lba_offset, count, buf) == count) ? 0 : -1;
    }
    return ata_read(lba, count, buf);
}

static int dev_write_raw(uint32_t lba, uint32_t count, const void *buf)
{
    const uint8_t *p = (const uint8_t *)buf;
    if (fs_use_live_ram) {
        if (lba >= live_ram_source_sectors || count > live_ram_source_sectors - lba) return -1;
        for (uint32_t i = 0; i < count; i++) {
            uint32_t sector = lba + i;
            uint32_t page_index = sector / LIVE_RAM_SECTORS_PER_PAGE;
            uint32_t *page = live_ram_pages[page_index];
            if (!page) {
                page = (uint32_t *)paging_alloc_frame();
                if (!page) return -1;
                for (uint32_t j = 0; j < LIVE_RAM_SECTORS_PER_PAGE; j++) {
                    if (live_ram_read_base_sector(page_index * LIVE_RAM_SECTORS_PER_PAGE + j,
                                                  (uint8_t *)page + j * SECTOR_SIZE)) {
                        paging_free_frame(page);
                        return -1;
                    }
                }
                live_ram_pages[page_index] = page;
            }
            const uint8_t *source = p + i * SECTOR_SIZE;
            uint8_t *destination = (uint8_t *)page + (sector % LIVE_RAM_SECTORS_PER_PAGE) * SECTOR_SIZE;
            for (uint32_t j = 0; j < SECTOR_SIZE; j++) destination[j] = source[j];
        }
        return 0;
    }
    if (fs_use_cdrom) return -1;
    if (fs_use_floppy) {
        for (uint32_t i = 0; i < count; i++) floppy_write_sector(lba + i, (const char *)(p + i * SECTOR_SIZE));
        return 0;
    }
    if (fs_use_usb) {
        return (usb_storage_write_sectors(lba + fs_usb_lba_offset, count, buf) == count) ? 0 : -1;
    }
    return ata_write(lba, count, buf);
}

/* ------------------------------------------------------------------ */
/*  Cache sektorow (write-through, mapowanie bezposrednie)            */
/*  Klucz to LBA wzgledne (przed offsetem partycji USB), wiec cache   */
/*  trzeba uniewaznic przy kazdej zmianie urzadzenia/offsetu.         */
/* ------------------------------------------------------------------ */

static struct {
    uint32_t lba;
    uint8_t  valid;
    char     data[SECTOR_SIZE];
} bcache[BCACHE_SLOTS];

static void bcache_invalidate_all(void)
{
    for (uint32_t i = 0; i < BCACHE_SLOTS; i++) bcache[i].valid = 0;
}

static void bcache_drop(uint32_t lba, uint32_t count)
{
    if (count >= BCACHE_SLOTS) {
        bcache_invalidate_all();
        return;
    }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t s = (lba + i) % BCACHE_SLOTS;
        if (bcache[s].valid && bcache[s].lba == lba + i) bcache[s].valid = 0;
    }
}

static int dev_read(uint32_t lba, uint32_t count, void *buf)
{
    if (count != 1) return dev_read_raw(lba, count, buf);   /* duze odczyty omijaja cache */

    uint32_t s = lba % BCACHE_SLOTS;
    uint8_t *p = (uint8_t *)buf;
    if (bcache[s].valid && bcache[s].lba == lba) {
        for (uint32_t i = 0; i < SECTOR_SIZE; i++) p[i] = bcache[s].data[i];
        return 0;
    }
    if (dev_read_raw(lba, 1, buf)) return -1;
    for (uint32_t i = 0; i < SECTOR_SIZE; i++) bcache[s].data[i] = p[i];
    bcache[s].lba = lba;
    bcache[s].valid = 1;
    return 0;
}

static int dev_write(uint32_t lba, uint32_t count, const void *buf)
{
    int r = dev_write_raw(lba, count, buf);
    if (r != 0 || count != 1) {
        bcache_drop(lba, count);
        return r;
    }

    const uint8_t *p = (const uint8_t *)buf;
    uint32_t s = lba % BCACHE_SLOTS;
    for (uint32_t i = 0; i < SECTOR_SIZE; i++) bcache[s].data[i] = p[i];
    bcache[s].lba = lba;
    bcache[s].valid = 1;
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Tablica FAT z buforem jednego sektora                             */
/* ------------------------------------------------------------------ */

static char fat_cache[SECTOR_SIZE];
static uint32_t fat_cache_lba = INVALID_LBA;
static uint8_t fat_cache_dirty = 0;

static void fat_flush_cache(void)
{
    if (!fat_cache_dirty || fat_cache_lba == INVALID_LBA) return;
    for (uint8_t copy = 0; copy < bpb.fat_count; copy++)
        dev_write(fat_cache_lba + copy * bpb.fat_size, 1, fat_cache);
    fat_cache_dirty = 0;
}

static void fat_cache_invalidate(void)
{
    fat_flush_cache();
    fat_cache_lba = INVALID_LBA;
}

void fs_sync(void)
{
    fat_flush_cache();
    if (ata_dirty && !fs_use_floppy && !fs_use_cdrom && !fs_use_usb && !fs_use_live_ram) ata_flush();
}

static void fat_load(uint32_t lba)
{
    if (fat_cache_lba == lba) return;
    fat_flush_cache();
    dev_read(lba, 1, fat_cache);
    fat_cache_lba = lba;
}

static int is_valid_cluster(uint32_t c)
{
    return c >= 2 && c < total_clusters + 2;
}

static uint32_t fat_entry(uint32_t cluster)
{
    if (!is_valid_cluster(cluster)) return FAT32_EOC_MARK;
    fat_load(fat_start + cluster / 128);
    const uint8_t *p = (const uint8_t *)fat_cache + (cluster % 128) * 4;
    uint32_t value = p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return value & 0x0FFFFFFF;
}

static void set_fat_entry(uint32_t cluster, uint32_t value)
{
    if (!is_valid_cluster(cluster)) return;
    fat_load(fat_start + cluster / 128);
    uint8_t *p = (uint8_t *)fat_cache + (cluster % 128) * 4;
    /* zachowujemy 4 najstarsze bity wpisu (zarezerwowane) */
    uint32_t high = (uint32_t)p[3] & 0xF0u;
    value = (value & 0x0FFFFFFFu) | (high << 24);
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
    fat_cache_dirty = 1;
}

static uint32_t cluster_sector(uint32_t cluster)
{
    return first_data_sector + (cluster - 2) * bpb.sectors_per_cluster;
}

/* ------------------------------------------------------------------ */
/*  Przydzial klastrow                                                */
/* ------------------------------------------------------------------ */

/* Zeruje klaster hurtem (do ZERO_CHUNK sektorow na jedno zapytanie). */
static void zero_cluster(uint32_t cluster)
{
    static const char zero[ZERO_CHUNK * SECTOR_SIZE] = {0};
    uint32_t lba = cluster_sector(cluster), left = bpb.sectors_per_cluster;
    while (left) {
        uint32_t n = left > ZERO_CHUNK ? ZERO_CHUNK : left;
        dev_write(lba, n, zero);
        lba += n;
        left -= n;
    }
}

static uint32_t alloc_cluster_raw(void)
{
    uint32_t last = total_clusters + 2;
    uint32_t c = next_free_hint;
    if (c < 2 || c >= last) c = 2;
    for (uint32_t n = 0; n < total_clusters; n++) {
        if (fat_entry(c) == FAT32_FREE) {
            set_fat_entry(c, FAT32_EOC_MARK);
            next_free_hint = c + 1;
            return c;
        }
        if (++c >= last) c = 2;
    }
    return 0;
}

static uint32_t alloc_cluster(void)
{
    uint32_t c = alloc_cluster_raw();
    if (c) zero_cluster(c);
    return c;
}

static void free_chain(uint32_t cluster)
{
    while (is_valid_cluster(cluster)) {
        uint32_t next = fat_entry(cluster);
        set_fat_entry(cluster, FAT32_FREE);
        if (cluster < next_free_hint) next_free_hint = cluster;
        cluster = next;
    }
}

/* Dopasowuje lancuch klastrow do potrzebnej liczby (dodaje lub obcina). */
static int resize_chain(uint32_t *first_io, uint32_t needed)
{
    uint32_t first = *first_io, cluster, next;
    int created = 0;

    if (needed == 0) {
        free_chain(first);
        *first_io = 0;
        return 0;
    }
    if (!is_valid_cluster(first)) {
        first = alloc_cluster_raw();
        if (!first) return -1;
        created = 1;
    }
    cluster = first;
    for (uint32_t n = 1; n < needed; n++) {
        next = fat_entry(cluster);
        if (!is_valid_cluster(next)) {
            next = alloc_cluster_raw();
            if (!next) {
                if (created) free_chain(first);
                return -1;
            }
            set_fat_entry(cluster, next);
        }
        cluster = next;
    }
    next = fat_entry(cluster);
    if (is_valid_cluster(next)) free_chain(next);
    set_fat_entry(cluster, FAT32_EOC_MARK);
    *first_io = first;
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Wpisy katalogow                                                   */
/* ------------------------------------------------------------------ */

static uint32_t entry_cluster(const struct fat32_entry *e)
{
    return ((uint32_t)e->cluster_high << 16) | e->cluster_low;
}

static void set_entry_cluster(struct fat32_entry *e, uint32_t c)
{
    e->cluster_high = (uint16_t)(c >> 16);
    e->cluster_low = (uint16_t)(c & 0xFFFF);
}

static int is_listable(const struct fat32_entry *e)
{
    return (uint8_t)e->name[0] != 0xE5 && e->name[0] != '.' &&
           (e->attributes & 0x3F) != 0x0F && !(e->attributes & 0x08);
}

/* Wpis LFN: atrybuty = 0x0F (z maska 0x3F, zeby odroznic od wpisu 8.3 z tymi bitami) */
static int is_lfn_entry(const struct fat32_entry *e)
{
    return (e->attributes & 0x3F) == 0x0F;
}

static uint8_t lfn_checksum(const char *short_name)
{
    uint8_t sum = 0;
    for (uint32_t i = 0; i < 11; i++)
        sum = (uint8_t)(((sum & 1) ? 0x80 : 0) + (sum >> 1) + (uint8_t)short_name[i]);
    return sum;
}

static void lfn_reset(struct lfn_acc *a)
{
    a->active = 0;
    a->complete = 0;
    a->count = 0;
    a->expect = 0;
    a->checksum = 0;
}

/* Przyjmuje kolejny wpis LFN. Wpisy przychodza od najwyzszego numeru do 1,
 * a pierwszy ma bit 0x40 (ostatni logiczny fragment). */
static void lfn_feed(struct lfn_acc *a, const struct fat32_lfn *r)
{
    uint8_t seq = r->order & 0x1F;
    uint32_t base;

    if (r->order & 0x40) {
        if (seq == 0 || seq > LFN_MAX_PARTS) {
            lfn_reset(a);
            return;
        }
        lfn_reset(a);
        a->active = 1;
        a->count = seq;
        a->checksum = r->checksum;
        a->expect = seq;
    } else if (!a->active || seq == 0 || seq != a->expect || r->checksum != a->checksum) {
        lfn_reset(a);
        return;
    }

    base = (uint32_t)(seq - 1) * LFN_CHARS_PER_PART;
    for (uint32_t j = 0; j < 5; j++) a->units[base + j] = r->name1[j];
    for (uint32_t j = 0; j < 6; j++) a->units[base + 5 + j] = r->name2[j];
    for (uint32_t j = 0; j < 2; j++) a->units[base + 11 + j] = r->name3[j];
    a->expect = seq - 1;
    if (seq == 1) a->complete = 1;
}

/* Sklada zebrane jednostki w tekst. Zwraca dlugosc. Bajty sa traktowane
 * jak jednostki 0..255, wiec odczyt i zapis sa symetryczne. */
static uint32_t lfn_build(const struct lfn_acc *a, char *out, uint32_t cap)
{
    uint32_t n = 0, total = (uint32_t)a->count * LFN_CHARS_PER_PART;
    if (!cap) return 0;
    for (uint32_t i = 0; i < total && n + 1 < cap; i++) {
        uint16_t u = a->units[i];
        if (u == 0 || u == 0xFFFF) break;
        out[n++] = (u < 0x100) ? (char)u : '?';
    }
    out[n] = 0;
    return n;
}

static char up(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

static int name_equal_ci(const char *a, const char *b)
{
    for (;;) {
        char x = up(*a), y = up(*b);
        if (x != y) return 0;
        if (!*a) return 1;
        a++;
        b++;
    }
}

/* Znaki dopuszczalne w nazwie 8.3 */
static int is_short_char(char c)
{
    static const char extra[] = "!#$%&'()-@^_`{}~";
    if (c >= '0' && c <= '9') return 1;
    if (c >= 'A' && c <= 'Z') return 1;
    for (const char *p = extra; *p; p++)
        if (*p == c) return 1;
    return 0;
}

/* Nazwa miesci sie w 8.3. allow_lower=1: male litery sa akceptowane
 * (przy wyszukiwaniu), allow_lower=0: tylko wielkie (przy tworzeniu bez LFN). */
static int fits_83(const char *name, int allow_lower)
{
    uint32_t base = 0, ext = 0;
    int dot = 0;
    for (const char *p = name; *p; p++) {
        char c = *p;
        if (c == '.') {
            if (dot || base == 0) return 0;
            dot = 1;
            continue;
        }
        if (allow_lower) c = up(c);
        if (!is_short_char(c)) return 0;
        if (dot) {
            if (++ext > 3) return 0;
        } else if (++base > 8) {
            return 0;
        }
    }
    if (dot && ext == 0) return 0;
    return base > 0;
}

static void make_name(const char *input, char output[11])
{
    uint32_t i;
    for (i = 0; i < 11; i++) output[i] = ' ';
    i = 0;
    while (*input && *input != '.' && i < 8) {
        char c = *input++;
        output[i++] = (c >= 'a' && c <= 'z') ? c - 32 : c;
    }
    while (*input && *input != '.') input++;
    if (*input == '.') {
        input++;
        i = 8;
        while (*input && i < 11) {
            char c = *input++;
            output[i++] = (c >= 'a' && c <= 'z') ? c - 32 : c;
        }
    }
}

static void format_short_name(const char short_name[11], char name[13])
{
    uint32_t base_length = 8;
    uint32_t extension_length = 3;
    uint32_t position = 0;

    while (base_length > 0 && short_name[base_length - 1] == ' ') base_length--;
    while (extension_length > 0 && short_name[8 + extension_length - 1] == ' ') extension_length--;

    for (uint32_t i = 0; i < base_length; i++) name[position++] = short_name[i];
    if (extension_length > 0) {
        name[position++] = '.';
        for (uint32_t i = 0; i < extension_length; i++) name[position++] = short_name[8 + i];
    }
    name[position] = '\0';
}

struct dir_iter {
    uint32_t cluster, sec, lba, idx, hops;
    uint8_t loaded;
    struct lfn_acc lfn;
    char buf[SECTOR_SIZE];
};

static void dir_begin(struct dir_iter *it, uint32_t cluster)
{
    it->cluster = cluster;
    it->sec = 0;
    it->lba = 0;
    it->hops = 0;
    it->idx = ENTRIES_PER_SECTOR;
    it->loaded = 0;
    lfn_reset(&it->lfn);
}

static struct fat32_entry *dir_next(struct dir_iter *it)
{
    if (it->idx >= ENTRIES_PER_SECTOR) {
        if (it->loaded) {
            if (++it->sec >= bpb.sectors_per_cluster) {
                it->sec = 0;
                it->cluster = fat_entry(it->cluster);
                if (++it->hops > total_clusters) return 0;
            }
        }
        if (!is_valid_cluster(it->cluster)) return 0;
        it->lba = cluster_sector(it->cluster) + it->sec;
        if (dev_read(it->lba, 1, it->buf)) return 0;
        it->loaded = 1;
        it->idx = 0;
    }
    return ((struct fat32_entry *)it->buf) + it->idx++;
}

/* Nastepny widoczny wpis z pelna nazwa (dlugą albo 8.3) w name_out.
 * Zwraca wpis; wpis z name[0]==0 oznacza koniec katalogu. */
static struct fat32_entry *dir_next_named(struct dir_iter *it, char *name_out, uint32_t cap)
{
    struct fat32_entry *e;
    while ((e = dir_next(it))) {
        if (e->name[0] == 0) return e;
        if ((uint8_t)e->name[0] == 0xE5) {
            lfn_reset(&it->lfn);
            continue;
        }
        if (is_lfn_entry(e)) {
            lfn_feed(&it->lfn, (const struct fat32_lfn *)e);
            continue;
        }
        if (!is_listable(e)) {
            lfn_reset(&it->lfn);
            continue;
        }
        if (it->lfn.complete && it->lfn.checksum == lfn_checksum(e->name)) {
            lfn_build(&it->lfn, name_out, cap);
        } else {
            format_short_name(e->name, name_out);
        }
        lfn_reset(&it->lfn);
        return e;
    }
    return 0;
}

/* ---- Operacje na pozycjach slotow katalogu ---- */

static uint32_t slot_lba(const struct slot_pos *p)
{
    return cluster_sector(p->cluster) + p->sec;
}

/* Przesuwa pozycje o jeden slot, podazajac lancuchem FAT. */
static void pos_next(struct slot_pos *p)
{
    if (++p->idx < ENTRIES_PER_SECTOR) return;
    p->idx = 0;
    if (++p->sec < bpb.sectors_per_cluster) return;
    p->sec = 0;
    p->cluster = fat_entry(p->cluster);
}

/* Zapisuje 32-bajtowy rekord w danym slocie (odczyt-modyfikacja-zapis). */
static int slot_store(const struct slot_pos *p, const uint8_t *rec)
{
    char buf[SECTOR_SIZE];
    uint32_t lba = slot_lba(p);
    uint8_t *dst;
    if (dev_read(lba, 1, buf)) return -1;
    dst = (uint8_t *)buf + p->idx * DIR_SLOT_SIZE;
    for (uint32_t k = 0; k < DIR_SLOT_SIZE; k++) dst[k] = rec[k];
    return dev_write(lba, 1, buf);
}

static void slot_mark_deleted(const struct slot_pos *p)
{
    char buf[SECTOR_SIZE];
    uint32_t lba = slot_lba(p);
    if (dev_read(lba, 1, buf)) return;
    buf[p->idx * DIR_SLOT_SIZE] = (char)0xE5;
    dev_write(lba, 1, buf);
}

/* Oznacza jako usuniete wszystkie wpisy LFN poprzedzajace wpis 8.3. */
static void dir_mark_lfn_deleted(const struct dir_ref *ref)
{
    struct slot_pos p = ref->first;
    for (uint32_t k = 0; k < ref->lfn_count; k++) {
        slot_mark_deleted(&p);
        pos_next(&p);
    }
}

/* Szuka `need` kolejnych wolnych slotow w katalogu. Rozszerza katalog
 * o nowy klaster, gdy trzeba. Zwraca 0 przy sukcesie. */
static int dir_find_free_run(uint32_t directory, uint32_t need, struct slot_pos *out)
{
    char buf[SECTOR_SIZE];
    struct fat32_entry *entries = (struct fat32_entry *)buf;
    struct slot_pos start;
    uint32_t cluster = directory, last = 0, hops = 0, run = 0;

    if (!is_valid_cluster(directory)) return -1;
    start.cluster = 0;
    start.sec = 0;
    start.idx = 0;

    while (is_valid_cluster(cluster) && hops++ <= total_clusters) {
        for (uint32_t s = 0; s < bpb.sectors_per_cluster; s++) {
            if (dev_read(cluster_sector(cluster) + s, 1, buf)) return -1;
            for (uint32_t i = 0; i < ENTRIES_PER_SECTOR; i++) {
                uint8_t c0 = (uint8_t)entries[i].name[0];
                if (c0 == 0 || c0 == 0xE5) {
                    if (run == 0) {
                        start.cluster = cluster;
                        start.sec = s;
                        start.idx = i;
                    }
                    if (++run >= need) {
                        *out = start;
                        return 0;
                    }
                } else {
                    run = 0;
                }
            }
        }
        last = cluster;
        cluster = fat_entry(cluster);
    }

    if (!last) return -1;
    while (run < need) {
        uint32_t c = alloc_cluster();
        if (!c) return -1;
        set_fat_entry(last, c);
        if (run == 0) {
            start.cluster = c;
            start.sec = 0;
            start.idx = 0;
        }
        run += bpb.sectors_per_cluster * ENTRIES_PER_SECTOR;
        last = c;
    }
    *out = start;
    return 0;
}

/* Czy w katalogu jest juz wpis 8.3 o takiej nazwie. */
static int dir_has_short(uint32_t directory, const char short_name[11])
{
    struct dir_iter it;
    struct fat32_entry *e;
    dir_begin(&it, directory);
    while ((e = dir_next(&it))) {
        if (e->name[0] == 0) break;
        if (is_listable(e) && memory_compare(e->name, short_name, 11) == 0) return 1;
    }
    return 0;
}

/* Tworzy unikalna nazwe 8.3 (np. LONGFI~1.TXT) dla dlugiej nazwy. */
static int make_alias(const char *name, uint32_t directory, char out[11])
{
    char base[8], ext[3];
    uint32_t blen = 0, elen = 0, len = 0, last_dot = LFN_MAX_CHARS + 1;

    for (; name[len]; len++)
        if (name[len] == '.') last_dot = len;

    for (uint32_t i = 0; name[i]; i++) {
        char c;
        if (name[i] == '.' || name[i] == ' ') continue;
        c = up(name[i]);
        if (!is_short_char(c)) c = '_';
        if (i < last_dot) {
            if (blen < 8) base[blen++] = c;
        } else if (elen < 3) {
            ext[elen++] = c;
        }
    }
    if (blen == 0) {
        base[0] = '_';
        blen = 1;
    }

    for (uint32_t n = 1; n <= 9999; n++) {
        char sn[11], digits[6], tmp[6];
        uint32_t dl = 0, tn = 0, v = n, keep, tl;

        while (v) {
            tmp[tn++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (tn) digits[dl++] = tmp[--tn];

        tl = dl + 1;
        keep = blen < 8 - tl ? blen : 8 - tl;

        for (uint32_t k = 0; k < 11; k++) sn[k] = ' ';
        for (uint32_t k = 0; k < keep; k++) sn[k] = base[k];
        sn[keep] = '~';
        for (uint32_t k = 0; k < dl; k++) sn[keep + 1 + k] = digits[k];
        for (uint32_t k = 0; k < elen; k++) sn[8 + k] = ext[k];

        if (!dir_has_short(directory, sn)) {
            for (uint32_t k = 0; k < 11; k++) out[k] = sn[k];
            return 1;
        }
    }
    return 0;
}

/* Szuka wpisu po dlugiej nazwie (bez rozrozniania wielkosci liter) albo po
 * nazwie 8.3. Zwraca: 1 = znaleziono (*out wskazuje do sector), 0 = nie ma,
 * -1 = blad odczytu. Jesli ref != NULL, wypelnia zakres wpisow LFN. */
static int find_entry_ex(const char *name, uint32_t directory, char *sector,
                         uint32_t *sector_number, struct fat32_entry **out,
                         struct dir_ref *ref)
{
    char wanted[11];
    char lname[LFN_NAME_BUF];
    struct fat32_entry *entries = (struct fat32_entry *)sector;
    struct lfn_acc acc;
    struct slot_pos first_lfn;
    uint32_t hops = 0;
    int short_ok = fits_83(name, 1);

    if (short_ok) make_name(name, wanted);
    *out = 0;
    lfn_reset(&acc);
    first_lfn.cluster = 0;
    first_lfn.sec = 0;
    first_lfn.idx = 0;

    while (is_valid_cluster(directory) && hops++ <= total_clusters) {
        for (uint32_t s = 0; s < bpb.sectors_per_cluster; s++) {
            uint32_t lba = cluster_sector(directory) + s;
            if (dev_read(lba, 1, sector)) return -1;
            for (uint32_t i = 0; i < ENTRIES_PER_SECTOR; i++) {
                struct fat32_entry *e = &entries[i];
                struct slot_pos here;
                int has_lfn, hit = 0;

                if (e->name[0] == 0) return 0;
                if ((uint8_t)e->name[0] == 0xE5) {
                    lfn_reset(&acc);
                    continue;
                }
                if (is_lfn_entry(e)) {
                    if (!acc.active) {
                        first_lfn.cluster = directory;
                        first_lfn.sec = s;
                        first_lfn.idx = i;
                    }
                    lfn_feed(&acc, (const struct fat32_lfn *)e);
                    continue;
                }
                if (!is_listable(e)) {
                    lfn_reset(&acc);
                    continue;
                }

                here.cluster = directory;
                here.sec = s;
                here.idx = i;

                has_lfn = acc.complete && acc.checksum == lfn_checksum(e->name);
                if (has_lfn) {
                    lfn_build(&acc, lname, sizeof lname);
                    hit = name_equal_ci(lname, name);
                }
                if (!hit && short_ok && memory_compare(e->name, wanted, 11) == 0) hit = 1;

                if (hit) {
                    *sector_number = lba;
                    *out = e;
                    if (ref) {
                        ref->self = here;
                        ref->first = has_lfn ? first_lfn : here;
                        ref->lfn_count = has_lfn ? acc.count : 0;
                    }
                    return 1;
                }
                lfn_reset(&acc);
            }
        }
        directory = fat_entry(directory);
    }
    return 0;
}

static struct fat32_entry *find_entry(const char *name, uint32_t directory, char *sector, uint32_t *sector_number)
{
    struct fat32_entry *e = 0;
    if (find_entry_ex(name, directory, sector, sector_number, &e, 0) != 1) return 0;
    return e;
}

/* Buduje rekord LFN nr k (1..parts) dla nazwy. Pierwszy zapisany
 * (k == parts) dostaje bit 0x40. */
static void lfn_make_record(struct fat32_lfn *r, const char *name, uint32_t len,
                            uint32_t parts, uint32_t k, uint8_t sum)
{
    uint16_t u[LFN_CHARS_PER_PART];
    uint32_t base = (k - 1) * LFN_CHARS_PER_PART;

    for (uint32_t j = 0; j < LFN_CHARS_PER_PART; j++) {
        uint32_t idx = base + j;
        if (idx < len) u[j] = (uint8_t)name[idx];
        else if (idx == len) u[j] = 0x0000;
        else u[j] = 0xFFFF;
    }

    r->order = (uint8_t)(k | (k == parts ? 0x40 : 0));
    for (uint32_t j = 0; j < 5; j++) r->name1[j] = u[j];
    for (uint32_t j = 0; j < 6; j++) r->name2[j] = u[5 + j];
    for (uint32_t j = 0; j < 2; j++) r->name3[j] = u[11 + j];
    r->attributes = 0x0F;
    r->type = 0;
    r->checksum = sum;
    r->cluster = 0;
}

/* Tworzy wpis (LFN jesli trzeba + wpis 8.3). Wpis 8.3 jest czytany na nowo
 * po zapisie LFN, zeby bufor sector nie nadpisal rekordow LFN. */
static struct fat32_entry *new_entry(const char *name, uint8_t attributes, char *sector, uint32_t *sector_number)
{
    char short_name[11];
    struct slot_pos pos;
    uint32_t len = 0, parts = 0;
    uint8_t sum;
    struct fat32_entry *e;
    uint32_t lba;

    while (name[len]) len++;
    if (len == 0 || len > LFN_MAX_CHARS) return 0;

    if (fits_83(name, 0)) {
        make_name(name, short_name);
    } else {
        parts = (len + LFN_CHARS_PER_PART - 1) / LFN_CHARS_PER_PART;
        if (!make_alias(name, current_dir, short_name)) return 0;
    }

    if (dir_find_free_run(current_dir, parts + 1, &pos)) return 0;

    sum = lfn_checksum(short_name);
    for (uint32_t k = parts; k > 0; k--) {
        struct fat32_lfn rec;
        lfn_make_record(&rec, name, len, parts, k, sum);
        if (slot_store(&pos, (const uint8_t *)&rec)) return 0;
        pos_next(&pos);
    }

    lba = slot_lba(&pos);
    if (dev_read(lba, 1, sector)) return 0;
    e = ((struct fat32_entry *)sector) + pos.idx;
    for (uint32_t k = 0; k < sizeof(*e); k++) ((uint8_t *)e)[k] = 0;
    for (uint32_t k = 0; k < 11; k++) e->name[k] = short_name[k];
    e->attributes = attributes;
    *sector_number = lba;
    return e;
}

static int dir_is_empty(uint32_t cluster)
{
    struct dir_iter it;
    struct fat32_entry *e;
    dir_begin(&it, cluster);
    while ((e = dir_next(&it))) {
        if (e->name[0] == 0) break;
        if (is_listable(e)) return 0;
    }
    return 1;
}

static void copy_name(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0;
    if (!cap) return;
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

/* ------------------------------------------------------------------ */
/*  Montowanie                                                        */
/* ------------------------------------------------------------------ */

static int mount_fs(void)
{
    char boot[SECTOR_SIZE];
    struct fat32_bpb tmp;

    fat_cache_invalidate();
    bcache_invalidate_all();
    total_clusters = 0;
    fs_usb_lba_offset = 0;
    if (dev_read(0, 1, boot)) return 0;
    for (uint32_t i = 0; i < sizeof(tmp); i++) ((char *)&tmp)[i] = boot[i];

    /* USB: sektor 0 moze byc MBR - szukamy pierwszej aktywnej partycji FAT */
    if (fs_use_usb && (tmp.bytes_per_sector != 512 || tmp.sectors_per_cluster == 0 ||
        tmp.reserved_sectors == 0 || tmp.fat_count == 0 || tmp.fat_size == 0 || tmp.root_cluster < 2)) {
        if ((uint8_t)boot[510] == 0x55 && (uint8_t)boot[511] == 0xAA) {
            for (int p = 0; p < 4; p++) {
                uint8_t *pe = (uint8_t *)(boot + 446 + p * 16);
                uint32_t lba_start = (uint32_t)pe[8] | ((uint32_t)pe[9] << 8) |
                                     ((uint32_t)pe[10] << 16) | ((uint32_t)pe[11] << 24);
                if (pe[4] != 0 && lba_start != 0) {
                    fs_usb_lba_offset = lba_start;
                    bcache_invalidate_all();   /* zmienil sie offset - stare wpisy sa nieaktualne */
                    if (dev_read(0, 1, boot) == 0) {
                        for (uint32_t i = 0; i < sizeof(tmp); i++) ((char *)&tmp)[i] = boot[i];
                    }
                    break;
                }
            }
        }
    }

    if (tmp.bytes_per_sector != 512 || tmp.sectors_per_cluster == 0 ||
        (tmp.sectors_per_cluster & (tmp.sectors_per_cluster - 1)) != 0 ||
        tmp.reserved_sectors == 0 || tmp.fat_count == 0 || tmp.fat_size == 0 ||
        tmp.root_cluster < 2 || tmp.sectors == 0) return 0;

    uint32_t data_start = tmp.reserved_sectors + (uint32_t)tmp.fat_count * tmp.fat_size;
    if (tmp.sectors <= data_start) return 0;

    uint32_t clusters = (tmp.sectors - data_start) / tmp.sectors_per_cluster;
    if (clusters + 2 > tmp.fat_size * 128) clusters = tmp.fat_size * 128 - 2;
    if (clusters == 0) return 0;

    bpb = tmp;
    fat_start = bpb.reserved_sectors;
    first_data_sector = data_start;
    total_clusters = clusters;
    next_free_hint = 2;
    current_dir = bpb.root_cluster;
    directory_depth = 0;
    return 1;
}

void init_fs(void)
{
    if (!mount_fs()) kprint("Blad: brak systemu FAT32\n");
}

int fs_mount_live_ramdisk(void)
{
    fs_sync();
    live_ram_reset();
    fs_use_floppy = 0;
    fs_use_cdrom = 0;
    fs_use_usb = 0;
    fs_use_live_ram = 1;
    live_ram_source_sectors = LIVE_RAM_SECTORS;

    if (!mount_fs() || bpb.sectors > live_ram_source_sectors) {
        kprint("[blad] obraz live nie zawiera poprawnego FAT32\n");
        fs_use_live_ram = 0;
        live_ram_reset();
        return -1;
    }
    return 0;
}

int fs_is_live_ramdisk(void)
{
    return fs_use_live_ram;
}

int fs_has_live_image(void)
{
    return live_ram_source_sectors != 0;
}

int fs_read_live_image_sectors(uint32_t lba, uint32_t count, void *buffer)
{
    if (!live_ram_source_sectors || !buffer || count == 0 ||
        lba >= live_ram_source_sectors || count > live_ram_source_sectors - lba) return -1;

    const uint8_t *source = (const uint8_t *)(LIVE_RAM_IMAGE_BASE + lba * SECTOR_SIZE);
    uint8_t *destination = (uint8_t *)buffer;
    for (uint32_t i = 0; i < count * SECTOR_SIZE; i++) destination[i] = source[i];
    return 0;
}

int fs_set_device_live_ramdisk(void)
{
    if (!live_ram_source_sectors) return -1;
    fs_sync();
    fs_use_floppy = 0;
    fs_use_cdrom = 0;
    fs_use_usb = 0;
    fs_use_live_ram = 1;
    if (!mount_fs() || bpb.sectors > live_ram_source_sectors) {
        fs_use_live_ram = 0;
        return -1;
    }
    return 0;
}

void fs_set_device_floppy(int use_floppy)
{
    fs_sync();
    fs_use_live_ram = 0;
    fs_use_floppy = (uint8_t)(use_floppy ? 1 : 0);
    mount_fs();
}

int fs_is_floppy(void)
{
    return fs_use_floppy;
}

void fs_set_device_cdrom(int use_cdrom)
{
    fs_sync();
    fs_use_live_ram = 0;
    fs_use_cdrom = (uint8_t)(use_cdrom ? 1 : 0);
    fat_cache_lba = INVALID_LBA;
    bcache_invalidate_all();
    directory_depth = 0;
    current_dir = use_cdrom ? 0 : bpb.root_cluster;
}

int fs_is_cdrom(void)
{
    return fs_use_cdrom;
}

void fs_set_device_usb(int use_usb)
{
    fs_sync();
    fs_use_live_ram = 0;
    fs_use_usb = (uint8_t)(use_usb ? 1 : 0);
    if (use_usb) {
        fs_use_floppy = 0;
        fs_use_cdrom = 0;
    }
    mount_fs();
}

int fs_is_usb(void)
{
    return fs_use_usb;
}

/* ------------------------------------------------------------------ */
/*  Surowe sektory                                                    */
/* ------------------------------------------------------------------ */

void read_sector(uint32_t sector, char *buffer)
{
    fat_flush_cache();
    dev_read(sector, 1, buffer);
}

void write_sector(uint32_t sector, const char *buffer)
{
    if (fs_use_cdrom) return;
    fat_cache_invalidate();
    dev_write(sector, 1, buffer);
    if (!fs_use_floppy && !fs_use_usb && !fs_use_live_ram) ata_flush();
}

/* ------------------------------------------------------------------ */
/*  Pliki i katalogi                                                  */
/* ------------------------------------------------------------------ */

int create_file(const char *name, uint32_t size)
{
    char sector[SECTOR_SIZE];
    uint32_t sector_number, first = 0;
    struct fat32_entry *entry;
    if (fs_use_cdrom || !FS_READY()) return -1;
    if (find_entry(name, current_dir, sector, &sector_number)) return -1;

    uint32_t cb = (uint32_t)bpb.sectors_per_cluster * SECTOR_SIZE;
    uint32_t needed = size / cb + (size % cb != 0);
    if (needed && resize_chain(&first, needed) != 0) {
        fs_sync();
        return -1;
    }

    entry = new_entry(name, 0x20, sector, &sector_number);
    if (!entry) {
        free_chain(first);
        fs_sync();
        return -1;
    }
    set_entry_cluster(entry, first);
    entry->size = size;
    dev_write(sector_number, 1, sector);

    uint32_t c = first;
    for (uint32_t n = 0; n < needed && is_valid_cluster(c); n++) {
        zero_cluster(c);
        c = fat_entry(c);
    }
    fs_sync();
    return 0;
}

int read_file(const char *name, char *buffer, uint32_t size)
{
    if (fs_use_cdrom) {
        unsigned long long odczytano = 0;
        if (!plyty_read_file(name, buffer, size, &odczytano)) return -1;
        return (int)odczytano;
    }
    char sector[SECTOR_SIZE];
    uint32_t sector_number, done = 0, cluster, file_size;
    struct fat32_entry *entry;
    if (!FS_READY()) return -1;
    entry = find_entry(name, current_dir, sector, &sector_number);
    if (!entry || (entry->attributes & 0x10)) return -1;
    file_size = entry->size;
    cluster = entry_cluster(entry);
    if (size > file_size) size = file_size;

    uint32_t cb = (uint32_t)bpb.sectors_per_cluster * SECTOR_SIZE;
    while (done < size && is_valid_cluster(cluster)) {
        uint32_t remaining = size - done, covered = cb, last = cluster, next;
        while (covered < remaining) {
            next = fat_entry(last);
            if (next != last + 1 || !is_valid_cluster(next)) break;
            last = next;
            covered += cb;
        }
        uint32_t bytes = covered < remaining ? covered : remaining;
        uint32_t full = bytes / SECTOR_SIZE, tail = bytes % SECTOR_SIZE;
        uint32_t lba = cluster_sector(cluster);
        if (full && dev_read(lba, full, buffer + done)) break;
        if (tail) {
            if (dev_read(lba + full, 1, sector)) break;
            for (uint32_t i = 0; i < tail; i++) buffer[done + full * SECTOR_SIZE + i] = sector[i];
        }
        done += bytes;
        cluster = fat_entry(last);
    }
    return (int)done;
}

/* Czyta zakres pliku bez buforowania calej zawartosci w RAM.
 * Pelne sektory w obrebie klastra czytane sa hurtem. */
int fs_read_file_at(const char *name, uint32_t offset, char *buffer, uint32_t size)
{
    char sector[SECTOR_SIZE];
    uint32_t sector_number, cluster, file_size, cluster_bytes;
    struct fat32_entry *entry;
    if (!name || !buffer || fs_use_cdrom || !FS_READY()) return -1;
    entry = find_entry(name, current_dir, sector, &sector_number);
    if (!entry || (entry->attributes & 0x10)) return -1;
    file_size = entry->size;
    if (offset >= file_size || size == 0) return 0;
    if (size > file_size - offset) size = file_size - offset;
    cluster = entry_cluster(entry);
    cluster_bytes = (uint32_t)bpb.sectors_per_cluster * SECTOR_SIZE;
    while (offset >= cluster_bytes && is_valid_cluster(cluster)) {
        offset -= cluster_bytes;
        cluster = fat_entry(cluster);
    }
    uint32_t done = 0;
    while (done < size && is_valid_cluster(cluster)) {
        uint32_t sec_idx = offset / SECTOR_SIZE;
        uint32_t in_sec  = offset % SECTOR_SIZE;
        uint32_t lba     = cluster_sector(cluster) + sec_idx;
        uint32_t left    = size - done;

        if (in_sec == 0 && left >= SECTOR_SIZE) {
            uint32_t full = left / SECTOR_SIZE;
            uint32_t room = bpb.sectors_per_cluster - sec_idx;
            if (full > room) full = room;
            if (dev_read(lba, full, buffer + done)) break;
            done   += full * SECTOR_SIZE;
            offset += full * SECTOR_SIZE;
        } else {
            uint32_t take = SECTOR_SIZE - in_sec;
            if (take > left) take = left;
            if (dev_read(lba, 1, sector)) break;
            for (uint32_t i = 0; i < take; i++) buffer[done + i] = sector[in_sec + i];
            done   += take;
            offset += take;
        }
        if (offset >= cluster_bytes) {
            offset = 0;
            cluster = fat_entry(cluster);
        }
    }
    return (int)done;
}

int fs_get_file_size(const char *name)
{
    if (!name) return -1;

    if (fs_use_cdrom) {
        struct plyty_wpis entry;
        if (!plyty_find_file(name, &entry) || entry.katalog ||
            entry.rozmiar > 0x7FFFFFFFULL)
            return -1;
        return (int)entry.rozmiar;
    }

    if (!FS_READY()) return -1;
    char sector[SECTOR_SIZE];
    uint32_t sector_number;
    struct fat32_entry *entry = find_entry(name, current_dir, sector, &sector_number);
    if (!entry || (entry->attributes & 0x10) || entry->size > 0x7FFFFFFFU)
        return -1;
    return (int)entry->size;
}

int write_file(const char *name, const char *data, uint32_t size)
{
    char directory_sector[SECTOR_SIZE];
    char tail_sector[SECTOR_SIZE];
    uint32_t sector_number, cluster, first, done = 0;
    struct fat32_entry *entry;
    if (fs_use_cdrom || !FS_READY()) return -1;
    entry = find_entry(name, current_dir, directory_sector, &sector_number);
    if (!entry || (entry->attributes & 0x10)) return -1;

    uint32_t cb = (uint32_t)bpb.sectors_per_cluster * SECTOR_SIZE;
    uint32_t needed = size / cb + (size % cb != 0);

    first = entry_cluster(entry);
    if (resize_chain(&first, needed) != 0) {
        fs_sync();
        return -1;
    }

    cluster = first;
    while (done < size) {
        if (!is_valid_cluster(cluster)) {
            fs_sync();
            return -1;
        }
        uint32_t remaining = size - done, covered = cb, last = cluster, next;
        while (covered < remaining) {
            next = fat_entry(last);
            if (next != last + 1 || !is_valid_cluster(next)) break;
            last = next;
            covered += cb;
        }
        uint32_t bytes = covered < remaining ? covered : remaining;
        uint32_t full = bytes / SECTOR_SIZE, tail = bytes % SECTOR_SIZE;
        uint32_t lba = cluster_sector(cluster);
        if (full && dev_write(lba, full, data + done)) {
            fs_sync();
            return -1;
        }
        if (tail) {
            for (uint32_t i = 0; i < SECTOR_SIZE; i++)
                tail_sector[i] = i < tail ? data[done + full * SECTOR_SIZE + i] : 0;
            if (dev_write(lba + full, 1, tail_sector)) {
                fs_sync();
                return -1;
            }
        }
        done += bytes;
        cluster = fat_entry(last);
    }

    set_entry_cluster(entry, first);
    entry->size = size;
    dev_write(sector_number, 1, directory_sector);
    fs_sync();
    return 0;
}

int create_dir(const char *name)
{
    char sector[SECTOR_SIZE], buf[SECTOR_SIZE];
    uint32_t sector_number, cluster;
    struct fat32_entry *entry;
    if (fs_use_cdrom || !FS_READY()) return -1;
    if (find_entry(name, current_dir, sector, &sector_number)) return -1;

    cluster = alloc_cluster();
    if (!cluster) {
        fs_sync();
        return -1;
    }
    entry = new_entry(name, 0x10, sector, &sector_number);
    if (!entry) {
        free_chain(cluster);
        fs_sync();
        return -1;
    }
    set_entry_cluster(entry, cluster);
    dev_write(sector_number, 1, sector);

    for (uint32_t i = 0; i < SECTOR_SIZE; i++) buf[i] = 0;
    struct fat32_entry *d = (struct fat32_entry *)buf;
    for (uint32_t i = 0; i < 11; i++) {
        d[0].name[i] = ' ';
        d[1].name[i] = ' ';
    }
    d[0].name[0] = '.';
    d[1].name[0] = '.';
    d[1].name[1] = '.';
    d[0].attributes = 0x10;
    d[1].attributes = 0x10;
    set_entry_cluster(&d[0], cluster);
    set_entry_cluster(&d[1], current_dir == bpb.root_cluster ? 0 : current_dir);
    dev_write(cluster_sector(cluster), 1, buf);
    fs_sync();
    return 0;
}

int delete_file(const char *name)
{
    char sector[SECTOR_SIZE];
    uint32_t sector_number;
    struct fat32_entry *e = 0;
    struct dir_ref ref;
    if (fs_use_cdrom || !FS_READY()) return -1;
    if (find_entry_ex(name, current_dir, sector, &sector_number, &e, &ref) != 1) return -1;

    uint32_t cluster = entry_cluster(e);
    if ((e->attributes & 0x10) && !dir_is_empty(cluster)) return -1;
    free_chain(cluster);
    e->name[0] = (char)0xE5;
    dev_write(sector_number, 1, sector);
    dir_mark_lfn_deleted(&ref);
    fs_sync();
    return 0;
}

/* Wypisanie zawartosci biezacego katalogu (albo plyty CD). */
int fs_list_current(struct fs_entry_info *entries, int capacity)
{
    if (fs_use_cdrom) {
        struct plyty_wpis pentries[24];
        unsigned int liczba = 0;
        if (!plyty_list_root(pentries, capacity > 24 ? 24 : capacity, &liczba)) return -1;
        int count = (int)liczba;
        for (int i = 0; i < count; i++) {
            uint32_t j = 0;
            while (pentries[i].nazwa[j] && j < 12) {
                entries[i].name[j] = pentries[i].nazwa[j];
                j++;
            }
            entries[i].name[j] = 0;
            entries[i].is_directory = pentries[i].katalog;
        }
        return count;
    }
    struct dir_iter it;
    struct fat32_entry *e;
    char name[LFN_NAME_BUF];
    int count = 0;
    if (!FS_READY()) return 0;
    dir_begin(&it, current_dir);
    while ((e = dir_next_named(&it, name, sizeof name))) {
        if (e->name[0] == 0) break;
        if (count >= capacity) break;
        copy_name(entries[count].name, sizeof entries[count].name, name);
        entries[count].is_directory = (e->attributes & 0x10) != 0;
        count++;
    }
    return count;
}

int ls(const char *dir)
{
    if (fs_use_cdrom) {
        struct fs_entry_info list[24];
        int n = fs_list_current(list, 24);
        for (int i = 0; i < n; i++) kprint("%s\n", list[i].name);
        return 0;
    }
    char sector[SECTOR_SIZE];
    uint32_t sector_number, directory = current_dir;
    struct dir_iter it;
    struct fat32_entry *e;
    char name[LFN_NAME_BUF];
    if (!FS_READY()) return -1;
    if (dir && *dir) {
        e = find_entry(dir, current_dir, sector, &sector_number);
        if (!e || !(e->attributes & 0x10)) return -1;
        directory = entry_cluster(e);
        if (directory < 2) directory = bpb.root_cluster;
    }
    dir_begin(&it, directory);
    while ((e = dir_next_named(&it, name, sizeof name))) {
        if (e->name[0] == 0) break;
        kprint("%s\n", name);
    }
    return 0;
}

int cd(const char *dir)
{
    if (fs_use_cdrom) return 0;
    char sector[SECTOR_SIZE];
    uint32_t sector_number;
    struct fat32_entry *entry;
    if (!FS_READY()) return -1;

    if (dir[0] == '/') {
        current_dir = bpb.root_cluster;
        directory_depth = 0;
        return 0;
    }
    if (dir[0] == '.' && dir[1] == 0) return 0;
    if (dir[0] == '.' && dir[1] == '.' && dir[2] == 0) {
        if (directory_depth == 0) current_dir = bpb.root_cluster;
        else current_dir = directory_stack[--directory_depth];
        return 0;
    }

    entry = find_entry(dir, current_dir, sector, &sector_number);
    if (!entry || !(entry->attributes & 0x10) || directory_depth >= 16) return -1;
    directory_stack[directory_depth++] = current_dir;
    current_dir = entry_cluster(entry);
    if (current_dir < 2) current_dir = bpb.root_cluster;
    return 0;
}

void fs_reset_directory(void)
{
    current_dir = bpb.root_cluster;
    directory_depth = 0;
}

int fs_parent_directory(void)
{
    return cd("..");
}

uint32_t fs_get_current_dir(void)
{
    return current_dir;
}

void fs_set_current_dir(uint32_t dir)
{
    current_dir = dir;
    directory_depth = 0;
}

uint32_t fs_fat_next(uint32_t cluster)
{
    return fat_entry(cluster);
}

void fs_read_sector(uint32_t sector, char *buffer)
{
    read_sector(sector, buffer);
}

void fs_write_sector(uint32_t sector, const char *buffer)
{
    write_sector(sector, buffer);
}

uint32_t fs_alloc_cluster(void)
{
    uint32_t c = alloc_cluster();
    fs_sync();
    return c;
}

uint32_t fs_cluster_sector(uint32_t cluster)
{
    return cluster_sector(cluster);
}

struct fat32_entry *fs_find_entry(const char *name, char *sector, uint32_t *sector_number)
{
    return find_entry(name, current_dir, sector, sector_number);
}

static int name_of_child(uint32_t parent, uint32_t child, char *out, uint32_t cap)
{
    struct dir_iter it;
    struct fat32_entry *e;
    dir_begin(&it, parent);
    while ((e = dir_next_named(&it, out, cap))) {
        if (e->name[0] == 0) break;
        if (!(e->attributes & 0x10)) continue;
        if (entry_cluster(e) == child) return 1;
    }
    return 0;
}

void fs_get_current_dir_name(char *buf)
{
    uint32_t chain[17], pos = 0;
    buf[0] = '/';
    buf[1] = 0;
    if (fs_use_cdrom || !FS_READY() || directory_depth == 0) return;

    for (uint32_t i = 0; i < directory_depth; i++) chain[i] = directory_stack[i];
    chain[directory_depth] = current_dir;

    for (uint32_t i = 1; i <= directory_depth; i++) {
        char name[LFN_NAME_BUF];
        if (!name_of_child(chain[i - 1], chain[i], name, sizeof name)) {
            name[0] = '?';
            name[1] = 0;
        }
        uint32_t len = 0;
        while (name[len]) len++;
        if (pos + 1 + len >= 127) break;
        buf[pos++] = '/';
        for (uint32_t k = 0; k < len; k++) buf[pos++] = name[k];
    }
    buf[pos] = 0;
}

/* ------------------------------------------------------------------ */
/*  Numerowany zapis plikow (obrazy z przegladarki)                   */
/* ------------------------------------------------------------------ */

/* Pierwsza wolna nazwa "N.ext" w biezacym katalogu. Zwraca N albo -1.
 * Blad odczytu katalogu tez daje -1 (nie zgadujemy, ze miejsce jest wolne). */
int fs_wolna_nazwa_numerowana(const char *ext, char out[13])
{
    char sector[SECTOR_SIZE];
    uint32_t sector_number;
    struct fat32_entry *e = 0;
    if (fs_use_cdrom || !FS_READY() || !ext || !ext[0]) return -1;

    for (uint32_t n = 1; n <= 9999; n++) {
        char rev[8];
        int r = 0, p = 0;
        uint32_t v = n;
        while (v) {
            rev[r++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (r) out[p++] = rev[--r];
        out[p++] = '.';
        for (int i = 0; ext[i] && i < 3 && p < 12; i++) out[p++] = ext[i];
        out[p] = 0;

        int found = find_entry_ex(out, current_dir, sector, &sector_number, &e, 0);
        if (found == 0) return (int)n;
        if (found < 0) return -1;
    }
    return -1;
}

/* Tworzy plik name z danymi. Tworzy pusty wpis, a write_file sam rozszerza
 * lancuch klastrow i zapisuje dane tylko raz (bez wstepnego zerowania).
 * Przy bledzie zapisu usuwa niedokonczony plik. Zwraca 0 przy sukcesie. */
int fs_zapisz_nowy_plik(const char *name, const char *data, uint32_t size)
{
    if (create_file(name, 0) != 0) return -1;
    if (size && write_file(name, data, size) != 0) {
        delete_file(name);
        return -1;
    }
    return 0;
}

/* Pojemnosc biezacego woluminu w sektorach po 512 B.
 * Liczy wolne klastry, czytajac pierwsza kopie FAT wprost z urzadzenia
 * (bez zmiany biezacego katalogu i bez zasmiecania cache). Zwraca 0 przy sukcesie. */
int fs_statystyki_sektory(uint32_t *calkowite, uint32_t *wolne)
{
    char buf[SECTOR_SIZE];
    uint32_t wolne_klastry = 0;
    uint32_t last;
    if (!calkowite || !wolne || fs_use_cdrom || !FS_READY()) return -1;

    fat_flush_cache();
    last = total_clusters + 2;
    for (uint32_t s = 0; s < bpb.fat_size; s++) {
        if (s * 128 >= last) break;
        if (dev_read_raw(fat_start + s, 1, buf)) return -1;
        for (uint32_t i = 0; i < 128; i++) {
            uint32_t c = s * 128 + i;
            const uint8_t *p = (const uint8_t *)buf + i * 4;
            uint32_t v;
            if (c < 2) continue;
            if (c >= last) break;
            v = ((uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24)) & 0x0FFFFFFFu;
            if (v == FAT32_FREE) wolne_klastry++;
        }
    }
    *calkowite = total_clusters * bpb.sectors_per_cluster;
    *wolne = wolne_klastry * bpb.sectors_per_cluster;
    return 0;
}