/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/


#include <drivers/input/keyboard.h>
#include <drivers/plyty_glowne/asus_p4p800.h>
#include <drivers/plyty_glowne/intel_915.h>
#include <drivers/input/mouse.h>
#include <drivers/hid/touchpady/pixa3848.h>
#include <drivers/hid/kamerki/quanta_acer_hd.h>
#include <drivers/usb/core/usb.h>
#include <drivers/usb/core/hid.h>
#include <drivers/usb/mouse/mouse.h>
#include <drivers/usb/keyboard/keyboard.h>
#include <drivers/usb/storage/storage.h>
#include <fs/system_plikow.h>
#include <graphics/rysowanie.h>
#include <graphics/menu_start.h>
#include <graphics/okno.h>
#include <graphics/pulpit.h>
#include <drivers/sound/intel_hd.h>
#include <drivers/sound/ensoniq_es1370.h>
#include <drivers/audio/alc650.h>
#include <drivers/gsm/gsm.h>
#include <net/net.h>
#include <drivers/network/intel_82599es.h>
#include <drivers/storage/floppy.h>
#include <drivers/storage/plyty.h>
#include <drivers/storage/nvme.h>
#include <drivers/sound/pcspeaker.h>
#include <sounds/dzwiek_startowy.h>
#include <drivers/karty_graficzne/intel_uhd.h>
#include <drivers/karty_graficzne/gma_x4500.h>
#include <drivers/karty_graficzne/radeon_hd_8370d.h>
#include <drivers/karty_graficzne/radeon_rx_9070_xt.h>
#include <drivers/karty_graficzne/radeon_hd_6870.h>
#include <drivers/bluetooth/bluetooth.h>
#include <drivers/baterie/bateria.h>
#include <drivers/acpi/acpi.h>
#include <drivers/acpi/acpi_sleep.h>
#include <drivers/karty_graficzne/amd/r6000.h>
#include <drivers/karty_graficzne/nvidia/gtx3070.h>
#include <drivers/karty_graficzne/nvidia/gtx3080.h>
#include <drivers/karty_graficzne/nvidia/gtx3010.h>
#include <drivers/karty_graficzne/nvidia/titanx.h>
#include <drivers/karty_graficzne/nvidia/gtx1010.h>
#include <drivers/karty_graficzne/nvidia/gtx2010.h>
#include <drivers/karty_graficzne/nvidia/gtx760.h>
#include <drivers/karty_graficzne/nvidia/gtx660.h>
#include <drivers/karty_graficzne/nvidia/gtx360.h>
#include <drivers/karty_graficzne/nvidia/gtx560.h>
#include <kernel/sys/zegar.h>
#include <kernel/apps/notatnik.h>
#include <kernel/apps/kalkulator.h>
#include <kernel/apps/malowanie.h>
#include <kernel/apps/telefon.h>
#include <kernel/apps/browser.h>
#include <kernel/memory/gdt.h>
#include <kernel/memory/idt.h>
#include <user/tapeta.h>
#include <user/konta.h>
#include <drivers/karty_graficzne/radeon_rx_9070_xt.h>
#include <graphics/podzespoly.h>
#include <graphics/eksplorator_plikow.h>
#include <kernel/core/proces.h>
#include <kernel/drivers/driver_manager.h>
#include <graphics/hal_gfx.h>
#include <kernel/sys/timer.h>
#include <kernel/sys/pik.h>
#include <drivers/video/qemu_vga.h>
#include <drivers/network/rtl8111h.h>
#include <drivers/internet/rtl8111f.h>
#include <drivers/internet/rtl8111e.h>
#include <drivers/internet/rtl8168b.h>
#include <drivers/internet/rtl8188ce.h>
#include <drivers/internet/mt7921.h>
#include <drivers/network/pcnet.h>
#include <drivers/network/ne1000_isa.h>
#include <drivers/network/virtio_net.h>
#include <drivers/network/virtio_net_legacy.h>
#include <drivers/network/sun_gem.h>
#include <drivers/network/i210.h>
#include <drivers/karty_dzwiekowe/intel_raptorlake_cavs.h>
#include <drivers/kontrolery/intel_rst_vmd.h>
#include <drivers/kontrolery/thunderbolt4.h>
#include <include/printf/kprint.h>
#include <kernel/memory/paging.h>
#include <kernel/security/mem_guard.h>

bool amd_r7_265_driver_init(void);
bool amd_r7_265_driver_detected(void);
bool gtx_1080_ti_driver_init(void);
bool gtx_1080_ti_driver_detected(void);
bool intel_82578dc_driver_init(void);
bool intel_82578dc_driver_detected(void);
bool __attribute__((weak)) amd_hd_4730_driver_init(void) { return false; }
bool __attribute__((weak)) amd_hd_4730_driver_detected(void) { return false; }
bool nvidia_gtx_1060_driver_init(void);
bool nvidia_gtx_1060_driver_detected(void);
bool __attribute__((weak)) nvidia_gtx_1060_driver_init(void) { return false; }
bool __attribute__((weak)) nvidia_gtx_1060_driver_detected(void) { return false; }
int gtx760_init(void);
void gtx760_shutdown(void);
uint8_t gtx760_czy_gotowy(void);
int gtx660_init(void);
void gtx660_shutdown(void);
uint8_t gtx660_czy_gotowy(void);
int gtx560_init(void);
void gtx560_shutdown(void);
uint8_t gtx560_czy_gotowy(void);
int gtx360_init(void);
void gtx360_shutdown(void);
uint8_t gtx360_czy_gotowy(void);
bool gtx_1000_driver_init(void);
bool gtx_1000_driver_detected(void);
bool rx_460_driver_init(void);
bool rx_460_driver_detected(void);
bool touch_driver_init(void);
bool touch_driver_detected(void);
bool quickcam_driver_init(void);
uint8_t quickcam_driver_detected(void);
void quickcam_driver_shutdown(void);
uint8_t quickcam_driver_poll(void);
extern struct okno *aktywne_okno;
extern uint32_t __bss_start;
extern uint32_t __bss_end;

extern uint8_t notatnik_otwarty;
extern struct okno okno_notatnik;
extern uint8_t kalkulator_otwarty;
extern struct okno okno_kalkulator;
extern uint8_t malowanie_otwarty;
extern struct okno okno_malowanie;
extern uint8_t tryb_tworz;
extern struct okno pliki;
extern uint8_t browser_opened;
extern struct okno browser_window;

/* ustawienia.c: wczytuje zapisany rozmiar kursora (KURSOR.CFG) */
extern void ustawienia_wczytaj_kursor(void);

void userspace_uruchom(uint32_t eip, uint32_t esp);
void syscall_install(void);

/* Znak z klawiatury PS/2 albo z USB (PS/2 ma pierwszenstwo). */
static int klawiatura_pobierz_znak(char *znak)
{
    if (keyboard_try_getchar(znak)) return 1;
    return usb_keyboard_try_getchar(znak);
}

/* Czy ktorakolwiek klawiatura ma dane do odczytu. */
static int klawiatura_dane_dostepne(void)
{
    return keyboard_dane_dostepne() || usb_keyboard_dane_dostepne();
}

extern void debug_dialog_otworz(void);

void klawiatura_obsługa_aktywnego_okna(void)
{
    char znak;
    if (!klawiatura_pobierz_znak(&znak)) return;

    uint8_t ctrl = keyboard_ctrl_pressed() || usb_keyboard_ctrl_pressed();
    uint8_t alt = keyboard_alt_pressed() || usb_keyboard_alt_pressed();

    if (notatnik_otwarty && okno_notatnik.otwarte && okno_czy_aktywne(&okno_notatnik) && !okno_notatnik.w_polu_tekstowym) {
        notatnik_obsluz_klawiature_znak(znak);
    } else if (kalkulator_otwarty && okno_kalkulator.otwarte && okno_czy_aktywne(&okno_kalkulator) && okno_kalkulator.w_polu_tekstowym) {
        kalkulator_obsluz_klawiature_znak(znak);
    } else if (malowanie_otwarty && okno_malowanie.otwarte && okno_czy_aktywne(&okno_malowanie)) {
        malowanie_obsluz_klawiature_znak(znak);
    } else if (tryb_tworz && okno_czy_aktywne(&pliki)) {
        eksplorator_plikow_obsluz_klawiature_znak(znak);
    } else if (browser_opened && browser_window.otwarte && okno_czy_aktywne(&browser_window)) {
        browser_handle_keyboard_znak(znak);
    } else if (aktywne_okno && aktywne_okno->otwarte && aktywne_okno->pole_tekstowe_znak) {
        aktywne_okno->pole_tekstowe_znak(aktywne_okno, znak, ctrl);
    }

    if (ctrl && alt && (znak == 'i' || znak == 'I')) {
        podzespoly_otworz();
    }

    if (ctrl && alt && (znak == 'd' || znak == 'D')) {
        menu_start_dock_hover_toggle();
    }

    if (ctrl && alt && (znak == 'p' || znak == 'P')) {
        debug_dialog_otworz();
    }
}

void proces_uruchom_pierwszy(struct proces *p) {
    struct tss *tss = gdt_tss();
    tss->esp0 = p->kernel_stack;
    tss->cr3 = (uint32_t)p->page_directory;

    asm volatile("mov %0, %%cr3" :: "r"(p->page_directory));

    uint32_t eip = p->regs.eip;
    uint32_t esp = p->regs.esp;
    userspace_uruchom(eip, esp);
    kprint("[system] uruchomiono pierwszy proces\n");
}

void __attribute__((section(".text.entry"))) kernel_main(void)
{
    for (uint32_t *bss = &__bss_start; bss < &__bss_end; bss++) {
        *bss = 0;
    }

    mem_guard_init();
    gdt_install();
    kprint("[system] zainstalowano GDT\n");
    idt_install();
    kprint("[system] zainstalowano IDT\n");
    paging_init();

    __asm__ volatile ("fninit" ::: "memory");
    uint32_t cr0_val;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0_val));
    cr0_val |= (1 << 1);
    __asm__ volatile ("mov %0, %%cr0" :: "r"(cr0_val));
    uint32_t cr4_val;
    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4_val));
    cr4_val |= (1 << 9)  | (1 << 10);
    __asm__ volatile ("mov %0, %%cr4" :: "r"(cr4_val));
    zegar_init();
    rysowanie_init();
    {
        char tekst_czasu[9];
        zegar_pobierz(tekst_czasu);
        ustaw_czas_paska(tekst_czasu);
    }

    uint16_t boot_mode;
    __asm__ volatile ("movw 0x0500, %0" : "=r"(boot_mode));
    plyty_init();
    if (boot_mode == 0x4C49) {
        if (fs_mount_live_ramdisk() == 0) {
            kprint("[system] uruchomiono zapisywalny system live w RAM\n");
        } else {
            kprint("[blad] nie mozna zamontowac systemu live w RAM; tryb CD tylko do odczytu\n");
            fs_set_device_cdrom(1);
            init_fs();
        }
    } else {
        init_fs();
    }
    kprint("[system] zainicjowano system plikow\n");
    mem_guard_check();

    driver_manager_register("pcspeaker", pcspk_init, 0, 0, 4);
    driver_manager_register("floppy", floppy_init, 0, 0, 4);
    driver_manager_register("plyty", plyty_init, 0, 0, 4);
    driver_manager_register("nvme", nvme_init, 0, 0, 4);
    driver_manager_register("intel_uhd", intel_uhd_init, 0, 0, 4);
    driver_manager_register("p4p_motherboard", p4p_init, p4p_shutdown, 0, 4);
    driver_manager_register("i915", i915_init, 0, 0, 4);
    driver_manager_register("gma_x4500", gma_x4500_init, 0, 0, 4);
    driver_manager_register("radeon_hd_8370d", radeon_hd_8370d_init, 0, 0, 4);
    driver_manager_register("rx_9070_xt", rx_9070_xt_init, rx_9070_xt_shutdown, 0, 4);
    driver_manager_register("radeon_6870", radeon_6870_init, radeon_6870_shutdown, 0, 4);
    driver_manager_register("amd_r7_265", amd_r7_265_driver_init, 0, 0, 4);
    driver_manager_register("hd_4730", amd_hd_4730_driver_init, 0, 0, 4);
    driver_manager_register("gtx_1060", nvidia_gtx_1060_driver_init, 0, 0, 4);
    driver_manager_register("gtx_1080_ti", gtx_1080_ti_driver_init, 0, 0, 4);
    driver_manager_register("gtx_1000", gtx_1000_driver_init, 0, 0, 4);
    driver_manager_register("rx_460", rx_460_driver_init, 0, 0, 4);
    driver_manager_register("ekran_dotykowy", touch_driver_init, 0, 0, 4);
    driver_manager_register("kamera_quickcam", quickcam_driver_init, quickcam_driver_shutdown, quickcam_driver_poll, 5);
    driver_manager_register("intel_82578dc_wifi", intel_82578dc_driver_init, 0, 0, 4);
    driver_manager_register("qemu_vga", qemu_vga_init, 0, 0, 4);
    driver_manager_register("rtl8111h_net", rtl8111h_init, rtl8111h_shutdown, 0, 2);
    driver_manager_register("rtl8111f_net", rtl8111f_init, rtl8111f_shutdown, 0, 2);
    driver_manager_register("rtl8111e_net", rtl8111e_init, 0, 0, 2);
    driver_manager_register("rtl8168b_net", rtl8168b_init, 0, 0, 2);
    driver_manager_register("rtl8188ce_net", rtl8188ce_init, 0, 0, 2);
    driver_manager_register("pcnet_net", pcnet_init, pcnet_shutdown, 0, 2);
    driver_manager_register("virtio_net_net", virtio_net_init, virtio_net_shutdown, 0, 2);
    driver_manager_register("virtio_net_legacy_net", virtio_net_legacy_init, virtio_net_legacy_shutdown, 0, 2);
    driver_manager_register("sun_gem_net", sun_gem_init, sun_gem_shutdown, 0, 2);
    driver_manager_register("intel_82599es_net", intel_82599es_init, intel_82599es_shutdown, 0, 2);
    driver_manager_register("i210_net", i210_init, i210_shutdown, 0, 2);
    driver_manager_register("ne1000_isa_net", ne1000_isa_init, ne1000_isa_shutdown, 0, 2);
    driver_manager_register("mt7921_wifi", mt7921_init, mt7921_shutdown, mt7921_poll, 2);
    driver_manager_register("bluetooth", bluetooth_init, 0, bluetooth_poll, 2);
    driver_manager_register("mouse", mouse_init, 0, mouse_poll, 2);
    driver_manager_register("pixa3848_touchpad", pixa3848_init, pixa3848_shutdown, pixa3848_poll, 2);
    driver_manager_register("raptorlake_cavs_audio", intel_raptorlake_cavs_init, intel_raptorlake_cavs_shutdown, intel_raptorlake_cavs_poll, 2);
    driver_manager_register("rst_vmd_disk", intel_rst_vmd_init, intel_rst_vmd_shutdown, intel_rst_vmd_poll, 2);
    driver_manager_register("thunderbolt4", thunderbolt4_init, thunderbolt4_shutdown, thunderbolt4_poll, 2);
    driver_manager_register("quanta_acer_hd_cam", quanta_acer_hd_init, quanta_acer_hd_shutdown, quanta_acer_hd_poll, 2);
    driver_manager_register("bateria", bateria_init, 0, bateria_poll, 2);
    driver_manager_register("acpi", acpi_init, 0, acpi_odswiez, 2);
    driver_manager_register("acpi_sleep", acpi_sleep_init, acpi_sleep_shutdown, 0, 2);
    driver_manager_register("radeon_hd6000", radeon_hd6000_init, 0, 0, 4);
    driver_manager_register("gtx3070", gtx3070_init, 0, 0, 4);
    driver_manager_register("gtx3080", gtx3080_init, 0, 0, 4);
    driver_manager_register("gtx3010", gtx3010_init, 0, 0, 4);
    driver_manager_register("gtx2010", gtx2010_init, 0, 0, 4);
    driver_manager_register("gtx1010", gtx1010_init, 0, 0, 4);
    driver_manager_register("titanx", titanx_init, 0, 0, 4);
    driver_manager_register("gtx760", gtx760_init, gtx760_shutdown, 0, 4);
    driver_manager_register("gtx660", gtx660_init, gtx660_shutdown, 0, 4);
    driver_manager_register("gtx560", gtx560_init, gtx560_shutdown, 0, 4);
    driver_manager_register("gtx360", gtx360_init, gtx360_shutdown, 0, 4);
    driver_manager_register("keyboard", keyboard_init, 0, 0, 4);
    hid_init();
    driver_manager_register("usb", usb_init, 0, 0, 2);
    driver_manager_register("usb_mouse", usb_mouse_init, 0, usb_mouse_poll, 4);
    driver_manager_register("usb_keyboard", usb_keyboard_init, 0, usb_keyboard_poll, 4);
    driver_manager_register("usb_storage", usb_storage_init, 0, 0, 4);
    driver_manager_register("intel_hda", init_intel_hda, 0, 0, 4);
    driver_manager_register("alc650", alc650_init, alc650_shutdown, 0, 4);
    driver_manager_register("es1370", es1370_init, es1370_shutdown, es1370_poll, 2);
    tapeta_wczytaj();
    ustawienia_wczytaj_kursor();
    syscall_install();
    bluetooth_ui_init();
    kamera_ui_init();
    pulp_init();
    tapeta_app();

    menu_start();

    pulp_init();

    pik_init();
    timer_init(100);
    pik_enable_irq(0);
    kprint("[system] zainicjowano timer (100 Hz)\n");
    __asm__ volatile ("sti" ::: "memory");
    kprint("[system] wlaczono przerwania\n");
    proces_init();
    kprint("[system] zainicjowano procesy\n");
    mem_guard_check();
    kprint("[system] sprawdzono pamiec\n");
    kprint("[system] uruchamianie sterownikow...\n");
    driver_manager_init_all();
    kprint("[system] zainicjowano wszystkie sterowniki\n");
    mem_guard_check();
    kprint("[system] sprawdzono pamiec\n");
    gsm_init();
    telefon_init();

    if (!net_ready()) {
        net_init();
    }
    ustaw_status_internetu(net_ready());

    /* ekran logowania (albo tworzenia pierwszego konta) przed pulpitem */
    konta_start_systemu();

    dzwiek_startowy();
    mem_guard_check();
    kprint("[system] zainicjowano dzwiek\n");

    kprint("[system] doszedl do glownej petli\n");

    static uint32_t usb_reinit_counter = 0;
    while(1) {
        char tekst_czasu[9];
        if (zegar_pobierz(tekst_czasu)) ustaw_czas_paska(tekst_czasu);
        /* browser_anim_tick() NIE jest tu wolane - animacje taktuje
         * wylacznie blok oparty na timerze ponizej (100 Hz = 10 ms/tick). */
        driver_manager_poll_all();
        net_task_run();
        acpi_sleep_poll();
        gsm_poll();
        mouse_poll();
        usb_poll();
        bluetooth_poll();
        hid_poll();
        usb_storage_poll();

        usb_reinit_counter++;
        if (usb_reinit_counter >= 500) {
            usb_reinit_counter = 0;
            usb_keyboard_init();
            usb_mouse_init();
        }

        kursor_tekstowy_tick();

        {
            static uint32_t last_browser_tick = 0;
            static int last_tick_init = 0;
            uint32_t current_ticks = timer_ticks_get();
            if (!last_tick_init) {
                last_browser_tick = current_ticks;
                last_tick_init = 1;
            }
            if (current_ticks != last_browser_tick) {
                uint32_t diff = current_ticks - last_browser_tick;
                last_browser_tick = current_ticks;
                if (diff > 50) diff = 50; /* nie nadrabiaj po dlugim bloku (np. pobieranie) */
                for (uint32_t i = 0; i < diff; i++) {
                    browser_anim_tick();
                }
            }
            browser_anim_redraw_if_dirty();
        }

        uint8_t win = keyboard_windows_pressed();
        win |= usb_keyboard_windows_pressed();
        if (win && konta_czy_zalogowano()) {
            menu_start_przelacz();
        }

        if (klawiatura_dane_dostepne()) {
            klawiatura_obsługa_aktywnego_okna();
        }

        if (!aktywne_okno || !aktywne_okno->otwarte) {
            if (pulp_czy_trzeba_odswiezyc()) pulp_odswiez();
        }
    }
}