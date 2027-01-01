/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/sys/syscall.h>
#include <kernel/memory/paging.h>
#include <graphics/rysowanie.h>
#include <graphics/okno.h>
#include <graphics/czcionka.h>
#include <include/printf/kprint.h>
#include <fs/system_plikow.h>
#include <kernel/core/proces.h>
#include <drivers/input/keyboard.h>
#include <drivers/input/mouse.h>
#include <kernel/loader/loader.h>
#include <kernel/sys/shutdown.h>
#include <kernel/sys/timer.h>
#include <kernel/sys/zegar.h>
#include <kernel/syscalls/random.h>
#include <drivers/usb/keyboard/keyboard.h>
#include <user/tapeta.h>

struct rejestry biezace_rejestry;

static struct open_file_desc {
    uint8_t used;
    uint32_t cluster;
    uint32_t position;
    uint32_t size;
    char name[13];
} open_files[16];

static int alloc_fd(void) {
    for (int i = 0; i < 16; i++) if (!open_files[i].used) return i;
    return -1;
}

static uint32_t align_page(uint32_t value) {
    return (value + PAGE_SIZE - 1U) & ~(PAGE_SIZE - 1U);
}

static uint32_t process_set_brk(struct proces *p, uint32_t requested) {
    if (!p || !p->page_directory || requested < p->heap_start || requested > USER_HEAP_END)
        return 0xFFFFFFFFU;

    uint32_t old = p->heap_break;
    uint32_t old_pages = align_page(old);
    uint32_t new_pages = align_page(requested);
    if (new_pages > old_pages) {
        uint32_t addr = old_pages;
        for (; addr < new_pages; addr += PAGE_SIZE) {
            uint32_t pde_idx = addr >> 22;
            uint32_t *pt;
            if (!(p->page_directory[pde_idx] & PAGE_PRESENT)) {
                pt = (uint32_t *)paging_alloc_frame();
                if (!pt) break;
                for (uint32_t i = 0; i < 1024; i++) pt[i] = 0;
                p->page_directory[pde_idx] = (uint32_t)pt | PAGE_PRESENT | PAGE_READWRITE | PAGE_USER;
            } else {
                pt = (uint32_t *)(p->page_directory[pde_idx] & ~0xFFFU);
            }
            uint32_t pte_idx = (addr >> 12) & 0x3FFU;
            if (pt[pte_idx] & PAGE_PRESENT) continue;
            uint32_t frame = (uint32_t)paging_alloc_frame();
            if (!frame) break;
            pt[pte_idx] = frame | PAGE_PRESENT | PAGE_READWRITE | PAGE_USER;
        }
        if (addr < new_pages) {
            for (uint32_t rollback = old_pages; rollback < addr; rollback += PAGE_SIZE) {
                uint32_t *pt = (uint32_t *)(p->page_directory[rollback >> 22] & ~0xFFFU);
                uint32_t idx = (rollback >> 12) & 0x3FFU;
                if (pt[idx] & PAGE_PRESENT) {
                    paging_free_frame((void *)(pt[idx] & ~0xFFFU));
                    pt[idx] = 0;
                }
            }
            return 0xFFFFFFFFU;
        }
    } else if (new_pages < old_pages) {
        for (uint32_t addr = new_pages; addr < old_pages; addr += PAGE_SIZE) {
            uint32_t pde_idx = addr >> 22;
            if (!(p->page_directory[pde_idx] & PAGE_PRESENT)) continue;
            uint32_t *pt = (uint32_t *)(p->page_directory[pde_idx] & ~0xFFFU);
            uint32_t pte_idx = (addr >> 12) & 0x3FFU;
            if (pt[pte_idx] & PAGE_PRESENT) {
                paging_free_frame((void *)(pt[pte_idx] & ~0xFFFU));
                pt[pte_idx] = 0;
            }
        }
    }
    p->heap_break = requested;
    return requested;
}

#define KOLO_SRODEK_X 250
#define KOLO_SRODEK_Y 80
#define KOLO_PROMIEN 40

static uint32_t pierwiastkuj(uint32_t n)
{
    if (n == 0) return 0;
    uint32_t x = n;
    uint32_t y = (x + 1) / 2;
    while (y < x) {
        x = y;
        y = (x + n / x) / 2;
    }
    return x;
}

static int kat_xy(int dx, int dy)
{
    if (dx == 0 && dy == 0) return 0;
    int ax = dx < 0 ? -dx : dx;
    int ay = dy < 0 ? -dy : dy;
    int kat;
    if (ax >= ay) {
        int baza = (ay * 45) / ax;
        if (dx >= 0 && dy >= 0) kat = baza;
        else if (dx < 0 && dy >= 0) kat = 180 - baza;
        else if (dx < 0 && dy < 0) kat = 180 + baza;
        else kat = 360 - baza;
    } else {
        int baza = 90 - (ax * 45) / ay;
        if (dx >= 0 && dy >= 0) kat = baza;
        else if (dx < 0 && dy >= 0) kat = 180 - baza;
        else if (dx < 0 && dy < 0) kat = 180 + baza;
        else kat = 360 - baza;
    }
    if (kat == 360) kat = 0;
    return kat;
}

static uint32_t hsv_na_xrgb(int h, uint32_t s, uint32_t v)
{
    uint32_t c = (v * s) / 255;
    uint32_t sektor = (uint32_t)h / 60;
    uint32_t f = (uint32_t)h % 60;
    uint32_t r, g, b;
    switch (sektor) {
    case 0: r = c; g = (c * f) / 60; b = 0; break;
    case 1: r = (c * (60 - f)) / 60; g = c; b = 0; break;
    case 2: r = 0; g = c; b = (c * f) / 60; break;
    case 3: r = 0; g = (c * (60 - f)) / 60; b = c; break;
    case 4: r = (c * f) / 60; g = 0; b = c; break;
    default: r = c; g = 0; b = (c * (60 - f)) / 60; break;
    }
    uint32_t m = v - c;
    r += m;
    g += m;
    b += m;
    return (r << 16) | (g << 8) | b;
}

void tapeta_picker_rysuj(int x, int y, int szerokosc, int wysokosc)
{
    static const uint32_t kolory[] = {
        0x001E293B, 0x00334155, 0x00E74C3C, 0x0027AE60,
        0x003B82F6, 0x0010B981, 0x00EF4444, 0x00FBBF24
    };
    int srodek_x = x + KOLO_SRODEK_X - 8;
    int srodek_y = y + KOLO_SRODEK_Y - 30;
    int granica = (KOLO_PROMIEN - 1) * (KOLO_PROMIEN - 1);
    (void)szerokosc;
    (void)wysokosc;
    rysuj_tekst_chicago(x, y, "WYBIERZ TAPETE", 0x00000000);
    uint32_t kolor_ciemnej = tapeta_czy_jasna() ? 0x00C0C0C0 : 0x003B82F6;
    uint32_t kolor_jasnej = tapeta_czy_jasna() ? 0x003B82F6 : 0x00C0C0C0;
    rysuj_prostokat(x + 8, y + 100, 144, 24, kolor_ciemnej);
    rysuj_tekst_chicago(x + 18, y + 108, "CIEMNA", 0x00000000);
    rysuj_prostokat(x + 176, y + 100, 144, 24, kolor_jasnej);
    rysuj_tekst_chicago(x + 186, y + 108, "JASNA", 0x00000000);
    for (int indeks = 0; indeks < 8; indeks++)
        rysuj_prostokat(x + 8 + (indeks % 4) * 32, y + 18 + (indeks / 4) * 32, 24, 24, kolory[indeks]);
    for (int dy = -KOLO_PROMIEN; dy <= KOLO_PROMIEN; dy++) {
        for (int dx = -KOLO_PROMIEN; dx <= KOLO_PROMIEN; dx++) {
            uint32_t r2 = (uint32_t)(dx * dx + dy * dy);
            if (r2 > (uint32_t)(KOLO_PROMIEN * KOLO_PROMIEN)) continue;
            if (r2 > (uint32_t)granica) {
                rysuj_piksel(srodek_x + dx, srodek_y + dy, 0x00000000);
                continue;
            }
            uint32_t r = pierwiastkuj(r2);
            int h = kat_xy(dx, dy);
            uint32_t nasycenie = r * 255 / KOLO_PROMIEN;
            rysuj_piksel(srodek_x + dx, srodek_y + dy, hsv_na_xrgb(h, nasycenie, 255));
        }
    }
}

void tapeta_picker_klik(int x, int y)
{
    static const uint32_t kolory[] = {
        0x001E293B, 0x00334155, 0x00E74C3C, 0x0027AE60,
        0x003B82F6, 0x0010B981, 0x00EF4444, 0x00FBBF24
    };
    int kolumna;
    int wiersz;
    if (y >= 130 && y < 154) {
        if (x >= 16 && x < 160 && tapeta_ustaw_obraz(0)) tapeta_zapisz();
        else if (x >= 184 && x < 328 && tapeta_ustaw_obraz(1)) tapeta_zapisz();
        return;
    }
    if (x >= 16 && x < 144 && y >= 48 && y < 112) {
        kolumna = (x - 16) / 32;
        wiersz = (y - 48) / 32;
        if (kolumna >= 0 && kolumna < 4 && wiersz >= 0 && wiersz < 2) {
            ustaw_kolor_tapety(kolory[wiersz * 4 + kolumna]);
            tapeta_zapisz();
        }
        return;
    }
    int dx = x - KOLO_SRODEK_X;
    int dy = y - KOLO_SRODEK_Y;
    uint32_t r2 = (uint32_t)(dx * dx + dy * dy);
    if (r2 > (uint32_t)(KOLO_PROMIEN * KOLO_PROMIEN)) return;
    uint32_t r = pierwiastkuj(r2);
    int h = kat_xy(dx, dy);
    uint32_t nasycenie = r * 255 / KOLO_PROMIEN;
    ustaw_kolor_tapety(hsv_na_xrgb(h, nasycenie, 255));
    tapeta_zapisz();
}

static struct okno *pobierz_okno_procesu(int handle)
{
    struct proces *p = proces_aktualny();
    if (!p) return 0;
    if (handle < 0 || handle >= MAX_OKNA_PROCESU) return 0;
    if (!p->okna_uzyte[handle]) return 0;
    return &p->okna[handle];
}

static int znajdz_wolny_slot_okna(void)
{
    struct proces *p = proces_aktualny();
    if (!p) return -1;
    for (int i = 0; i < MAX_OKNA_PROCESU; i++) {
        if (!p->okna_uzyte[i]) return i;
    }
    return -1;
}

uint32_t syscall_handler(void)
{
    uint32_t eax = biezace_rejestry.eax;
    uint32_t ebx = biezace_rejestry.ebx;
    uint32_t ecx = biezace_rejestry.ecx;
    uint32_t edx = biezace_rejestry.edx;
    uint32_t esi = biezace_rejestry.esi;
    uint32_t edi = biezace_rejestry.edi;

    switch (eax) {
        case SYSCALL_TAPETA_ZMIEŃ:
            ustaw_kolor_tapety((uint32_t)ebx);
            tapeta_zapisz();
            return 0;
        case SYSCALL_TAPETA_POBIERZ:
            return pobierz_kolor_tapety();
        case SYSCALL_EKRAN_CZYŚĆ:
            wypelnij_ekran((uint32_t)ebx);
            kursor_graficzny_odswiez();
            return 0;
        case SYSCALL_EKRAN_PIKSEL:
            rysuj_piksel((int)ebx, (int)ecx, (uint32_t)edx);
            kursor_graficzny_odswiez();
            return 0;
        case SYSCALL_EKRAN_PROSTOKĄT:
            rysuj_prostokat((int)ebx, (int)ecx, (int)edx, (int)esi, (uint32_t)edi);
            kursor_graficzny_odswiez();
            return 0;
        case SYSCALL_TEKST_RYSUJ:
            if (!wskaznik_uzytkownika_prawidlowy((const void *)edx))
                return 0xFFFFFFFF;
            rysuj_tekst_chicago((int)ebx, (int)ecx, (const char *)edx, (uint32_t)esi);
            kursor_graficzny_odswiez();
            return 0;
        case SYSCALL_OKNO_STWÓRZ: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)edi))
                return 0xFFFFFFFF;
            if ((int)edx <= 0 || (int)esi <= 0 || edx > 16384U || esi > 16384U)
                return 0xFFFFFFFF;
            int slot = znajdz_wolny_slot_okna();
            if (slot < 0) return 0xFFFFFFFF;
            struct proces *proc = proces_aktualny();
            if (!proc) return 0xFFFFFFFF;
            char *title = proc->okno_tytuly[slot];
            const char *user_title = (const char *)edi;
            uint32_t i;
            for (i = 0; i + 1U < MAX_DLUGOSC_TYTULU_OKNA; i++) {
                uint32_t address = edi + i;
                if (address < edi || !wskaznik_uzytkownika_prawidlowy((const void *)address))
                    return 0xFFFFFFFF;
                title[i] = user_title[i];
                if (!title[i]) break;
            }
            title[MAX_DLUGOSC_TYTULU_OKNA - 1U] = 0;
            struct okno *okno = &proc->okna[slot];
            okno_stworz(okno, (int)ebx, (int)ecx, (int)edx, (int)esi, title, 0);
            /* Menedzer okien moze odmowic dodania okna, np. przy braku pamieci. */
            if (!okno->otwarte) return 0xFFFFFFFF;
            proc->okna_uzyte[slot] = 1;
            return slot;
        }
        case SYSCALL_OKNO_RYSUJ: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            if (!okno->otwarte) {
                struct proces *proc = proces_aktualny();
                if (proc && ebx < MAX_OKNA_PROCESU) proc->okna_uzyte[ebx] = 0;
                return 0xFFFFFFFF;
            }
            okno_narysuj(okno);
            kursor_graficzny_odswiez();
            return 0;
        }
        case SYSCALL_OKNO_POBIERZ_STAN: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            if (!okno->otwarte) {
                struct proces *proc = proces_aktualny();
                if (proc && ebx < MAX_OKNA_PROCESU) proc->okna_uzyte[ebx] = 0;
                return 0xFFFFFFFF;
            }
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ecx) ||
                ecx > USER_MEM_END - 5U * sizeof(uint32_t))
                return 0xFFFFFFFF;
            uint32_t *state = (uint32_t *)ecx;
            state[0] = (uint32_t)okno->x;
            state[1] = (uint32_t)okno->y;
            state[2] = (uint32_t)okno->szerokosc;
            state[3] = (uint32_t)okno->wysokosc;
            state[4] = (okno->zminimalizowane ? 1U : 0U) |
                       (okno->zmaksymalizowane ? 2U : 0U);
            return 0;
        }
        case SYSCALL_OKNO_ZAMKNIJ: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            okno_zamknij(okno);
            struct proces *proc = proces_aktualny();
            if (proc) proc->okna_uzyte[ebx] = 0;
            return 0;
        }
        case SYSCALL_OKNO_PIKSEL: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            int x = (int)ecx;
            int y = (int)edx;
            uint32_t color = (uint32_t)esi;
            if (x < 0 || x >= okno->szerokosc - 16 || y < 22 || y >= okno->wysokosc - 2)
                return 0xFFFFFFFF;
            rysuj_piksel(okno->x + 8 + x, okno->y + 30 + y, color);
            kursor_graficzny_odswiez();
            return 0;
        }
        case SYSCALL_OKNO_PROSTOKAT: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            int x = (int)ecx;
            int y = (int)edx;
            int w = (int)esi;
            int h = (int)edi;
            if (x < 0 || y < 22 || x + w > okno->szerokosc - 16 || y + h > okno->wysokosc - 2)
                return 0xFFFFFFFF;
            rysuj_prostokat(okno->x + 8 + x, okno->y + 30 + y, w, h, 0);
            kursor_graficzny_odswiez();
            return 0;
        }
        case SYSCALL_OKNO_TEKST: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            if (!wskaznik_uzytkownika_prawidlowy((const void *)edx))
                return 0xFFFFFFFF;
            int x = (int)ecx;
            int y = (int)edx;
            const char *text = (const char *)esi;
            uint32_t color = (uint32_t)edi;
            if (x < 0 || y < 22 || x >= okno->szerokosc - 16 || y >= okno->wysokosc - 2)
                return 0xFFFFFFFF;
            rysuj_tekst_chicago(okno->x + 8 + x, okno->y + 30 + y, text, color);
            kursor_graficzny_odswiez();
            return 0;
        }
        case SYSCALL_OKNO_KLIK: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            int x = (int)ecx;
            int y = (int)edx;
            if (x < 0 || x >= okno->szerokosc || y < 0 || y >= okno->wysokosc)
                return 0xFFFFFFFF;
            okno_obsluz_klikniecie(okno->x + x, okno->y + y);
            return 0;
        }
        case SYSCALL_OKNO_RUCH: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            int x = (int)ecx;
            int y = (int)edx;
            if (x < 0 || x >= okno->szerokosc || y < 0 || y >= okno->wysokosc)
                return 0xFFFFFFFF;
            okno_obsluz_ruch(okno->x + x, okno->y + y);
            return 0;
        }
        case SYSCALL_MYSZ_POZYCJA: {
            int mx, my;
            mouse_pozycja(&mx, &my);
            return (uint32_t)((mx & 0xFFFF) | ((my & 0xFFFF) << 16));
        }
        case SYSCALL_DRUKUJ:
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            kprint((const char *)ebx);
            return 0;
        case SYSCALL_WRITE_CONSOLE:
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            for (uint32_t i = 0; i < ecx; i++) {
                char c = ((const char *)ebx)[i];
                if (c == '\n') kprint("\n"); else { char tmp[2] = {c, 0}; kprint(tmp); }
            }
            return (uint32_t)ecx;
        case SYSCALL_EXIT:
            proces_zakoncz(proces_pobierz_pid());
            return 0;
        case SYSCALL_BRK:
            {
                struct proces *proc = proces_aktualny();
                if (ebx == 0) return proc ? proc->heap_break : 0xFFFFFFFFU;
                return process_set_brk(proc, ebx);
            }
        case SYSCALL_OPEN: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx)) return 0xFFFFFFFF;
            char sector[512]; uint32_t sector_number = 0;
            struct fat32_entry *entry = fs_find_entry((const char *)ebx, sector, &sector_number);
            if (!entry || (entry->attributes & 0x10)) return -1;
            int fd = alloc_fd();
            if (fd < 0) return -1;
            open_files[fd].used = 1;
            open_files[fd].cluster = ((uint32_t)entry->cluster_high << 16) | entry->cluster_low;
            open_files[fd].position = 0;
            open_files[fd].size = entry->size;
            char name_buf[13]; uint32_t n = 0; const char *s = (const char *)ebx; while (*s && n < 12) { name_buf[n++] = *s++; } name_buf[n] = 0; for (uint32_t i = 0; i < 12; i++) open_files[fd].name[i] = name_buf[i];
            return fd;
        }
        case SYSCALL_READ: {
            if (ebx >= 16 || !open_files[ebx].used) return -1;
            if (!wskaznik_uzytkownika_prawidlowy((void *)ecx)) return 0xFFFFFFFF;
            uint32_t cluster = open_files[ebx].cluster;
            uint32_t pos = open_files[ebx].position;
            uint32_t left = open_files[ebx].size - pos;
            if (left > edx) left = edx;
            uint32_t copied = 0;
            uint32_t skip = pos;
            char sector[512];
            while (cluster >= 2 && cluster < FAT32_EOC && copied < left) {
                uint32_t csec = fs_cluster_sector(cluster);
                fs_read_sector(csec, sector);
                for (uint32_t i = 0; i < 512 && copied < left; i++) {
                    if (skip > 0) { skip--; continue; }
                    ((char *)ecx)[copied++] = sector[i];
                    open_files[ebx].position++;
                }
                cluster = fs_fat_next(cluster);
            }
            return copied;
        }
        case SYSCALL_CLOSE: {
            if (ebx >= 16 || !open_files[ebx].used) return -1;
            open_files[ebx].used = 0;
            return 0;
        }
        case SYSCALL_WRITE_FILE: {
            if (ebx >= 16 || !open_files[ebx].used) return -1;
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ecx)) return 0xFFFFFFFF;
            uint32_t cluster = open_files[ebx].cluster;
            uint32_t pos = open_files[ebx].position;
            uint32_t to_write = edx;
            uint32_t written = 0;
            char sector[512];
            uint32_t cur_cluster = cluster;
            uint32_t skip = pos;
            while (cur_cluster >= 2 && cur_cluster < FAT32_EOC && skip >= 512) {
                skip -= 512;
                cur_cluster = fs_fat_next(cur_cluster);
            }
            while (written < to_write) {
                if (cur_cluster < 2 || cur_cluster >= FAT32_EOC) {
                    cur_cluster = fs_alloc_cluster();
                    if (!cur_cluster) break;
                }
                uint32_t csec = fs_cluster_sector(cur_cluster);
                fs_read_sector(csec, sector);
                uint32_t space = 512 - skip;
                if (space > to_write - written) space = to_write - written;
                for (uint32_t i = 0; i < space; i++) sector[skip + i] = ((const char *)ecx)[written + i];
                fs_write_sector(csec, sector);
                written += space;
                open_files[ebx].position += space;
                skip = 0;
                cur_cluster = fs_fat_next(cur_cluster);
            }
            if (open_files[ebx].position > open_files[ebx].size) open_files[ebx].size = open_files[ebx].position;
            return written;
        }
        case SYSCALL_PROCES_STWORZ: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ecx))
                return 0xFFFFFFFF;
            struct proces *p = proces_stworz(ebx, (const char *)ecx, edx);
            if (!p) return 0xFFFFFFFF;
            return p->pid;
        }
        case SYSCALL_PROCES_ZAKONCZ:
            proces_zakoncz(ebx);
            return 0;
        case SYSCALL_PROCES_YIELD:
            proces_yield();
            return 0;
        case SYSCALL_PROCES_POBIERZ_PID:
            return proces_pobierz_pid();
        case SYSCALL_FS_LIST:
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            return fs_list_current((struct fs_entry_info *)ebx, ecx);
        case SYSCALL_FS_CD:
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            return cd((const char *)ebx);
        case SYSCALL_FS_PWD:
            if (!wskaznik_uzytkownika_prawidlowy((void *)ebx))
                return 0xFFFFFFFF;
            fs_get_current_dir_name((char *)ebx);
            return 0;
        case SYSCALL_FS_RESET_DIR:
            fs_reset_directory();
            return 0;
        case SYSCALL_KLAWIATURA_GETCHAR: {
            char znak = 0;
            uint8_t ctrl = 0;
            if (keyboard_try_getchar(&znak)) {
                ctrl = keyboard_ctrl_pressed();
                return (uint32_t)(unsigned char)znak | ((uint32_t)ctrl << 8);
            }
            return 0xFFFFFFFF;
        }
        case SYSCALL_PROCES_URUCHOM_ELF: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            int pid = proces_zaladuj_elf((const char *)ebx);
            if (pid <= 0) return 0xFFFFFFFF;
            return pid;
        }
        case SYSCALL_TIMER_TICKS:
            return timer_ticks_get();
        case SYSCALL_CLOCK_GET: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            if (ebx > USER_MEM_END - 9U)
                return 0xFFFFFFFF;
            char *out = (char *)ebx;
            if (!zegar_pobierz(out)) return 0;
            return 1;
        }
        case SYSCALL_MOUSE_BUTTONS:
            return mouse_przyciski();
        case SYSCALL_MOUSE_LEFT:
            return mouse_lewy_przycisk();
        case SYSCALL_KEYBOARD_CTRL:
            return keyboard_ctrl_pressed();
        case SYSCALL_KEYBOARD_ALT:
            return keyboard_alt_pressed();
        case SYSCALL_KEYBOARD_SHIFT:
            return keyboard_shift_pressed();
        case SYSCALL_KEYBOARD_WINDOWS:
            return keyboard_windows_pressed();
        case SYSCALL_KEYBOARD_DISCARD:
            keyboard_discard_pending();
            return 0;
        case SYSCALL_SCREEN_SIZE:
            return (uint32_t)((ekran_szerokosc & 0xFFFFU) | ((ekran_wysokosc & 0xFFFFU) << 16));
        case SYSCALL_OKNO_MINIMALIZUJ: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            okno_zminimalizuj(okno);
            return 0;
        }
        case SYSCALL_OKNO_RESTORE: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            if (okno->zminimalizowane) okno_przywroc(okno);
            else if (okno->zmaksymalizowane) okno_przywroc_rozmiar(okno);
            return 0;
        }
        case SYSCALL_OKNO_MAXIMALIZUJ: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            okno_maksymalizuj(okno);
            return 0;
        }
        case SYSCALL_OKNO_CZY_AKTYWNE: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            return okno && okno_czy_aktywne(okno) ? 1U : 0U;
        }
        case SYSCALL_OKNO_USTAW_AKTYWNE: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno) return 0xFFFFFFFF;
            okno_ustaw_aktywne(okno);
            return 0;
        }
        case SYSCALL_PROCESS_SLEEP:
            proces_sleep_until((uint64_t)timer_ticks_get() + ebx);
            return 0;
        case SYSCALL_PROCESS_STATS: {
            struct proces *proc = (ebx == 0) ? proces_aktualny() : proces_find(ebx);
            if (!proc || !wskaznik_uzytkownika_prawidlowy((const void *)ecx) ||
                ecx > USER_MEM_END - 4U * sizeof(uint32_t))
                return 0xFFFFFFFF;
            uint32_t *out = (uint32_t *)ecx;
            out[0] = proc->pid;
            out[1] = (uint32_t)proc->state;
            out[2] = (uint32_t)proc->priority;
            out[3] = proc->cpu;
            return 0;
        }
        case SYSCALL_PROCESS_SET_PRIORITY:
            return proces_set_priority(ebx, (int32_t)ecx) == 0 ? 0U : 0xFFFFFFFFU;
        case SYSCALL_FS_SIZE: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            return (uint32_t)fs_get_file_size((const char *)ebx);
        }
        case SYSCALL_FS_CREATE_FILE: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            return create_file((const char *)ebx, ecx) == 0 ? 0U : 0xFFFFFFFFU;
        }
        case SYSCALL_FS_CREATE_DIR: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            return create_dir((const char *)ebx) == 0 ? 0U : 0xFFFFFFFFU;
        }
        case SYSCALL_FS_DELETE: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            return delete_file((const char *)ebx) == 0 ? 0U : 0xFFFFFFFFU;
        }
        case SYSCALL_FS_WRITE: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx) ||
                !wskaznik_uzytkownika_prawidlowy((const void *)ecx))
                return 0xFFFFFFFF;
            if (edx > USER_MEM_END - ecx)
                return 0xFFFFFFFF;
            return write_file((const char *)ebx, (const char *)ecx, edx) == 0 ? edx : 0xFFFFFFFFU;
        }
        case SYSCALL_RANDOM:
            return random();
        case SYSCALL_RANDOM_BYTES: {
            if (!wskaznik_uzytkownika_prawidlowy((const void *)ebx))
                return 0xFFFFFFFF;
            if (ecx > USER_MEM_END - ebx)
                return 0xFFFFFFFF;
            return random_secure_bytes((uint8_t *)ebx, ecx) == 0 ? ecx : 0xFFFFFFFFU;
        }
        case SYSCALL_SCREEN_REFRESH:
            odswiez_widok();
            return 0;
        case SYSCALL_OKNO_GEOMETRIA: {
            struct okno *okno = pobierz_okno_procesu((int)ebx);
            if (!okno || !wskaznik_uzytkownika_prawidlowy((const void *)ecx) ||
                ecx > USER_MEM_END - 4U * sizeof(uint32_t))
                return 0xFFFFFFFF;
            uint32_t *out = (uint32_t *)ecx;
            out[0] = (uint32_t)okno->x;
            out[1] = (uint32_t)okno->y;
            out[2] = (uint32_t)okno->szerokosc;
            out[3] = (uint32_t)okno->wysokosc;
            return 0;
        }
        case SYSCALL_SHUTDOWN: {
            shutdown();
            return 0;
        }
        default:
            return 0xFFFFFFFF;
    }
}

void syscall_install(void)
{
}

void syscall_zapisz_rejestry(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx, uint32_t esi, uint32_t edi)
{
    biezace_rejestry.eax = eax;
    biezace_rejestry.ebx = ebx;
    biezace_rejestry.ecx = ecx;
    biezace_rejestry.edx = edx;
    biezace_rejestry.esi = esi;
    biezace_rejestry.edi = edi;
}
