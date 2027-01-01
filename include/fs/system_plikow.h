/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#ifndef SYSTEM_PLIKOW_H
#define SYSTEM_PLIKOW_H

#include <include/printf/types.h>

#define FAT32_ROOT_CLUSTER 2u
#define FAT32_EOC      0x0FFFFFF8u
#define FAT32_EOC_MARK 0x0FFFFFFFu
#define FAT32_FREE     0u

/* Wpis katalogu FAT32 (32 bajty, bez wypelnienia). */
struct fat32_entry {
    char     name[11];
    uint8_t  attributes;
    uint8_t  nt_reserved;
    uint8_t  creation_tenths;
    uint16_t creation_time;
    uint16_t creation_date;
    uint16_t access_date;
    uint16_t cluster_high;
    uint16_t write_time;
    uint16_t write_date;
    uint16_t cluster_low;
    uint32_t size;
} __attribute__((packed));

/* Opis wpisu zwracany przez fs_list_current (nazwa w formacie 8.3 + kropka). */
struct fs_entry_info {
    char name[13];
    int  is_directory;
};

/* Inicjalizacja i wybor urzadzenia */
void init_fs(void);
int  fs_mount_live_ramdisk(void);
int  fs_is_live_ramdisk(void);
int  fs_has_live_image(void);
int  fs_read_live_image_sectors(uint32_t lba, uint32_t count, void *buffer);
int  fs_set_device_live_ramdisk(void);
void fs_set_device_floppy(int use_floppy);
int  fs_is_floppy(void);
void fs_set_device_cdrom(int use_cdrom);
int  fs_is_cdrom(void);
void fs_set_device_usb(int use_usb);
int  fs_is_usb(void);
void fs_sync(void);

/* Surowy dostep do sektorow */
void read_sector(uint32_t sector, char *buffer);
void write_sector(uint32_t sector, const char *buffer);
uint32_t fs_primary_ata_sector_count(void);
int fs_primary_ata_write_sectors(uint32_t sector, uint32_t count, const void *buffer);
void fs_primary_ata_flush(void);

/* Operacje na plikach i katalogach biezacego katalogu */
int  create_file(const char *name, uint32_t size);
int  fs_get_file_size(const char *name);
int  read_file(const char *name, char *buffer, uint32_t size);
int  fs_read_file_at(const char *name, uint32_t offset, char *buffer, uint32_t size);
int  write_file(const char *name, const char *data, uint32_t size);
int  create_dir(const char *name);
int  delete_file(const char *name);
int  fs_list_current(struct fs_entry_info *entries, int capacity);
int  ls(const char *dir);
int  cd(const char *dir);
void fs_reset_directory(void);
int  fs_parent_directory(void);
uint32_t fs_get_current_dir(void);
void fs_set_current_dir(uint32_t dir);
void fs_get_current_dir_name(char *buf);

/* Niskopoziomowe pomocnicze (uzywane przez inne moduly) */
uint32_t fs_fat_next(uint32_t cluster);
void fs_read_sector(uint32_t sector, char *buffer);
void fs_write_sector(uint32_t sector, const char *buffer);
uint32_t fs_alloc_cluster(void);
uint32_t fs_cluster_sector(uint32_t cluster);
struct fat32_entry *fs_find_entry(const char *name, char *sector, uint32_t *sector_number);

/* Numerowane zapisywanie obrazow z przegladarki: 1.png, 2.jpg, ...
 * fs_wolna_nazwa_numerowana: wpisuje w out pierwsza wolna nazwe "N.ext"
 *   (ext bez kropki, max 3 znaki), zwraca N albo -1.
 * fs_zapisz_nowy_plik: tworzy plik name i zapisuje w nim size bajtow;
 *   przy bledzie zapisu usuwa niedokonczony plik. Zwraca 0 przy sukcesie. */
int fs_wolna_nazwa_numerowana(const char *ext, char out[13]);
int fs_zapisz_nowy_plik(const char *name, const char *data, uint32_t size);

#endif
