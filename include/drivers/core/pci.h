#ifndef PCI_H
#define PCI_H

#include <include/printf/types.h>

/* Dostęp do przestrzeni konfiguracyjnej PCI
 * PCI configuration space access */

#define PCI_CONFIG_ADDRESS  0xCF8U
#define PCI_CONFIG_DATA     0xCFCU

/* Ofsety rejestrów konfiguracyjnych PCI */
#define PCI_REG_COMMAND     0x04U
#define PCI_REG_STATUS      0x04U
#define PCI_REG_REVISION_ID 0x08U
#define PCI_REG_CLASS_CODE  0x08U
#define PCI_REG_HEADER_TYPE 0x0EU
#define PCI_REG_BAR0        0x10U
#define PCI_REG_SUBSYSTEM   0x2CU

/* Kody klas urządzeń PCI */
#define PCI_CLASS_UNCLASSIFIED  0x00U
#define PCI_CLASS_MASS_STORAGE  0x01U
#define PCI_CLASS_NETWORK       0x02U
#define PCI_CLASS_DISPLAY       0x03U
#define PCI_CLASS_MULTIMEDIA    0x04U
#define PCI_CLASS_MEMORY        0x05U
#define PCI_CLASS_BRIDGE        0x06U
#define PCI_CLASS_COMMUNICATION 0x07U
#define PCI_CLASS_PERIPHERAL    0x08U
#define PCI_CLASS_INPUT         0x09U
#define PCI_CLASS_DOCKING       0x0AU
#define PCI_CLASS_PROCESSOR     0x0BU
#define PCI_CLASS_SERIAL_BUS    0x0CU
#define PCI_CLASS_WIRELESS      0x0DU
#define PCI_CLASS_INTELLIGENT_IO 0x0EU
#define PCI_CLASS_SATELLITE_COM 0x0FU
#define PCI_CLASS_UNKNOWN       0xFFU

/* Typy nagłówka PCI */
#define PCI_HEADER_TYPE_NORMAL 0x00U
#define PCI_HEADER_TYPE_BRIDGE 0x01U

/* Bity rejestru komendy */
#define PCI_CMD_IO_SPACE    (1U << 0)
#define PCI_CMD_MEMORY_SPACE (1U << 1)
#define PCI_CMD_BUS_MASTER  (1U << 2)

/* Odczyt z przestrzeni konfiguracyjnej PCI */
uint8_t pci_read_config_byte(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
uint16_t pci_read_config_word(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
uint32_t pci_read_config_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);

/* Zapis do przestrzeni konfiguracyjnej PCI */
void pci_write_config_byte(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint8_t value);
void pci_write_config_word(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint16_t value);
void pci_write_config_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value);

/* Struktura opisująca wykryte urządzenie PCI */
struct pci_device {
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t subsystem_vendor_id;
    uint16_t subsystem_device_id;
    uint32_t class_code;
    uint8_t  revision_id;
    uint8_t  header_type;
    uint8_t  max_functions;

    uint32_t bar[6];
    uint8_t  bar_type[6];   /* 0 = pamięć, 1 = I/O */
};

/* Wyszukanie urządzeń na podanej szynie (bus). Zwraca liczbę znalezionych. */
uint8_t pci_scan_bus(uint8_t bus, struct pci_device *devices, uint8_t max_devices);

/* Inicjalizacja podsystemu PCI - skanuje wszystkie szyny w systemie. */
void pci_init(void);

/* Zwraca liczbę wykrytych urządzeń PCI. */
uint8_t pci_device_count(void);

/* Zwraca wskaźnik do urządzenia o podanym indeksie (0 .. count-1). */
struct pci_device *pci_device_at(uint8_t index);

/* Znajdź pierwsze urządzenie pasujące do vendor_id i device_id. */
struct pci_device *pci_find_device(uint16_t vendor_id, uint16_t device_id);

/* Znajdź pierwsze urządzenie pasujące do kodu klasy (z maską). */
struct pci_device *pci_find_class(uint32_t class_code, uint32_t class_mask);

/* Pobierz rozmiar rekordu BAR (bazuje na zapisie 0xFFFFFFFF i odczycie maski). */
uint32_t pci_get_bar_size(struct pci_device *dev, uint8_t bar_num);

/* Pobierz adres rekordu BAR (wskaźnik na MMIO lub przestrzeń I/O). */
uint8_t *pci_get_bar_address(struct pci_device *dev, uint8_t bar_num);

#endif /* PCI_H */