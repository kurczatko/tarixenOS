/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

use core::sync::atomic::{AtomicBool, AtomicU32, Ordering};

use crate::calibration::Calibration;
use crate::events::{
    GestureType, TouchEvent, TouchEventQueue, TouchEventType, TouchPoint, TouchState, MAX_TOUCH_POINTS,
};

// TODO: ruzszyć dupe i zmienic placeholdery na rejestry ekranu dotykowego z jakiegos standardu
pub const TOUCH_VENDOR_ID: u16 = 0x1234;
pub const TOUCH_DEVICE_ID: u16 = 0x5678;

pub const REG_MMIO_BASE: u32 = 0xF0001000;

// Rejestry sterujące i stanu (0x00-0x40)
pub const REG_STATUS: u32 = 0x00;
pub const REG_CONTROL: u32 = 0x08;
pub const REG_CONFIG: u32 = 0x0C;
pub const REG_INT_ENABLE: u32 = 0x10;
pub const REG_INT_STATUS: u32 = 0x14;
pub const REG_INT_CLEAR: u32 = 0x18;
pub const REG_X_MIN: u32 = 0x20;
pub const REG_X_MAX: u32 = 0x24;
pub const REG_Y_MIN: u32 = 0x28;
pub const REG_Y_MAX: u32 = 0x2C;
pub const REG_WIDTH: u32 = 0x30;
pub const REG_HEIGHT: u32 = 0x34;
pub const REG_PRESSURE_MAX: u32 = 0x38;
pub const REG_FIRMWARE: u32 = 0x3C;
pub const REG_RESET: u32 = 0x40;

// Identyfikacja: wcześniej czytana z 0x00-0x08, czyli w kolizji ze STATUS/DATA/CONTROL.
pub const REG_ID_VENDOR: u32 = 0x80;
pub const REG_ID_DEVICE: u32 = 0x84;
pub const REG_ID_REVISION: u32 = 0x88;

// Okno FIFO punktów dotykowych: licznik, potem punkty co TOUCH_POINT_STRIDE bajtów.
// Pola punktu (każde 32-bit): touch_id, raw_x, raw_y, pressure, width, height.
pub const REG_TOUCH_COUNT: u32 = 0x100;
pub const REG_TOUCH_POINTS: u32 = 0x104;
pub const TOUCH_POINT_STRIDE: u32 = 0x18;
pub const TOUCH_FIELD_ID: u32 = 0x00;
pub const TOUCH_FIELD_RAW_X: u32 = 0x04;
pub const TOUCH_FIELD_RAW_Y: u32 = 0x08;
pub const TOUCH_FIELD_PRESSURE: u32 = 0x0C;
pub const TOUCH_FIELD_WIDTH: u32 = 0x10;
pub const TOUCH_FIELD_HEIGHT: u32 = 0x14;

// Okno gestów.
pub const REG_GESTURE_ID: u32 = 0x200;
pub const REG_GESTURE_X: u32 = 0x204;
pub const REG_GESTURE_Y: u32 = 0x208;

pub const CTRL_ENABLE: u32 = 0x00000001;
pub const CTRL_INTERRUPT: u32 = 0x00000002;
pub const CTRL_CALIBRATION_MODE: u32 = 0x00000004;
pub const CTRL_GESTURE_MODE: u32 = 0x00000008;
pub const CTRL_MULTI_TOUCH: u32 = 0x00000010;

pub const STATUS_DATA_READY: u32 = 0x00000001;
pub const STATUS_ERROR: u32 = 0x00000002;
pub const STATUS_BUSY: u32 = 0x00000004;

pub const INT_TOUCH: u32 = 0x00000001;
pub const INT_GESTURE: u32 = 0x00000002;
pub const INT_ERROR: u32 = 0x00000004;

pub const MODE_POLLING: u32 = 0;
pub const MODE_INTERRUPT: u32 = 1;

const RESET_HOLD_LOOPS: u32 = 100_000;
const READY_TIMEOUT_LOOPS: u32 = 1_000_000;

#[repr(C)]
pub struct TouchConfig {
    pub mode: u32,
    pub irq_number: u32,
    pub poll_interval_ms: u32,
    pub screen_width: u32,
    pub screen_height: u32,
    pub enable_gestures: u8,
    pub enable_multi_touch: u8,
    pub touch_threshold: u16,
    pub reserved: [u8; 2],
}

impl TouchConfig {
    pub const fn default_config() -> Self {
        TouchConfig {
            mode: MODE_POLLING,
            irq_number: 0,
            poll_interval_ms: 10,
            screen_width: 1024,
            screen_height: 768,
            enable_gestures: 1,
            enable_multi_touch: 1,
            touch_threshold: 50,
            reserved: [0; 2],
        }
    }
}

pub struct TouchScreenController {
    mmio_base: *mut u32,
    pub(crate) config: TouchConfig,
    calibration: Calibration,
    state: TouchState,
    queue: TouchEventQueue,
    initialized: AtomicBool,
    total_events: AtomicU32,
    error_count: AtomicU32,
    // Ostatni tick systemu, używany jako znacznik czasu zdarzeń z przerwania.
    last_tick: AtomicU32,
}

impl TouchScreenController {
    pub fn new() -> Self {
        Self::with_config(TouchConfig::default_config())
    }

    pub fn with_config(config: TouchConfig) -> Self {
        TouchScreenController {
            mmio_base: REG_MMIO_BASE as *mut u32,
            config,
            calibration: Calibration::new(),
            state: TouchState::new(),
            queue: TouchEventQueue::new(),
            initialized: AtomicBool::new(false),
            total_events: AtomicU32::new(0),
            error_count: AtomicU32::new(0),
            last_tick: AtomicU32::new(0),
        }
    }

    /// Zmiana konfiguracji dozwolona tylko przed init().
    pub fn configure(&mut self, config: TouchConfig) -> bool {
        if self.initialized.load(Ordering::SeqCst) {
            return false;
        }
        self.config = config;
        true
    }

    pub fn detect(&self) -> bool {
        let vendor = self.read_mmio(REG_ID_VENDOR);
        let device = self.read_mmio(REG_ID_DEVICE);
        let revision = self.read_mmio(REG_ID_REVISION);
        vendor == TOUCH_VENDOR_ID as u32
            && device == TOUCH_DEVICE_ID as u32
            && revision != 0
            && revision != 0xFFFF_FFFF
    }

    pub fn init(&mut self) -> bool {
        if self.initialized.load(Ordering::SeqCst) {
            return true;
        }
        if !self.detect() {
            return false;
        }
        self.soft_reset();
        if !self.wait_ready() {
            return false;
        }

        let mut control = CTRL_ENABLE;
        if self.config.mode == MODE_INTERRUPT {
            control |= CTRL_INTERRUPT;
        }
        if self.config.enable_gestures != 0 {
            control |= CTRL_GESTURE_MODE;
        }
        if self.config.enable_multi_touch != 0 {
            control |= CTRL_MULTI_TOUCH;
        }
        self.write_mmio(REG_CONTROL, control);
        self.write_mmio(REG_INT_ENABLE, INT_TOUCH | INT_GESTURE | INT_ERROR);
        self.write_mmio(REG_X_MIN, 0);
        self.write_mmio(REG_Y_MIN, 0);
        self.write_mmio(REG_WIDTH, self.config.screen_width);
        self.write_mmio(REG_HEIGHT, self.config.screen_height);
        self.write_mmio(REG_PRESSURE_MAX, 255);

        self.calibration.screen_width = self.config.screen_width;
        self.calibration.screen_height = self.config.screen_height;
        self.initialized.store(true, Ordering::SeqCst);
        true
    }

    fn soft_reset(&mut self) {
        self.write_mmio(REG_RESET, 1);
        delay(RESET_HOLD_LOOPS);
        self.write_mmio(REG_RESET, 0);
    }

    /// Zwraca false po przekroczeniu limitu czasu.
    fn wait_ready(&self) -> bool {
        for _ in 0..READY_TIMEOUT_LOOPS {
            if self.read_mmio(REG_STATUS) & STATUS_BUSY == 0 {
                return true;
            }
            core::hint::spin_loop();
        }
        false
    }

    pub fn shutdown(&mut self) {
        let control = self.read_mmio(REG_CONTROL);
        self.write_mmio(REG_CONTROL, control & !CTRL_ENABLE);
        self.write_mmio(REG_INT_ENABLE, 0);
        self.initialized.store(false, Ordering::SeqCst);
        self.queue.clear();
        self.state = TouchState::new();
    }

    pub fn is_initialized(&self) -> bool {
        self.initialized.load(Ordering::SeqCst)
    }

    /// Odpytywanie: działa tylko w trybie MODE_POLLING.
    pub fn poll(&mut self) -> bool {
        if !self.is_initialized() || self.config.mode != MODE_POLLING {
            return false;
        }
        if self.read_mmio(REG_STATUS) & STATUS_DATA_READY == 0 {
            return false;
        }
        self.service_interrupts()
    }

    pub fn poll_tick(&mut self, tick: u32) -> bool {
        if !self.is_initialized() {
            return false;
        }
        let last = self.last_tick.load(Ordering::SeqCst);
        if tick.wrapping_sub(last) < self.config.poll_interval_ms {
            return false;
        }
        self.last_tick.store(tick, Ordering::SeqCst);
        self.poll()
    }

    /// Obsługa przerwania: działa tylko w trybie MODE_INTERRUPT.
    pub fn interrupt_handler(&mut self) {
        if !self.is_initialized() || self.config.mode != MODE_INTERRUPT {
            return;
        }
        self.service_interrupts();
    }
}

fn delay(loops: u32) {
    for _ in 0..loops {
        core::hint::spin_loop();
    }
}

impl TouchScreenController {
    pub fn read_event(&mut self) -> Option<TouchEvent> {
        self.queue.pop()
    }

    pub fn peek_event(&self) -> Option<TouchEvent> {
        self.queue.peek()
    }

    pub fn event_count(&self) -> u32 {
        self.queue.len()
    }

    pub fn dropped_events(&self) -> u32 {
        self.queue.dropped()
    }

    pub fn clear_events(&mut self) {
        self.queue.clear();
    }

    pub fn set_calibration_point(&mut self, index: usize, raw_x: i32, raw_y: i32, screen_x: i32, screen_y: i32) -> bool {
        self.calibration.set_point(index, raw_x, raw_y, screen_x, screen_y)
    }

    pub fn compute_calibration(&mut self) -> bool {
        self.calibration.compute_matrix()
    }

    pub fn is_calibrated(&self) -> bool {
        self.calibration.calibrated != 0
    }

    pub fn reset_calibration(&mut self) {
        self.calibration.reset();
    }

    /// Mapowanie raw -> ekran z przycinaniem do rozmiaru ekranu.
    pub fn map_raw_to_screen(&self, raw_x: i32, raw_y: i32) -> (i32, i32) {
        let (x, y) = self.calibration.map_to_screen(raw_x, raw_y);
        (
            clamp_i32(x, 0, self.config.screen_width as i32 - 1),
            clamp_i32(y, 0, self.config.screen_height as i32 - 1),
        )
    }

    pub fn get_state(&self) -> TouchState {
        self.state
    }

    pub fn total_events(&self) -> u32 {
        self.total_events.load(Ordering::SeqCst)
    }

    pub fn error_count(&self) -> u32 {
        self.error_count.load(Ordering::SeqCst)
    }

    pub fn screen_size(&self) -> (u32, u32) {
        (self.config.screen_width, self.config.screen_height)
    }

    pub fn set_screen_size(&mut self, width: u32, height: u32) {
        self.config.screen_width = width;
        self.config.screen_height = height;
        self.calibration.screen_width = width;
        self.calibration.screen_height = height;
        if self.is_initialized() {
            self.write_mmio(REG_WIDTH, width);
            self.write_mmio(REG_HEIGHT, height);
        }
    }

    /// Czyta i czyści źródła przerwań, potem przetwarza zdarzenia.
    /// Zwraca true, jeśli powstało jakiekolwiek zdarzenie.
    fn service_interrupts(&mut self) -> bool {
        let int_status = self.read_mmio(REG_INT_STATUS);
        if int_status == 0 {
            return false;
        }
        self.write_mmio(REG_INT_CLEAR, int_status);

        let mut had_event = false;
        if int_status & INT_TOUCH != 0 {
            had_event |= self.process_touch_events();
        }
        if int_status & INT_GESTURE != 0 {
            had_event |= self.process_gesture_event();
        }
        if int_status & INT_ERROR != 0 {
            self.error_count.fetch_add(1, Ordering::SeqCst);
        }
        had_event
    }

    fn process_touch_events(&mut self) -> bool {
        let tick = self.last_tick.load(Ordering::SeqCst) as u64;
        let raw_count = (self.read_mmio(REG_TOUCH_COUNT) & 0xFF).min(MAX_TOUCH_POINTS as u32);
        let mut had_event = false;

        for i in 0..raw_count {
            let base = REG_TOUCH_POINTS + i * TOUCH_POINT_STRIDE;
            let touch_id = (self.read_mmio(base + TOUCH_FIELD_ID) & 0xFF) as u8;
            let raw_x = self.read_mmio(base + TOUCH_FIELD_RAW_X) as i32;
            let raw_y = self.read_mmio(base + TOUCH_FIELD_RAW_Y) as i32;
            let pressure = (self.read_mmio(base + TOUCH_FIELD_PRESSURE) & 0xFF) as u8;
            let width = (self.read_mmio(base + TOUCH_FIELD_WIDTH) & 0xFFFF) as u16;
            let height = (self.read_mmio(base + TOUCH_FIELD_HEIGHT) & 0xFFFF) as u16;

            let (x, y) = self.map_raw_to_screen(raw_x, raw_y);
            let pressed = u16::from(pressure) > self.config.touch_threshold;
            let slot = self.state.find_point(touch_id);

            let event_type = match (slot, pressed) {
                (None, true) => {
                    // Nowy palec: zajmujemy wolny slot. Brak miejsca = pomijamy zdarzenie.
                    let free = match self.state.find_free_slot() {
                        Some(free) => free,
                        None => {
                            self.error_count.fetch_add(1, Ordering::SeqCst);
                            continue;
                        }
                    };
                    self.state.points[free] = TouchPoint {
                        touch_id, x, y, raw_x, raw_y, pressure, width, height, active: 1, reserved: [0; 3],
                    };
                    self.state.active_count = self.state.active_count.saturating_add(1);
                    TouchEventType::Press
                }
                (None, false) => continue, // nieznany i nieaktywny: nic do raportowania
                (Some(idx), false) => {
                    self.state.points[idx].active = 0;
                    self.state.active_count = self.state.active_count.saturating_sub(1);
                    TouchEventType::Release
                }
                (Some(idx), true) => {
                    self.state.points[idx] = TouchPoint {
                        touch_id, x, y, raw_x, raw_y, pressure, width, height, active: 1, reserved: [0; 3],
                    };
                    TouchEventType::Move
                }
            };

            self.state.last_timestamp = tick;
            let event = TouchEvent {
                event_type: event_type as u8,
                touch_id,
                x,
                y,
                raw_x,
                raw_y,
                pressure,
                width,
                height,
                timestamp: tick,
                gesture_id: GestureType::None as u8,
                reserved: [0; 3],
            };
            self.push_event(event);
            had_event = true;
        }
        had_event
    }

    fn process_gesture_event(&mut self) -> bool {
        let gesture_id = (self.read_mmio(REG_GESTURE_ID) & 0xFF) as u8;
        if gesture_id == GestureType::None as u8 {
            return false;
        }
        // Gest ma współrzędne surowe, więc przechodzi przez tę samą kalibrację co dotyk.
        let raw_x = self.read_mmio(REG_GESTURE_X) as i32;
        let raw_y = self.read_mmio(REG_GESTURE_Y) as i32;
        let (x, y) = self.map_raw_to_screen(raw_x, raw_y);
        let event = TouchEvent {
            event_type: TouchEventType::Gesture as u8,
            touch_id: 0,
            x,
            y,
            raw_x,
            raw_y,
            pressure: 0,
            width: 0,
            height: 0,
            timestamp: self.last_tick.load(Ordering::SeqCst) as u64,
            gesture_id,
            reserved: [0; 3],
        };
        self.push_event(event);
        true
    }

    fn push_event(&mut self, event: TouchEvent) {
        // Przy pełnej kolejce zdarzenie jest liczone w queue.dropped().
        self.queue.push(event);
        self.total_events.fetch_add(1, Ordering::SeqCst);
    }

    fn read_mmio(&self, offset: u32) -> u32 {
        unsafe { self.mmio_base.add(offset as usize / 4).read_volatile() }
    }

    fn write_mmio(&self, offset: u32, value: u32) {
        unsafe { self.mmio_base.add(offset as usize / 4).write_volatile(value) }
    }
}

fn clamp_i32(value: i32, min: i32, max: i32) -> i32 {
    if value < min {
        min
    } else if value > max {
        max
    } else {
        value
    }
}

static mut CTRL_INSTANCE: Option<TouchScreenController> = None;

pub(crate) fn ctrl_instance() -> &'static mut TouchScreenController {
    unsafe {
        let slot = &mut *core::ptr::addr_of_mut!(CTRL_INSTANCE);
        if slot.is_none() {
            *slot = Some(TouchScreenController::new());
        }
        match slot {
            Some(ctrl) => ctrl,
            None => unreachable_ctrl(),
        }
    }
}

fn unreachable_ctrl() -> ! {
    // Nie da się dojść: slot został ustawiony tuż wyżej.
    loop {
        core::hint::spin_loop();
    }
}

pub fn touch_driver_init() -> bool {
    ctrl_instance().init()
}

pub fn touch_driver_shutdown() {
    ctrl_instance().shutdown();
}

pub fn touch_driver_detected() -> bool {
    ctrl_instance().detect()
}

pub fn touch_driver_is_initialized() -> bool {
    ctrl_instance().is_initialized()
}

pub fn touch_driver_poll(tick: u32) -> bool {
    ctrl_instance().poll_tick(tick)
}

pub fn touch_driver_interrupt() {
    ctrl_instance().interrupt_handler();
}

pub fn touch_driver_read_event() -> Option<TouchEvent> {
    ctrl_instance().read_event()
}

pub fn touch_driver_peek_event() -> Option<TouchEvent> {
    ctrl_instance().peek_event()
}

pub fn touch_driver_event_count() -> u32 {
    ctrl_instance().event_count()
}

pub fn touch_driver_dropped_events() -> u32 {
    ctrl_instance().dropped_events()
}

pub fn touch_driver_clear_events() {
    ctrl_instance().clear_events();
}

pub fn touch_driver_set_calibration_point(index: usize, raw_x: i32, raw_y: i32, screen_x: i32, screen_y: i32) -> bool {
    ctrl_instance().set_calibration_point(index, raw_x, raw_y, screen_x, screen_y)
}

pub fn touch_driver_compute_calibration() -> bool {
    ctrl_instance().compute_calibration()
}

pub fn touch_driver_is_calibrated() -> bool {
    ctrl_instance().is_calibrated()
}

pub fn touch_driver_reset_calibration() {
    ctrl_instance().reset_calibration();
}

pub fn touch_driver_map_to_screen(raw_x: i32, raw_y: i32) -> (i32, i32) {
    ctrl_instance().map_raw_to_screen(raw_x, raw_y)
}

pub fn touch_driver_total_events() -> u32 {
    ctrl_instance().total_events()
}

pub fn touch_driver_error_count() -> u32 {
    ctrl_instance().error_count()
}

pub fn touch_driver_configure(config: TouchConfig) -> bool {
    ctrl_instance().configure(config)
}