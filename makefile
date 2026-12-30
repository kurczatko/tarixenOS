BUILD_DIR := build
ISO_DIR := $(BUILD_DIR)/iso

BOOT_BIN32 := $(BUILD_DIR)/boot.bin
KERNEL_ELF32 := $(BUILD_DIR)/kernel32.elf
KERNEL_BIN32 := $(BUILD_DIR)/kernel32.bin
OS_IMAGE := $(BUILD_DIR)/tarixenOS.img
# Domyslne tapety: pliki BMP 1920x1080, 24 bpp (generowane z JPEG-ow przez ImageMagick)
TAPETA_BMP := $(BUILD_DIR)/tapeta.bmp
TAPETA_JASNA_BMP := $(BUILD_DIR)/tapeta_jasna.bmp
KERNEL_MAX_SECTORS := 2048
USER_APPS := $(BUILD_DIR)/TEST.ELF
FLOPPY_SIZE := 67108864
FAT32_SECTORS := 125952
KERNEL_START_LBA := 126000

UEFI_BIN := $(BUILD_DIR)/uefi64.bin
KERNEL_ELF64 := $(BUILD_DIR)/kernel64.elf
ISO_IMAGE := $(BUILD_DIR)/tarixenOS.iso

CC32 := cc
CC64 := cc
CXX := g++
LD32 := ld
LD64 := ld
OBJCOPY := objcopy
NASM := nasm

export PATH := $(HOME)/.cargo/bin:$(HOME)/bin:$(PATH)

CFLAGS32 := -m32 -Os -ffreestanding -fno-pic -fno-pie -nostdlib -nostdinc -Wall -Wextra -I. -Iinclude -Iinclude/printf -Ilib -Ikernel -Ikernel/core -Ikernel/memory -Ikernel/sys -Ikernel/security -Ikernel/config -Ikernel/loader -Ikernel/drivers -Ikernel/arch -Ikernel/apps -Ikernel/misc -Igraphics -fno-stack-protector -Wno-incompatible-pointer-types
CFLAGS64 := -m64 -ffreestanding -fno-pic -fno-pie -nostdlib -nostdinc -Wall -Wextra -Iinclude -Iinclude/printf -Ikernel -Ikernel/core -Ikernel/memory -Ikernel/sys -Ikernel/security -Ikernel/shell -Ikernel/config -Ikernel/loader -Ikernel/drivers -Ikernel/arch -Ikernel/apps -Igraphics -fno-stack-protector -mcmodel=kernel -mno-red-zone
CXXFLAGS := -m32 -Os -ffreestanding -fno-exceptions -fno-rtti -nostdlib -nostdinc -Wall -Wextra -Werror -I. -Iinclude -Iinclude/printf -Ilib/kstd -Ikernel -Ikernel/core -Ikernel/memory -Ikernel/sys -Ikernel/security -Ikernel/shell -Ikernel/config -Ikernel/loader -Ikernel/drivers -Ikernel/arch -Ikernel/apps -Igraphics -fno-stack-protector
LDFLAGS32 := -m elf_i386 -T boot/linker.ld
LDFLAGS64 := -T linker64.ld

KERNEL_SOURCES := $(wildcard kernel/*/*.c) kernel/sound.c $(wildcard sounds/*.c) kernel/core/proces.cpp kernel/drivers/driver_manager.cpp kernel/drivers/hal_gfx.cpp kernel/apps/browser_css.cpp kernel/apps/browser_js.cpp $(wildcard kernel/arch/*.S) $(wildcard kernel/*/*/*.c) $(wildcard include/printf/*.c) $(wildcard drivers/audio/*.c) $(wildcard drivers/audio/*.cpp) drivers/gsm/gsm.c $(wildcard drivers/core/*.c) $(wildcard drivers/core/*.cpp) $(wildcard drivers/baterie/*.c) $(wildcard drivers/baterie/*.cpp) $(wildcard drivers/acpi/*.c) $(wildcard drivers/acpi/*.cpp) $(wildcard drivers/internet/*.c) $(wildcard drivers/internet/*.cpp) drivers/network/e1000.c drivers/network/rtl8111.c drivers/network/rtl8111h.c drivers/network/hp_pclan.c drivers/network/e1000e.c drivers/network/i210.c drivers/network/i217.cpp drivers/network/intel_82599es.c drivers/network/3c900.c drivers/network/3c905b.c drivers/network/rtl8139.c drivers/network/ne2000.c drivers/network/ne2000_isa.c drivers/network/ne2100.c drivers/network/ne1000_isa.c drivers/network/3c509.c drivers/network/pcnet.c drivers/network/virtio_net.c drivers/network/virtio_net_legacy.c drivers/network/sun_gem.c drivers/network/vmxnet3.c $(wildcard drivers/usb/*.c) $(wildcard drivers/usb/*/*.c) $(wildcard drivers/*.S) $(wildcard drivers/usb/core/*.S) $(wildcard drivers/sound/*.c) $(wildcard drivers/sound/*.cpp) $(wildcard drivers/sound/audigy/*.cpp) $(wildcard drivers/karty_dzwiekowe/*.cpp) $(wildcard drivers/kontrolery/*.cpp) $(wildcard drivers/plyty_glowne/*.c) $(wildcard drivers/plyty_glowne/*.cpp) $(wildcard drivers/hid/touchpady/*.cpp) $(wildcard drivers/hid/kamerki/*.cpp) $(wildcard drivers/karty_graficzne/*.cpp) $(wildcard drivers/karty_graficzne/amd/*.cpp) $(wildcard drivers/karty_graficzne/nvidia/*.cpp) $(wildcard drivers/bluetooth/*.cpp) $(wildcard drivers/input/*.c) $(wildcard drivers/input/*.cpp) $(wildcard drivers/storage/*.c) $(wildcard drivers/storage/*.cpp) $(wildcard drivers/video/*.c) $(wildcard drivers/video/*.cpp) $(wildcard graphics/*.c) $(wildcard fs/*.c) $(wildcard scripts/*.c) tools/cc_os.c tools/lexer_os.c tools/codegen_os.c user/konta.c user/tapeta.c $(wildcard rust/drivers/karty_graficzne/amd/*.rs) $(wildcard rust/drivers/karty_graficzne/nvidia/*.rs) $(wildcard rust/drivers/karty_graficzne/3dfx/*.rs) $(wildcard rust/drivers/wifi/*.rs) rust/drivers/ekrany_dotykowe/lib.rs $(wildcard rust/drivers/kamerki/*.rs) lib/string.c lib/math.c lib/errno.c lib/signal.c lib/locale.c lib/ctype.c lib/assert.c net/net.c
KERNEL_SOURCES += $(wildcard lib/kstd/*.cpp)

KERNEL_OBJECTS32 := $(patsubst %.c,$(BUILD_DIR)/%.o,$(filter %.c,$(KERNEL_SOURCES))) $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(filter %.cpp,$(KERNEL_SOURCES))) $(patsubst %.S,$(BUILD_DIR)/%.o,$(filter %.S,$(KERNEL_SOURCES))) $(RUST_OBJECTS)
RUST_SOURCES := $(shell find rust -name "*.rs" 2>/dev/null)
RUST_OBJECTS := $(patsubst rust/%.rs,$(BUILD_DIR)/rust_%.o,$(RUST_SOURCES))
KERNEL_OBJECTS64 := $(patsubst %.c,$(BUILD_DIR)/%64.o,$(filter %.c,$(KERNEL_SOURCES))) $(patsubst %.cpp,$(BUILD_DIR)/%64.o,$(filter %.cpp,$(KERNEL_SOURCES))) $(patsubst %.S,$(BUILD_DIR)/%64.o,$(filter %.S,$(KERNEL_SOURCES)))

.PHONY: all image iso clean run user_apps

all: image

image: $(OS_IMAGE)

iso: $(ISO_IMAGE)

user_apps: $(USER_APPS)

$(BUILD_DIR)/TEST.ELF: user/apps/test_syscall.c user/apps/user.ld | $(BUILD_DIR)
	$(CC32) $(CFLAGS32) -c $< -o $(BUILD_DIR)/test_syscall.o
	$(LD32) -m elf_i386 -nostdlib -T user/apps/user.ld -o $@ $(BUILD_DIR)/test_syscall.o

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)
	mkdir -p $(BUILD_DIR)/kernel/core $(BUILD_DIR)/kernel/memory $(BUILD_DIR)/kernel/sys $(BUILD_DIR)/kernel/security $(BUILD_DIR)/kernel/config $(BUILD_DIR)/kernel/loader $(BUILD_DIR)/kernel/drivers $(BUILD_DIR)/kernel/arch $(BUILD_DIR)/kernel/apps $(BUILD_DIR)/kernel/apps/appdownload $(BUILD_DIR)/kernel/misc $(BUILD_DIR)/kernel/syscalls $(BUILD_DIR)/drivers $(BUILD_DIR)/graphics $(BUILD_DIR)/user $(BUILD_DIR)/fs $(BUILD_DIR)/lib $(BUILD_DIR)/tools $(BUILD_DIR)/include/printf $(BUILD_DIR)/boot
	mkdir -p $(ISO_DIR)

$(BOOT_BIN32): boot/boot.asm graphics/vesa.asm | $(BUILD_DIR)
	$(NASM) -f bin $< -o $@

$(UEFI_BIN): uefi64.asm | $(BUILD_DIR)
	$(NASM) -f bin $< -o $@

$(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	mkdir -p $(dir $@)
	$(CC32) $(CFLAGS32) -c $< -o $@

$(BUILD_DIR)/drivers/sound/sound_adapter.o: drivers/sound/sound_adapter.cpp | $(BUILD_DIR)
	mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -Wno-error -c $< -o $@

$(BUILD_DIR)/%.o: %.cpp | $(BUILD_DIR)
	mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/rust_%.o: rust/%.rs | $(BUILD_DIR)
	mkdir -p $(dir $@)
	@if ! command -v rustc >/dev/null 2>&1; then \
		echo "Blad: brak narzedzia rustc. Kompilacja Rust jest wymagana, brak fallbacku."; \
		exit 1; \
	fi
	rustc -Z unstable-options -C symbol-mangling-version=legacy --target i686-unknown-linux-gnu -C opt-level=2 -C panic=abort -C link-arg=-ffreestanding -C link-arg=-nostdlib -C link-arg=-nostdinc -C link-arg=-nodefaultlibs -C link-arg=-fno-exceptions -C link-arg=-fno-rtti -C link-arg=-fno-stack-protector -C link-arg=-m32 -C link-arg=-nostdinc -C linker-flavor=ld -C link-arg=-melf_i386 --crate-type lib $< -o $@ || (rm -f $@ && exit 1)

$(BUILD_DIR)/%.o: %.S | $(BUILD_DIR)
	mkdir -p $(dir $@)
	$(CC32) $(CFLAGS32) -c $< -o $@

# Tapety BMP: 1920x1080, 24 bpp, bez kompresji, bez kanalu alfa (BMP3 = naglowek BITMAPINFOHEADER)
$(TAPETA_BMP): tapety/IMG_0449.JPEG | $(BUILD_DIR)
	magick $< -auto-orient -resize 1920x1080! -alpha off -depth 8 -type TrueColor BMP3:$@

$(TAPETA_JASNA_BMP): tapety/IMG_0395.JPEG | $(BUILD_DIR)
	magick $< -auto-orient -resize 1920x1080! -alpha off -depth 8 -type TrueColor BMP3:$@

$(BUILD_DIR)/%64.o: %.S | $(BUILD_DIR)
	mkdir -p $(dir $@)
	$(CC64) $(CFLAGS64) -c $< -o $@ || touch $@

$(BUILD_DIR)/%64.o: %.c | $(BUILD_DIR)
	mkdir -p $(dir $@)
	@if command -v x86_64-elf-gcc >/dev/null 2>&1; then \
		x86_64-elf-gcc $(CFLAGS64) -c $< -o $@; \
	else \
		echo "Pomijam x86_64 (brak toolchain, użyj make image)"; \
		touch $@; \
	fi

$(BUILD_DIR)/%64.o: %.cpp | $(BUILD_DIR)
	@if command -v x86_64-elf-g++ >/dev/null 2>&1; then \
		mkdir -p $(dir $@); \
		x86_64-elf-g++ $(CFLAGS64) -fno-exceptions -fno-rtti -c $< -o $@ || touch $@; \
	else \
		touch $@; \
	fi

$(KERNEL_ELF32): $(KERNEL_OBJECTS32) boot/linker.ld | $(BUILD_DIR)
	$(LD32) $(LDFLAGS32) -o $@ $(KERNEL_OBJECTS32)

$(KERNEL_ELF64): $(KERNEL_OBJECTS64) linker64.ld | $(BUILD_DIR)
	@if command -v x86_64-elf-ld >/dev/null 2>&1; then \
		x86_64-elf-ld $(LDFLAGS64) -o $@ $(KERNEL_OBJECTS64); \
	else \
		echo "Pomijam UEFI64 kernel (brak toolchain)"; \
		$(CC64) $(CFLAGS64) -nostdlib -nodefaultlibs -T linker64.ld -o $@ $(KERNEL_OBJECTS64) || touch $@; \
	fi

$(KERNEL_BIN32): $(KERNEL_ELF32)
	$(OBJCOPY) -O binary $< $@

$(OS_IMAGE): $(BOOT_BIN32) $(KERNEL_BIN32) $(TAPETA_BMP) $(TAPETA_JASNA_BMP) $(USER_APPS) scripts/check_kernel_memory.py | $(BUILD_DIR)
	python3 scripts/check_kernel_memory.py $(KERNEL_ELF32) $(KERNEL_BIN32) $(KERNEL_MAX_SECTORS)
	dd if=/dev/zero of=$@ bs=$(FLOPPY_SIZE) count=1 status=none
	dd if=/dev/zero of=$(BUILD_DIR)/fat32.img bs=512 count=$(FAT32_SECTORS) status=none
	@if command -v mkfs.fat >/dev/null 2>&1; then \
		mkfs.fat -F 32 -S 512 -s 1 -R 32 -n TARIXENOS $(BUILD_DIR)/fat32.img >/dev/null; \
	else \
		echo "Brak mkfs.fat - obraz nie zostanie sformatowany jako FAT32"; exit 1; \
	fi
	dd if=$(BUILD_DIR)/fat32.img of=$@ conv=notrunc status=none
	dd if=$(BOOT_BIN32) of=$@ bs=1 count=3 conv=notrunc status=none
	dd if=$(BOOT_BIN32) of=$@ bs=1 skip=90 seek=90 count=420 conv=notrunc status=none
	dd if=$(BOOT_BIN32) of=$@ bs=512 skip=1 seek=8 count=4 conv=notrunc status=none
	@kernel_size=$$(stat -c %s $(KERNEL_BIN32)); \
	if [ $$kernel_size -gt $$(( $(KERNEL_MAX_SECTORS) * 512 )) ]; then \
		echo "Kernel jest za duzy: $$kernel_size bajtow"; exit 1; \
	fi
	mcopy -i $@ $(TAPETA_BMP) ::/TAPETA.BMP
	mcopy -i $@ $(TAPETA_JASNA_BMP) ::/TAPETAJ.BMP
	mcopy -i $@ $(BUILD_DIR)/TEST.ELF ::/TEST.ELF
	dd if=$(KERNEL_BIN32) of=$@ bs=512 seek=$(KERNEL_START_LBA) conv=notrunc status=none
	@if [ -f $(UEFI_BIN) ]; then \
		echo "UEFI stub gotowy (img BIOS32)"; \
	fi

$(ISO_IMAGE): $(UEFI_BIN) $(KERNEL_ELF64) | $(ISO_DIR)
	mkdir -p $(ISO_DIR)
	cp -f $(KERNEL_ELF64) $(ISO_DIR)/kernel64.elf || cp -f build/kernel64.elf $(ISO_DIR)/kernel64.elf || touch $(ISO_DIR)/kernel64.elf
	cp $(UEFI_BIN) $(ISO_DIR)/bootx64.efi
	@if command -v xorriso >/dev/null 2>&1; then \
		xorriso -as mkisofs -o $@ \
			-b bootx64.efi \
			-no-emul-boot -boot-load-size 4 -boot-info-table \
			--efi-boot bootx64.efi \
			$(ISO_DIR); \
	else \
		echo "nie ma xorriso sam se rob"; \
	fi

clean:
	rm -rf build
run: image
	qemu-system-x86_64 -m 2G -vga std -display sdl -boot c -drive file=$(OS_IMAGE),format=raw -machine pc -cpu max -netdev user,id=net0 -device ne2k_pci,netdev=net0 --enable-kvm -usb -device usb-kbd -device usb-mouse -serial stdio -audiodev pa,id=snd0 -machine pcspk-audiodev=snd0
