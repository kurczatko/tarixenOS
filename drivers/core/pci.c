/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 *
 * drivers/core/pci.c - Rdzeń wykrywania urządzeń PCI.
 * Udostępnia API do skanowania i odczytu konfiguracji urządzeń PCI.
 * Sterowniki mogą korzystać z tego pliku (dołączając pci.h), ale nie są zmuszone.
 */

#define NULL ((void *)0)

#include <include/printf/types.h>

#include <include/printf/types.h>
#include <include/printf/kprint.h>
#include <drivers/core/pci.h>

/* Maksymalna liczba urządzeń PCI w systemie */
#define PCI_MAX_DEVICES 256

/* Maksymalna liczba szyn PCI */
#define PCI_MAX_BUSES 256

/* Globalna tablica wykrytych urządzeń PCI (dostępna dla sterowników) */
static struct pci_device g_pci_devices[PCI_MAX_DEVICES];
static uint8_t g_pci_device_count = 0;
static uint8_t g_pci_initialized = 0;

/* -------------------------------------------------------------------------- */
/* Niskopoziomowy dostęp do konfiguracji PCI (porty 0xCF8 / 0xCFC)            */
/* -------------------------------------------------------------------------- */

/* Zapisz 32-bitowy rejestr konfiguracyjny PCI */
static inline void pci_outl(uint16_t port, uint32_t value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

/* Odczytaj 32-bitowy rejestr konfiguracyjny PCI */
static inline uint32_t pci_inl(uint16_t port)
{
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

/* Buduje adres konfiguracyjny PCI dla podanego urządzenia i offsetu. */
static uint32_t pci_make_address(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    /* Bit 31 musi być ustawiony (enable bit) */
    /* Offset musi być wyrównany do 4 bajtów (bitwise AND z 0xFC) */
    return (1U << 31) |
           ((uint32_t)bus << 16) |
           ((uint32_t)slot << 11) |
           ((uint32_t)func << 8) |
           (offset & 0xFCU);
}

/* Odczyt 32-bitowego słowa z rejestru konfiguracyjnego PCI. */
static uint32_t pci_read_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    uint32_t addr = pci_make_address(bus, slot, func, offset);
    pci_outl(PCI_CONFIG_ADDRESS, addr);
    return pci_inl(PCI_CONFIG_DATA);
}

/* Zapis 32-bitowego słowa do rejestru konfiguracyjnego PCI. */
static void pci_write_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value)
{
    uint32_t addr = pci_make_address(bus, slot, func, offset);
    pci_outl(PCI_CONFIG_ADDRESS, addr);
    pci_outl(PCI_CONFIG_DATA, value);
}

/* -------------------------------------------------------------------------- */
/* Publiczne API - odczyt/zapis konfiguracji PCI                              */
/* -------------------------------------------------------------------------- */

/* Odczyt bajtu (8-bit) z przestrzeni konfiguracyjnej urządzenia PCI. */
uint8_t pci_read_config_byte(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    uint32_t val = pci_read_dword(bus, slot, func, offset & 0xFCU);
    uint8_t shift = (offset & 0x3U) * 8U;
    return (uint8_t)((val >> shift) & 0xFFU);
}

/* Odczyt słowa (16-bit) z przestrzeni konfiguracyjnej urządzenia PCI. */
uint16_t pci_read_config_word(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    uint32_t val = pci_read_dword(bus, slot, func, offset & 0xFCU);
    uint8_t shift = (offset & 0x2U) * 8U;
    return (uint16_t)((val >> shift) & 0xFFFFU);
}

/* Odczyt słowa podwójnego (32-bit) z przestrzeni konfiguracyjnej urządzenia PCI. */
uint32_t pci_read_config_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    return pci_read_dword(bus, slot, func, offset & 0xFCU);
}

/* Zapis bajtu (8-bit) do przestrzeni konfiguracyjnej urządzenia PCI. */
void pci_write_config_byte(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint8_t value)
{
    uint32_t base = offset & 0xFCU;
    uint32_t val = pci_read_dword(bus, slot, func, base);
    uint8_t shift = (offset & 0x3U) * 8U;
    val = (val & ~(0xFFU << shift)) | ((uint32_t)value << shift);
    pci_write_dword(bus, slot, func, base, val);
}

/* Zapis słowa (16-bit) do przestrzeni konfiguracyjnej urządzenia PCI. */
void pci_write_config_word(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint16_t value)
{
    uint32_t base = offset & 0xFCU;
    uint32_t val = pci_read_dword(bus, slot, func, base);
    uint8_t shift = (offset & 0x2U) * 8U;
    val = (val & ~(0xFFFFU << shift)) | ((uint32_t)value << shift);
    pci_write_dword(bus, slot, func, base, val);
}

/* Zapis słowa podwójnego (32-bit) do przestrzeni konfiguracyjnej urządzenia PCI. */
void pci_write_config_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value)
{
    pci_write_dword(bus, slot, func, offset & 0xFCU, value);
}

/* -------------------------------------------------------------------------- */
/* Wykrywanie urządzeń PCI                                                    */
/* -------------------------------------------------------------------------- */

/* Sprawdza, czy urządzenie istnieje (vendor ID != 0xFFFF i != 0x0000). */
static int pci_device_exists(uint8_t bus, uint8_t slot, uint8_t func)
{
    uint16_t vendor = (uint16_t)pci_read_dword(bus, slot, func, 0x00);
    return (vendor != 0xFFFFU && vendor != 0x0000U);
}

/* Pobiera typ nagłówka urządzenia PCI (bit 7 = multi-function). */
static uint8_t pci_get_header_type(uint8_t bus, uint8_t slot, uint8_t func)
{
    return (uint8_t)((pci_read_dword(bus, slot, func, PCI_REG_HEADER_TYPE) >> 16) & 0xFFU);
}

/* Pobiera kod klasy urządzenia PCI. */
static uint32_t pci_get_class_code(uint8_t bus, uint8_t slot, uint8_t func)
{
    return pci_read_dword(bus, slot, func, PCI_REG_CLASS_CODE);
}

/* Pobiera numer rewizji urządzenia PCI. */
static uint8_t pci_get_revision_id(uint8_t bus, uint8_t slot, uint8_t func)
{
    return (uint8_t)pci_read_dword(bus, slot, func, PCI_REG_REVISION_ID);
}

/* Czytanie wszystkich 6 BARów dla urządzenia. */
static void pci_read_bars(struct pci_device *dev)
{
    for (int i = 0; i < 6; i++) {
        uint8_t offset = PCI_REG_BAR0 + (uint8_t)(i * 4U);
        uint32_t bar_val = pci_read_dword(dev->bus, dev->slot, dev->func, offset);
        dev->bar[i] = bar_val;

        /* Określenie typu BAR:
         * Bit 0 = 1 oznacza przestrzeń I/O,
         * Bit 0 = 0 oznacza przestrzeń pamięci. */
        if (bar_val & 1U) {
            dev->bar_type[i] = 1; /* I/O space */
        } else {
            dev->bar_type[i] = 0; /* Memory space */
        }
    }
}

/* Włącza obsługę pamięci, I/O i bus master dla urządzenia PCI. */
static void pci_enable_device(struct pci_device *dev)
{
    uint16_t command = pci_read_config_word(dev->bus, dev->slot, dev->func, PCI_REG_COMMAND);
    command |= (uint16_t)(PCI_CMD_IO_SPACE | PCI_CMD_MEMORY_SPACE | PCI_CMD_BUS_MASTER);
    pci_write_config_word(dev->bus, dev->slot, dev->func, PCI_REG_COMMAND, command);
}

/* Skanuje wszystkie funkcje danego gniazda (slot) na danej szynie. */
static void pci_scan_slot(uint8_t bus, uint8_t slot,
                          struct pci_device *devices, uint8_t *count)
{
    /* Najpierw sprawdź funkcję 0 - jeśli nie istnieje, pomiń slot */
    if (!pci_device_exists(bus, slot, 0)) {
        return;
    }

    /* Sprawdź, czy urządzenie obsługuje wiele funkcji (bit 7 typu nagłówka) */
    uint8_t hdr = pci_get_header_type(bus, slot, 0);
    uint8_t max_func = (hdr & 0x80U) ? 8 : 1;

    for (uint8_t func = 0; func < max_func; func++) {
        /* Pomijaj funkcje które nie istnieją */
        if (!pci_device_exists(bus, slot, func)) {
            continue;
        }

        /* Ochrona przed przekroczeniem tablicy */
        if (*count >= PCI_MAX_DEVICES) {
            return;
        }

        struct pci_device *dev = &devices[*count];
        dev->bus = bus;
        dev->slot = slot;
        dev->func = func;
        dev->vendor_id = (uint16_t)pci_read_dword(bus, slot, func, 0x00);
        dev->device_id = (uint16_t)(pci_read_dword(bus, slot, func, 0x00) >> 16);
        dev->subsystem_vendor_id = (uint16_t)pci_read_dword(bus, slot, func, 0x2C);
        dev->subsystem_device_id = (uint16_t)(dev->subsystem_vendor_id >> 16);
        dev->class_code = pci_get_class_code(bus, slot, func);
        dev->revision_id = pci_get_revision_id(bus, slot, func);
        dev->header_type = hdr & 0x7FU; /* Wyczyść bit multi-function */
        dev->max_functions = max_func;

        pci_read_bars(dev);
        pci_enable_device(dev);

        (*count)++;
    }
}

/* Skanuje całą szynę PCI (wszystkie sloty i funkcje). */
uint8_t pci_scan_bus(uint8_t bus, struct pci_device *devices, uint8_t max_devices)
{
    uint8_t count = 0;

    for (uint8_t slot = 0; slot < 32; slot++) {
        pci_scan_slot(bus, slot, devices, &count);
        if (count >= max_devices) {
            break;
        }
    }

    return count;
}

/* Skanuje wszystkie szyny PCI w systemie. */
static void pci_scan_all(struct pci_device *devices, uint8_t max_devices, uint8_t *count)
{
    for (uint8_t bus = 0; bus < PCI_MAX_BUSES; bus++) {
        uint8_t found = pci_scan_bus(bus, devices + *count, (uint8_t)(max_devices - *count));
        *count = (uint8_t)(*count + found);
        if (*count >= max_devices) {
            break;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Wyszukiwanie urządzeń                                                      */
/* -------------------------------------------------------------------------- */

/* Zwraca liczbę wykrytych urządzeń PCI. */
uint8_t pci_device_count(void)
{
    return g_pci_device_count;
}

/* Zwraca wskaźnik do urządzenia o podanym indeksie (0 .. count-1). */
struct pci_device *pci_device_at(uint8_t index)
{
    if (index >= g_pci_device_count) {
        return NULL;
    }
    return &g_pci_devices[index];
}

/* Znajdź urządzenie PCI po vendor ID i device ID. */
struct pci_device *pci_find_device(uint16_t vendor_id, uint16_t device_id)
{
    for (uint8_t i = 0; i < g_pci_device_count; i++) {
        if (g_pci_devices[i].vendor_id == vendor_id &&
            g_pci_devices[i].device_id == device_id) {
            return &g_pci_devices[i];
        }
    }
    return NULL;
}

/* Znajdź urządzenie PCI po kodzie klasy i masce klasy. */
struct pci_device *pci_find_class(uint32_t class_code, uint32_t class_mask)
{
    for (uint8_t i = 0; i < g_pci_device_count; i++) {
        if ((g_pci_devices[i].class_code & class_mask) == (class_code & class_mask)) {
            return &g_pci_devices[i];
        }
    }
    return NULL;
}

/* -------------------------------------------------------------------------- */
/* Informacje o BAR                                                           */
/* -------------------------------------------------------------------------- */

/* Pobierz rozmiar rekordu BAR dla urządzenia.
 * Zapisuje 0xFFFFFFFF do BAR, odczytuje z powrotem, aby wyznaczyć maskę rozmiaru,
 * a następnie przywraca oryginalną wartość BAR. */
uint32_t pci_get_bar_size(struct pci_device *dev, uint8_t bar_num)
{
    if (bar_num >= 6U) {
        return 0;
    }

    uint8_t offset = PCI_REG_BAR0 + (uint8_t)(bar_num * 4U);
    uint32_t original = pci_read_dword(dev->bus, dev->slot, dev->func, offset);

    /* Zapis 0xFFFFFFFF, aby odczytać maskę */
    pci_write_dword(dev->bus, dev->slot, dev->func, offset, 0xFFFFFFFFU);
    uint32_t mask = pci_read_dword(dev->bus, dev->slot, dev->func, offset);

    /* Przywróć oryginalną wartość */
    pci_write_dword(dev->bus, dev->slot, dev->func, offset, original);

    if (original & 1U) {
        /* BAR I/O - rozmiar z maski bajtów 0-1 */
        return (uint32_t)(~mask & 0xFFFFU) + 1U;
    } else {
        /* BAR pamięci - rozmiar z pełnej maski (ignoruj górne 4 bity) */
        return (uint32_t)(~mask & 0xFFFFFFF0U) + 1U;
    }
}

/* Pobierz adres rekordu BAR (wskaźnik na przestrzeń MMIO lub I/O). */
uint8_t *pci_get_bar_address(struct pci_device *dev, uint8_t bar_num)
{
    if (bar_num >= 6U) {
        return NULL;
    }

    uint32_t bar = dev->bar[bar_num];

    if (bar & 1U) {
        /* Przestrzeń I/O - zwróć jako wskaźnik (używanie przez in/out) */
        return (uint8_t *)(unsigned long)(bar & 0xFFFCU);
    } else {
        /* Przestrzeń pamięci (MMIO) */
        uint32_t addr = bar & 0xFFFFFFF0U;
        if (addr == 0) {
            return NULL;
        }
        return (uint8_t *)(unsigned long)addr;
    }
}

/* -------------------------------------------------------------------------- */
/* Inicjalizacja podsystemu PCI                                               */
/* -------------------------------------------------------------------------- */

/* Inicjalizuje podsystem PCI: skanuje wszystkie szyny i wypełnia listę urządzeń.
 * Można wywołać wielokrotnie - po pierwszej inicjalizacji jest to no-op. */
void pci_init(void)
{
    if (g_pci_initialized) {
        return;
    }

    g_pci_device_count = 0;
    pci_scan_all(g_pci_devices, PCI_MAX_DEVICES, &g_pci_device_count);
    g_pci_initialized = 1;

    kprint("PCI: wykryto %u urządzeń\n", g_pci_device_count);
}