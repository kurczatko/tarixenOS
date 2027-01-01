/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/apps/installer.h>
#include <fs/system_plikow.h>
#include <graphics/czcionka.h>
#include <graphics/okno.h>
#include <graphics/rysowanie.h>

#define ELF_MAGIC 0x464C457F
#define INSTALLER_ISO_SECTOR_SIZE 2048U
#define INSTALLER_COPY_ISO_SECTORS 32U
#define INSTALLER_IMAGE_SIZE 67108864ULL

static struct okno okno_instalatora;
static uint8_t instalator_otwarty;
static uint8_t instalator_gotowy;
static char instalator_status[48];
static char instalator_bufor[INSTALLER_COPY_ISO_SECTORS * INSTALLER_ISO_SECTOR_SIZE];

static void instalator_ustaw_status(const char *status)
{
    uint32_t i = 0;
    while (status[i] && i + 1 < sizeof(instalator_status)) {
        instalator_status[i] = status[i];
        i++;
    }
    instalator_status[i] = 0;
}

static void instalator_rysuj(int x, int y, int szerokosc, int wysokosc)
{
    (void)szerokosc;
    (void)wysokosc;
    rysuj_tekst_chicago(x + 16, y + 14, "Instalacja nadpisze caly dysk ATA master.", 0x00000000);
    rysuj_tekst_chicago(x + 16, y + 32, "Wszystkie obecne dane zostana usuniete.", 0x00C00000);
    rysuj_tekst_chicago(x + 16, y + 54, instalator_status, 0x00000000);
    rysuj_przycisk_95(x + 16, y + 80, 176, 26, "ZAINSTALUJ", 0);
    rysuj_przycisk_95(x + 210, y + 80, 100, 26, "ANULUJ", 0);
}

static void instalator_odswiez_status(uint32_t procent)
{
    const char prefix[] = "Postep: ";
    uint32_t i = 0;
    while (prefix[i]) {
        instalator_status[i] = prefix[i];
        i++;
    }
    if (procent >= 100) {
        instalator_status[i++] = '1';
        instalator_status[i++] = '0';
        instalator_status[i++] = '0';
    } else {
        if (procent >= 10) instalator_status[i++] = (char)('0' + procent / 10);
        instalator_status[i++] = (char)('0' + procent % 10);
    }
    instalator_status[i++] = '%';
    instalator_status[i] = 0;
}

static int instalator_kopiuj_obraz(void)
{
    unsigned long long bajty_kopiowane;
    uint32_t sektory_iso;
    uint32_t sektory_dysku;
    uint32_t skopiowano = 0;

    if (!fs_is_live_ramdisk()) {
        instalator_ustaw_status("Blad: uruchom system z ISO.");
        return -1;
    }

    bajty_kopiowane = INSTALLER_IMAGE_SIZE;
    sektory_dysku = fs_primary_ata_sector_count();
    if (!sektory_dysku) {
        instalator_ustaw_status("Blad: nie wykryto dysku ATA master.");
        return -1;
    }
    if (sektory_dysku < bajty_kopiowane / 512U) {
        instalator_ustaw_status("Blad: dysk ATA jest za maly.");
        return -1;
    }

    sektory_iso = (uint32_t)(bajty_kopiowane / INSTALLER_ISO_SECTOR_SIZE);
    instalator_ustaw_status("Kopiowanie obrazu...");
    okno_narysuj(&okno_instalatora);

    while (skopiowano < sektory_iso) {
        uint32_t liczba = sektory_iso - skopiowano;
        if (liczba > INSTALLER_COPY_ISO_SECTORS) liczba = INSTALLER_COPY_ISO_SECTORS;
        if (fs_read_live_image_sectors(skopiowano * 4U, liczba * 4U, instalator_bufor) != 0) {
            fs_primary_ata_flush();
            instalator_ustaw_status("Blad odczytu obrazu ISO.");
            return -1;
        }
        if (fs_primary_ata_write_sectors(skopiowano * 4U, liczba * 4U, instalator_bufor) != 0) {
            fs_primary_ata_flush();
            instalator_ustaw_status("Blad zapisu na dysk ATA.");
            return -1;
        }
        skopiowano += liczba;
        instalator_odswiez_status((uint32_t)(((unsigned long long)skopiowano * 100U) / sektory_iso));
        okno_narysuj(&okno_instalatora);
    }

    fs_primary_ata_flush();
    instalator_ustaw_status("Gotowe. Usun plyte i uruchom ponownie.");
    instalator_gotowy = 0;
    return 0;
}

static void instalator_obsluz_klik(int x, int y)
{
    if (x >= 24 && x < 200 && y >= 110 && y < 136) {
        if (instalator_gotowy) (void)instalator_kopiuj_obraz();
        okno_narysuj(&okno_instalatora);
    } else if (x >= 218 && x < 318 && y >= 110 && y < 136) {
        okno_zamknij(&okno_instalatora);
        instalator_otwarty = 0;
    }
}

void instalator_systemu_otworz(void)
{
    uint32_t sektory_dysku;

    if (instalator_otwarty && okno_instalatora.otwarte) {
        okno_ustaw_aktywne(&okno_instalatora);
        return;
    }

    instalator_gotowy = 0;
    sektory_dysku = fs_primary_ata_sector_count();
    if (!fs_is_live_ramdisk()) {
        instalator_ustaw_status("Blad: uruchom system z ISO.");
    } else if (!sektory_dysku) {
        instalator_ustaw_status("Blad: brak dysku ATA master.");
    } else if (sektory_dysku < INSTALLER_IMAGE_SIZE / 512U) {
        instalator_ustaw_status("Blad: dysk ATA jest za maly.");
    } else {
        instalator_ustaw_status("Dysk ATA master zostanie wymazany.");
        instalator_gotowy = 1;
    }

    okno_stworz(&okno_instalatora, (EKRAN_SZEROKOSC - 360) / 2,
                (EKRAN_WYSOKOSC - 180) / 2, 360, 180,
                "Instalator TarixenOS", instalator_rysuj);
    okno_ustaw_obsluge_klikniecia(&okno_instalatora, instalator_obsluz_klik);
    instalator_otwarty = 1;
}

static int jest_elf(const char *nazwa) {
    char bufor[16];
    int n = read_file(nazwa, bufor, sizeof(bufor));
    if (n < 4) return 0;
    return *(uint32_t *)bufor == ELF_MAGIC;
}

void zainstaluj_pakiet_tsi(const char *nazwa_pliku) {
    char bufor[8192];
    int wynik = read_file(nazwa_pliku, bufor, sizeof(bufor));

    if (wynik < (int)sizeof(struct tsi_header)) {
        return;
    }

    struct tsi_header *header = (struct tsi_header *)bufor;

    if (header->magic != TSI_MAGIC) {
        return;
    }

    if (!header->has_icon || header->icon_size == 0) {
        return;
    }

    uint32_t offset = sizeof(struct tsi_header);
    char *file_data = bufor + offset;
    char *icon_data = file_data + header->data_size;

    if ((int)(offset + header->data_size + header->icon_size) > wynik) {
        return;
    }

    if (create_file(header->target_name, header->data_size) < 0) {
        return;
    }

    if (write_file(header->target_name, file_data, header->data_size) < 0) {
        return;
    }

    char ikona_nazwa[64];
    int i = 0;
    while (header->target_name[i] && i < 60) {
        ikona_nazwa[i] = header->target_name[i];
        i++;
    }
    ikona_nazwa[i++] = '.';
    ikona_nazwa[i++] = 'I';
    ikona_nazwa[i++] = 'C';
    ikona_nazwa[i] = 0;

    fs_reset_directory();
    if (cd("pulpit") != 0) {
        create_dir("pulpit");
        cd("pulpit");
    }

    if (create_file(ikona_nazwa, header->icon_size) < 0) {
        cd("..");
        return;
    }

    write_file(ikona_nazwa, icon_data, header->icon_size);

    if (jest_elf(header->target_name)) {
        char desktop_nazwa[64];
        int j = 0;
        while (header->target_name[j] && j < 60) {
            desktop_nazwa[j] = header->target_name[j];
            j++;
        }
        desktop_nazwa[j] = 0;

        if (create_file(desktop_nazwa, header->data_size) >= 0) {
            write_file(desktop_nazwa, file_data, header->data_size);
        }
    }

    cd("..");
}
