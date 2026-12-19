/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#![no_std]

use core::arch::asm;
use core::hint::spin_loop;
use core::ptr::{addr_of, addr_of_mut, copy_nonoverlapping, read_volatile, write_volatile};
use core::sync::atomic::{fence, AtomicBool, AtomicU32, AtomicUsize, Ordering};

pub const INTEL_VENDOR_ID: u16 = 0x8086;
const SUPPORTED_IDS: [u16; 3] = [0x10F0, 0x1502, 0x1503];

/* PHY pod adresem 1*/
const PHY_ADDR: u32 = 1;

const RX_COUNT: usize = 16;
const TX_COUNT: usize = 16;
const BUF_SIZE: usize = 2048;

/*mmio*/
const REG_CTRL: u32 = 0x0000;
const REG_STATUS: u32 = 0x0008;
const REG_MDIC: u32 = 0x0020;
const REG_FCAL: u32 = 0x0028;
const REG_FCAH: u32 = 0x002C;
const REG_FCT: u32 = 0x0030;
const REG_FCTTV: u32 = 0x0170;
const REG_ICR: u32 = 0x00C0;
const REG_IMC: u32 = 0x00D8;
const REG_RCTL: u32 = 0x0100;
const REG_TCTL: u32 = 0x0400;
const REG_TIPG: u32 = 0x0410;
const REG_RDBAL: u32 = 0x2800;
const REG_RDBAH: u32 = 0x2804;
const REG_RDLEN: u32 = 0x2808;
const REG_RDH: u32 = 0x2810;
const REG_RDT: u32 = 0x2818;
const REG_RXDCTL: u32 = 0x2828;
const REG_TDBAL: u32 = 0x3800;
const REG_TDBAH: u32 = 0x3804;
const REG_TDLEN: u32 = 0x3808;
const REG_TDH: u32 = 0x3810;
const REG_TDT: u32 = 0x3818;
const REG_TXDCTL: u32 = 0x3828;
const REG_MTA: u32 = 0x5200;
const REG_RAL0: u32 = 0x5400;
const REG_RAH0: u32 = 0x5404;

/*bity*/
const CTRL_SLU: u32 = 1 << 6;   /*link up*/
const CTRL_ASDE: u32 = 1 << 5;  /*auto-speed detection*/
const CTRL_RST: u32 = 1 << 26;  /* software reset (samoczysczacy) */
const STATUS_LU: u32 = 1 << 1;  /* link up */
const RAH_AV: u32 = 1 << 31;    /* adres odbiorczy wazny */

const MDIC_READY: u32 = 1 << 28;
const MDIC_ERROR: u32 = 1 << 30;
const MDIC_OP_WRITE: u32 = 1 << 26;
const MDIC_OP_READ: u32 = 2 << 26;

const RCTL_EN: u32 = 1 << 1;
const RCTL_MPE: u32 = 1 << 4;     /* wszystkie multicast */
const RCTL_BAM: u32 = 1 << 15;    /* broadcast */
const RCTL_SECRC: u32 = 1 << 26;  /* karta obcina CRC */

const TCTL_EN: u32 = 1 << 1;
const TCTL_PSP: u32 = 1 << 3;
const TCTL_CT: u32 = 0x0F << 4;
const TCTL_COLD: u32 = 0x40 << 12;

const TIPG_DEFAULT: u32 = 0x0060_200A;
const RXDCTL_GRAN: u32 = 1 << 24;
const TXDCTL_DEFAULT: u32 = (1 << 24) | (1 << 16);

/* legacy TX: CMD w bajcie 11 (bity 24-31 slowa 2) */
const TXCMD_EOP: u32 = 1 << 0;
const TXCMD_IFCS: u32 = 1 << 1;
const TXCMD_RS: u32 = 1 << 3;
const TXD_DD: u32 = 1 << 0;     /* status: deskryptor oddany */

/* legacy RX: status w bajcie 12 (bity 0-7 slowa 3), errors w bajcie 13 */
const RXD_DD: u32 = 1 << 0;
const RXD_EOP: u32 = 1 << 1;
#[repr(C, align(16))]
#[derive(Clone, Copy)]
struct Desc {
    addr_lo: u32,
    addr_hi: u32,
    word2: u32,
    word3: u32,
}

const DESC_ZERO: Desc = Desc { addr_lo: 0, addr_hi: 0, word2: 0, word3: 0 };

#[repr(C, align(128))]
struct Rings {
    rx: [Desc; RX_COUNT],
    tx: [Desc; TX_COUNT],
}

/*dma*/
static mut RINGS: Rings = Rings {
    rx: [DESC_ZERO; RX_COUNT],
    tx: [DESC_ZERO; TX_COUNT],
};
static mut RX_BUF: [[u8; BUF_SIZE]; RX_COUNT] = [[0; BUF_SIZE]; RX_COUNT];
static mut TX_BUF: [[u8; BUF_SIZE]; TX_COUNT] = [[0; BUF_SIZE]; TX_COUNT];

/* stan*/
static MMIO: AtomicUsize = AtomicUsize::new(0);
static READY: AtomicBool = AtomicBool::new(false);
static LINK: AtomicBool = AtomicBool::new(false);
static MAC_LO: AtomicU32 = AtomicU32::new(0);
static MAC_HI: AtomicU32 = AtomicU32::new(0);
static TX_TAIL: AtomicU32 = AtomicU32::new(0);
static RX_NEXT: AtomicU32 = AtomicU32::new(0);

static TX_PACKETS: AtomicU32 = AtomicU32::new(0);
static RX_PACKETS: AtomicU32 = AtomicU32::new(0);
static TX_BYTES: AtomicU32 = AtomicU32::new(0);
static RX_BYTES: AtomicU32 = AtomicU32::new(0);
static ERRORS: AtomicU32 = AtomicU32::new(0);

#[repr(C)]
pub struct WifiStats {
    pub packets_sent: u32,
    pub packets_received: u32,
    pub bytes_sent: u32,
    pub bytes_received: u32,
    pub errors: u32,
}

/*dostep do rejestrow */

fn mmio() -> usize {
    MMIO.load(Ordering::Relaxed)
}

fn rd(off: u32) -> u32 {
    unsafe { read_volatile((mmio() + off as usize) as *const u32) }
}

fn wr(off: u32, v: u32) {
    unsafe { write_volatile((mmio() + off as usize) as *mut u32, v) }
}

fn spin_us(us: u32) {
    /*opoznienie (jestem zbyt leniwy aby uzyc timera ktory dodalem doslownie 100 lat temu i nigdy nie uzylem)*/
    for _ in 0..us.saturating_mul(100) {
        spin_loop();
    }
}

fn rings() -> *mut Rings {
    unsafe { addr_of_mut!(RINGS) }
}

/*io i pci*/

unsafe fn outl(port: u16, v: u32) {
    asm!("out dx, eax", in("dx") port, in("eax") v, options(nostack, preserves_flags));
}

unsafe fn inl(port: u16) -> u32 {
    let v: u32;
    asm!("in eax, dx", in("dx") port, out("eax") v, options(nostack, preserves_flags));
    v
}

fn pci_addr(bus: u8, dev: u8, func: u8, off: u8) -> u32 {
    0x8000_0000
        | ((bus as u32) << 16)
        | (((dev as u32) & 0x1F) << 11)
        | (((func as u32) & 0x07) << 8)
        | ((off as u32) & 0xFC)
}

fn pci_read(bus: u8, dev: u8, func: u8, off: u8) -> u32 {
    unsafe {
        outl(0xCF8, pci_addr(bus, dev, func, off));
        inl(0xCFC)
    }
}

fn pci_write(bus: u8, dev: u8, func: u8, off: u8, v: u32) {
    unsafe {
        outl(0xCF8, pci_addr(bus, dev, func, off));
        outl(0xCFC, v);
    }
}

/*szuka akrty*/
fn find_device() -> Option<usize> {
    for bus in 0..=255u8 {
        for dev in 0..32u8 {
            for func in 0..8u8 {
                let id = pci_read(bus, dev, func, 0x00);
                let vendor = id as u16;
                let device = (id >> 16) as u16;
                if vendor != INTEL_VENDOR_ID || !SUPPORTED_IDS.contains(&device) {
                    continue;
                }

                let bar0 = pci_read(bus, dev, func, 0x10);
                if bar0 & 1 != 0 || bar0 == 0 {
                    continue; /*cziken banana*/
                }
                if (bar0 >> 1) & 3 == 2 {
                    if pci_read(bus, dev, func, 0x14) != 0 {
                        continue;
                    }
                }
                let cmd = pci_read(bus, dev, func, 0x04);
                pci_write(bus, dev, func, 0x04, (cmd & 0xFFFF) | 0x0006);

                return Some((bar0 & !0xFu32) as usize);
            }
        }
    }
    None
}
fn mdic(read: bool, reg: u32, data: u16) -> Option<u16> {
    let mut cmd = ((reg & 0x1F) << 16) | (PHY_ADDR << 21);
    cmd |= if read { MDIC_OP_READ } else { MDIC_OP_WRITE | data as u32 };
    wr(REG_MDIC, cmd);

    for _ in 0..200_000 {
        let v = rd(REG_MDIC);
        if v & MDIC_READY != 0 {
            if v & MDIC_ERROR != 0 {
                return None;
            }
            return Some(v as u16);
        }
        spin_loop();
    }
    None
}

fn phy_autoneg() {
    let _ = mdic(false, 4, 0x01E1);
    let _ = mdic(false, 9, 0x0300);
    let _ = mdic(false, 0, 0x1200);
}

/*inicjalizacja*/

fn reset() -> bool {
    wr(REG_IMC, 0xFFFF_FFFF);
    wr(REG_CTRL, rd(REG_CTRL) | CTRL_RST);
    spin_us(1000);
    for _ in 0..100_000 {
        if rd(REG_CTRL) & CTRL_RST == 0 {
            wr(REG_IMC, 0xFFFF_FFFF);
            let _ = rd(REG_ICR); /* kasowanie oczekujacych przerwan */
            return true;
        }
        spin_loop();
    }
    false
}
fn read_mac() -> [u8; 6] {
    let ral = rd(REG_RAL0);
    let rah = rd(REG_RAH0);
    let mac = [
        ral as u8,
        (ral >> 8) as u8,
        (ral >> 16) as u8,
        (ral >> 24) as u8,
        rah as u8,
        (rah >> 8) as u8,
    ];
    if rah & RAH_AV != 0 && mac != [0u8; 6] && mac[0] & 1 == 0 {
        mac
    } else {
        [0x02, 0x00, 0x00, 0x00, 0x00, 0x01]
    }
}

fn setup_link() {
    wr(REG_CTRL, rd(REG_CTRL) | CTRL_SLU | CTRL_ASDE);
    wr(REG_FCAL, 0x00C2_8001);
    wr(REG_FCAH, 0x0000_0100);
    wr(REG_FCT, 0x0000_8808);
    wr(REG_FCTTV, 0);
}

/* Pierscienie: RX wszystkie deskryptory oddane karcie, TX wszystkie wolne. */
fn setup_rings() {
    unsafe {
        let r = rings();
        let rx_base = addr_of_mut!(RX_BUF) as *mut u8;
        let tx_base = addr_of_mut!(TX_BUF) as *mut u8;

        for i in 0..RX_COUNT {
            let pa = rx_base.add(i * BUF_SIZE) as usize as u64;
            write_volatile(
                addr_of_mut!((*r).rx[i]),
                Desc { addr_lo: pa as u32, addr_hi: (pa >> 32) as u32, word2: 0, word3: 0 },
            );
        }
        for i in 0..TX_COUNT {
            let pa = tx_base.add(i * BUF_SIZE) as usize as u64;
            write_volatile(
                addr_of_mut!((*r).tx[i]),
                Desc { addr_lo: pa as u32, addr_hi: (pa >> 32) as u32, word2: 0, word3: TXD_DD },
            );
        }

        let rx_pa = addr_of_mut!((*r).rx[0]) as usize as u64;
        let tx_pa = addr_of_mut!((*r).tx[0]) as usize as u64;

        wr(REG_RDBAL, rx_pa as u32);
        wr(REG_RDBAH, (rx_pa >> 32) as u32);
        wr(REG_RDLEN, (RX_COUNT * 16) as u32);
        wr(REG_RDH, 0);
        wr(REG_RDT, (RX_COUNT - 1) as u32);
        wr(REG_RXDCTL, RXDCTL_GRAN);

        wr(REG_TDBAL, tx_pa as u32);
        wr(REG_TDBAH, (tx_pa >> 32) as u32);
        wr(REG_TDLEN, (TX_COUNT * 16) as u32);
        wr(REG_TDH, 0);
        wr(REG_TDT, 0);
        wr(REG_TXDCTL, TXDCTL_DEFAULT);
    }
    RX_NEXT.store(0, Ordering::Relaxed);
    TX_TAIL.store(0, Ordering::Relaxed);
}

fn update_link() -> bool {
    let up = rd(REG_STATUS) & STATUS_LU != 0;
    LINK.store(up, Ordering::Relaxed);
    up
}

pub fn init() -> bool {
    if READY.load(Ordering::SeqCst) {
        return true;
    }
    let base = match find_device() {
        Some(b) => b,
        None => return false,
    };
    MMIO.store(base, Ordering::SeqCst);

    if !reset() {
        return false;
    }

    let mac = read_mac();
    MAC_LO.store(u32::from_le_bytes([mac[0], mac[1], mac[2], mac[3]]), Ordering::Relaxed);
    MAC_HI.store(u32::from_le_bytes([mac[4], mac[5], 0, 0]), Ordering::Relaxed);
    wr(REG_RAL0, u32::from_le_bytes([mac[0], mac[1], mac[2], mac[3]]));
    wr(REG_RAH0, u32::from_le_bytes([mac[4], mac[5], 0, 0]) | RAH_AV);

    for i in 0..128u32 {
        wr(REG_MTA + i * 4, 0);
    }

    setup_link();
    setup_rings();

    wr(REG_TIPG, TIPG_DEFAULT);
    wr(REG_RCTL, RCTL_EN | RCTL_BAM | RCTL_MPE | RCTL_SECRC);
    wr(REG_TCTL, TCTL_EN | TCTL_PSP | TCTL_CT | TCTL_COLD);

    phy_autoneg();
    update_link();

    READY.store(true, Ordering::SeqCst);
    true
}

pub fn detected() -> bool {
    find_device().is_some()
}

pub fn link_up() -> bool {
    if !READY.load(Ordering::SeqCst) {
        return false;
    }
    update_link()
}

pub fn mac_address() -> [u8; 6] {
    let lo = MAC_LO.load(Ordering::Relaxed).to_le_bytes();
    let hi = MAC_HI.load(Ordering::Relaxed).to_le_bytes();
    [lo[0], lo[1], lo[2], lo[3], hi[0], hi[1]]
}

pub fn stats() -> WifiStats {
    WifiStats {
        packets_sent: TX_PACKETS.load(Ordering::Relaxed),
        packets_received: RX_PACKETS.load(Ordering::Relaxed),
        bytes_sent: TX_BYTES.load(Ordering::Relaxed),
        bytes_received: RX_BYTES.load(Ordering::Relaxed),
        errors: ERRORS.load(Ordering::Relaxed),
    }
}

/*wysylanie*/

pub fn send_packet(data: &[u8]) -> bool {
    if !READY.load(Ordering::SeqCst) || data.is_empty() || data.len() > BUF_SIZE {
        ERRORS.fetch_add(1, Ordering::Relaxed);
        return false;
    }
    if !update_link() {
        return false;
    }

    let idx = TX_TAIL.load(Ordering::Relaxed) as usize;

    unsafe {
        let d = addr_of_mut!((*rings()).tx[idx]);

        /* DD = 0 oznacza, ze karta jeszcze nie skonczyla poprzedniego uzycia */
        if read_volatile(addr_of!((*d).word3)) & TXD_DD == 0 {
            ERRORS.fetch_add(1, Ordering::Relaxed);
            return false;
        }

        let buf = (addr_of_mut!(TX_BUF) as *mut u8).add(idx * BUF_SIZE);
        copy_nonoverlapping(data.as_ptr(), buf, data.len());

        let pa = buf as usize as u64;
        write_volatile(addr_of_mut!((*d).addr_lo), pa as u32);
        write_volatile(addr_of_mut!((*d).addr_hi), (pa >> 32) as u32);
        let cmd = TXCMD_EOP | TXCMD_IFCS | TXCMD_RS;
        write_volatile(addr_of_mut!((*d).word2), (data.len() as u32) | (cmd << 24));
        write_volatile(addr_of_mut!((*d).word3), 0);
        fence(Ordering::SeqCst);

        let next = (idx + 1) % TX_COUNT;
        TX_TAIL.store(next as u32, Ordering::Relaxed);
        /* TDT wskazuje na pierwszy deskryptor niewyslany (poza ostatnim) */
        wr(REG_TDT, next as u32);
    }

    TX_PACKETS.fetch_add(1, Ordering::Relaxed);
    TX_BYTES.fetch_add(data.len() as u32, Ordering::Relaxed);
    true
}

/*odbior*/

/* Zwraca dlugosc ramki (bez CRC, bo SECRC obcina go w karcie) albo None. */
pub fn receive_packet(buffer: &mut [u8]) -> Option<usize> {
    if !READY.load(Ordering::SeqCst) || buffer.is_empty() {
        return None;
    }

    let idx = RX_NEXT.load(Ordering::Relaxed) as usize;

    unsafe {
        let d = addr_of_mut!((*rings()).rx[idx]);

        let st = read_volatile(addr_of!((*d).word3));
        if st & RXD_DD == 0 {
            return None; /* karta nie oddala jeszcze ramki */
        }
        fence(Ordering::SeqCst);

        let len = (read_volatile(addr_of!((*d).word2)) & 0xFFFF) as usize;
        let errors = (st >> 8) & 0xFF;
        let frame_ok = errors == 0
            && (st & RXD_EOP) != 0
            && len > 0
            && len <= BUF_SIZE
            && len <= buffer.len();

        let result = if frame_ok {
            let src = (addr_of_mut!(RX_BUF) as *const u8).add(idx * BUF_SIZE);
            copy_nonoverlapping(src, buffer.as_mut_ptr(), len);
            RX_PACKETS.fetch_add(1, Ordering::Relaxed);
            RX_BYTES.fetch_add(len as u32, Ordering::Relaxed);
            Some(len)
        } else {
            ERRORS.fetch_add(1, Ordering::Relaxed);
            None
        };

        /* oddanie deskryptora karcie: wyzerowany status, adres bufora bez zmian */
        write_volatile(addr_of_mut!((*d).word2), 0);
        write_volatile(addr_of_mut!((*d).word3), 0);
        fence(Ordering::SeqCst);

        wr(REG_RDT, idx as u32);
        RX_NEXT.store(((idx + 1) % RX_COUNT) as u32, Ordering::Relaxed);

        result
    }
}

/*eksport C*/

#[no_mangle]
pub extern "C" fn intel_82578dc_driver_init() -> bool {
    init()
}

#[no_mangle]
pub extern "C" fn intel_82578dc_driver_detected() -> bool {
    detected()
}

#[no_mangle]
pub extern "C" fn intel_82578dc_send_packet(data: *const u8, len: u32) -> bool {
    if data.is_null() || len == 0 {
        return false;
    }
    unsafe { send_packet(core::slice::from_raw_parts(data, len as usize)) }
}

#[no_mangle]
pub extern "C" fn intel_82578dc_receive_packet(buffer: *mut u8, len: u32) -> i32 {
    if buffer.is_null() || len == 0 {
        return -1;
    }
    let slice = unsafe { core::slice::from_raw_parts_mut(buffer, len as usize) };
    match receive_packet(slice) {
        Some(n) => n as i32,
        None => -1,
    }
}

#[no_mangle]
pub extern "C" fn intel_82578dc_link_up() -> bool {
    link_up()
}

#[no_mangle]
pub extern "C" fn intel_82578dc_stats_packets_sent() -> u32 {
    TX_PACKETS.load(Ordering::Relaxed)
}

#[no_mangle]
pub extern "C" fn intel_82578dc_stats_packets_received() -> u32 {
    RX_PACKETS.load(Ordering::Relaxed)
}

#[no_mangle]
pub extern "C" fn intel_82578dc_stats_bytes_sent() -> u32 {
    TX_BYTES.load(Ordering::Relaxed)
}

#[no_mangle]
pub extern "C" fn intel_82578dc_stats_bytes_received() -> u32 {
    RX_BYTES.load(Ordering::Relaxed)
}

#[no_mangle]
pub extern "C" fn intel_82578dc_stats_errors() -> u32 {
    ERRORS.load(Ordering::Relaxed)
}

/*ta funkcja gówno robi*/
#[no_mangle]
pub extern "C" fn intel_82578dc_set_callbacks(
    _send_fn: unsafe extern "C" fn(*const u8, u32) -> i32,
    _receive_fn: unsafe extern "C" fn(*mut u8, u32) -> i32,
) {
}

#[no_mangle]
pub extern "C" fn intel_82578dc_mac_address(buffer: *mut u8) {
    if buffer.is_null() {
        return;
    }
    let mac = mac_address();
    unsafe {
        for (i, b) in mac.iter().enumerate() {
            write_volatile(buffer.add(i), *b);
        }
    }
}