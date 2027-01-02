[org 0x7C00]
[bits 16]

KERNEL_SECTORS      equ 2048
KERNEL_START_LBA    equ 126000
STAGE2_LBA          equ 8
STAGE2_SECTORS      equ 4
ISO_IMAGE_LBA       equ 34
MAX_CHUNK           equ 127          ; max sektorow na jedno wywlanie
CODE_SEG            equ 0x08
DATA_SEG            equ 0x10
LIVE_IMAGE_BASE     equ 0x02800000
LIVE_IMAGE_SECTORS  equ 32768

    jmp short boot_start
    nop
    db 'TARIXEN '
    dw 512
    db 1
    dw 192
    db 2
    dw 0
    dw 0
    db 0xF8
    dw 0
    dw 63
    dw 255
    dd 0
    dd 131072
    dd 1024
    dw 0
    dw 0
    dd 2
    dw 1
    dw 6
    times 12 db 0
    db 0x80
    db 0
    db 0x29
    dd 0x20260909
    db 'TARIXENOS  '
    db 'FAT32   '

boot_start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    mov [boot_drive], dl
    cmp dl, 0xE0
    jae .boot_cd
    mov si, stage2_dap
    mov ah, 0x42
    int 0x13
    jc disk_error
    jmp stage2

.boot_cd:
    mov byte [cd_boot], 1
    mov word [stage2_dap_count], 1
    mov word [stage2_dap_buffer_offset], 0x7E00
    mov dword [stage2_dap_lba_low], ISO_IMAGE_LBA + STAGE2_LBA / 4
    mov si, stage2_dap
    mov ah, 0x42
    int 0x13
    jc disk_error
    jmp stage2

disk_error:
    hlt
    jmp disk_error

boot_drive db 0
cd_boot db 0

stage2_dap:
    db 0x10
    db 0
stage2_dap_count:
    dw STAGE2_SECTORS
stage2_dap_buffer_offset:
    dw 0x7E00
    dw 0x0000
stage2_dap_lba_low:
    dd STAGE2_LBA
    dd 0

times 510 - ($ - $$) db 0
dw 0xAA55

stage2:
    jmp stage2_load

video_mode_setup:
%include "graphics/vesa.asm"
    jmp protected_mode_start

stage2_load:
    call bios_clear
    call bios_print_badge
    mov si, boot_loading_message
    call bios_print
    xor ax, ax
    mov es, ax

    mov word [sectors_left], KERNEL_SECTORS
    mov dword [dest_addr], 0x100000
    mov dword [dap_lba_low], KERNEL_START_LBA
    mov dword [dap_lba_high], 0
    cmp byte [cd_boot], 0
    je read_kernel_loop
    mov word [sectors_left], KERNEL_SECTORS / 4
    mov dword [dap_lba_low], ISO_IMAGE_LBA + KERNEL_START_LBA / 4

read_kernel_loop:
    mov ax, [sectors_left]
    test ax, ax
    jz kernel_loaded

    cmp byte [cd_boot], 0
    jne .cd_chunk
    cmp ax, MAX_CHUNK
    jbe .chunk_ok
    mov ax, MAX_CHUNK
    jmp .chunk_ok
.cd_chunk:
    cmp ax, 32
    jbe .chunk_ok
    mov ax, 32
.chunk_ok:
    mov [chunk_sectors], ax
    mov [dap_count], ax

    ; odczyt czesci z dysku do bufora 
    mov dl, [boot_drive]
    mov si, disk_address_packet
    mov ah, 0x42
    int 0x13
    jc disk_error

    ; ustawienie bazy gdt do kopiowania
    mov eax, [dest_addr]
    mov [dst_base_lo], ax
    shr eax, 16
    mov [dst_base_hi], al
    shr eax, 8
    mov [dst_base_top], al

    movzx ecx, word [chunk_sectors]
    cmp byte [cd_boot], 0
    je .copy_512
    shl ecx, 10
    jmp .copy_chunk
.copy_512:
    shl ecx, 8
.copy_chunk:

    ; kopiowanie z 0x10000 do dest_addr
    xor ax, ax
    mov es, ax
    mov si, copy_gdt
    mov ah, 0x87
    int 0x15
    jc disk_error

    ; przesuniecie wskaznikow
    movzx eax, word [chunk_sectors]
    add [dap_lba_low], eax
    cmp byte [cd_boot], 0
    je .advance_512
    shl eax, 11                      ; * 2048 bajtow na plycie CD
    jmp .advance_dest
.advance_512:
    shl eax, 9                       ; * 512 bajtow
.advance_dest:
    add [dest_addr], eax

    mov ax, [chunk_sectors]
    sub [sectors_left], ax
    jmp read_kernel_loop

kernel_loaded:
    cmp byte [cd_boot], 0
    je .mark_disk_boot
    mov word [0x0600], 0x4C49
    jmp .boot_mode_marked
.mark_disk_boot:
    mov word [0x0600], 0
.boot_mode_marked:
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al

    cmp byte [cd_boot], 0
    je .live_image_loaded
    call bios_print_badge
    mov si, live_image_message
    call bios_print
    mov word [sectors_left], LIVE_IMAGE_SECTORS
    mov dword [dest_addr], LIVE_IMAGE_BASE
    mov dword [dap_lba_low], ISO_IMAGE_LBA
    mov dword [dap_lba_high], 0

.live_image_loop:
    mov ax, [sectors_left]
    test ax, ax
    jz .live_image_loaded
    cmp ax, 32
    jbe .live_chunk_ok
    mov ax, 32
.live_chunk_ok:
    mov [chunk_sectors], ax
    mov [dap_count], ax
    mov dl, [boot_drive]
    mov si, disk_address_packet
    mov ah, 0x42
    int 0x13
    jc disk_error

    mov eax, [dest_addr]
    mov [dst_base_lo], ax
    shr eax, 16
    mov [dst_base_hi], al
    shr eax, 8
    mov [dst_base_top], al

    movzx ecx, word [chunk_sectors]
    shl ecx, 10
    xor ax, ax
    mov es, ax
    mov si, copy_gdt
    mov ah, 0x87
    int 0x15
    jc disk_error

    movzx eax, word [chunk_sectors]
    add [dap_lba_low], eax
    shl eax, 11
    add [dest_addr], eax
    mov ax, [chunk_sectors]
    sub [sectors_left], ax
    jmp .live_image_loop

.live_image_loaded:
    jmp video_mode_setup

protected_mode_start:
    ; BIOS VirtualBoxa po int 0x15/AH=0x87 zostawia wylaczona linie A20,
    ; dlatego wlaczamy ja tutaj, po wszystkich wywolaniach BIOS-u
    call enable_a20
    jc a20_error
    cli
    lgdt [gdt_descriptor]

    mov eax, cr0
    or eax, 0x1
    mov cr0, eax
    jmp dword CODE_SEG:protected_mode

; wyjscie: CF = 0 gdy A20 wlaczona, CF = 1 gdy nie udalo sie wlaczyc
enable_a20:
    cli
    cld
    xor ax, ax
    mov ds, ax
    call a20_check
    jnz .ok

    mov ax, 0x2401                   ; 1) BIOS
    int 0x15
    cli
    call a20_check
    jnz .ok

    in al, 0x92                      ; 2) szybka bramka A20
    or al, 2
    and al, 0xFE                     ; bit 0 = reset, musi byc 0
    out 0x92, al
    call a20_check
    jnz .ok

    call kbc_wait                    ; 3) kontroler klawiatury
    mov al, 0xD1
    out 0x64, al
    call kbc_wait
    mov al, 0xDF
    out 0x60, al
    call kbc_wait
    mov cx, 0xFFFF
.retry:
    call a20_check
    jnz .ok
    loop .retry
    stc
    ret
.ok:
    clc
    ret

; porownuje 0000:7DFE z FFFF:7E0E (= 0x107DFE), zawartosc jest przywracana
; wyjscie: ZF = 1 gdy A20 wylaczona (adresy sie zawijaja)
a20_check:
    push ds
    push es
    xor ax, ax
    mov ds, ax
    dec ax
    mov es, ax
    push word [es:0x7E0E]
    push word [ds:0x7DFE]
    mov word [es:0x7E0E], 0x00FF
    mov word [ds:0x7DFE], 0xFF00
    cmp word [es:0x7E0E], 0xFF00
    pop word [ds:0x7DFE]
    pop word [es:0x7E0E]
    pop es
    pop ds
    ret

kbc_wait:
    push cx
    mov cx, 0xFFFF
.loop:
    in al, 0x64
    test al, 2
    jz .done
    loop .loop
.done:
    pop cx
    ret

a20_error:
    mov ax, 0x0003                   ; tryb tekstowy
    int 0x10
    mov si, a20_error_message
    call bios_print
.halt:
    cli
    hlt
    jmp .halt

; dane

bios_print:
    lodsb
    test al, al
    jz .done
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    jmp bios_print
.done:
    ret

bios_print_badge:
    push ax
    push bx
    push dx
    mov ah, 0x03
    xor bh, bh
    int 0x10
    mov [bios_cursor_row], dh
    mov [bios_cursor_col], dl
    mov al, '['
    mov bl, 0x07
    call bios_put_char
    mov al, 'O'
    mov bl, 0x0A
    call bios_put_char
    mov al, 'K'
    mov bl, 0x0A
    call bios_put_char
    mov al, ' '
    mov bl, 0x07
    call bios_put_char
    mov al, ']'
    mov bl, 0x07
    call bios_put_char
    mov ah, 0x02
    xor bh, bh
    mov dh, [bios_cursor_row]
    mov dl, [bios_cursor_col]
    int 0x10
    pop dx
    pop bx
    pop ax
    ret

bios_put_char:
    push ax
    push bx
    push cx
    push dx
    mov [bios_char], al
    mov [bios_attr], bl
    mov ah, 0x02
    xor bh, bh
    mov dh, [bios_cursor_row]
    mov dl, [bios_cursor_col]
    int 0x10
    mov al, [bios_char]
    mov bl, [bios_attr]
    mov ah, 0x09
    mov cx, 1
    xor bh, bh
    int 0x10
    inc byte [bios_cursor_col]
    pop dx
    pop cx
    pop bx
    pop ax
    ret

bios_clear:
    mov ax, 0x0600
    mov bh, 0x07
    xor cx, cx
    mov dx, 0x184F
    int 0x10
    mov ah, 0x02
    xor bh, bh
    xor dx, dx
    int 0x10
    ret

a20_error_message db 'TarixenOS: nie mozna wlaczyc linii A20', 13, 10, 0
boot_loading_message db 'TarixenOS: ladowanie systemu...', 13, 10, 0
live_image_message db 'TarixenOS: kopiowanie obrazu do RAM...', 13, 10, 0
bios_cursor_row db 0
bios_cursor_col db 0
bios_char db 0
bios_attr db 0

dest_addr      dd 0
sectors_left   dw 0
chunk_sectors  dw 0

disk_address_packet:
    db 0x10
    db 0
dap_count:
    dw 0
    dw 0x0000                        ; offset bufora
    dw 0x1000                        ; segment bufora -> 0x10000
dap_lba_low:
    dd KERNEL_START_LBA
dap_lba_high:
    dd 0

copy_gdt:
    dq 0
    dq 0
    ; zrodlo: baza 0x010000
    dw 0xFFFF
    dw 0x0000
    db 0x01
    db 0x93
    dw 0
    ; cel: baza ustawiana dynamicznie
    dw 0xFFFF
dst_base_lo:
    dw 0
dst_base_hi:
    db 0
    db 0x93
    db 0
dst_base_top:
    db 0
    dq 0
    dq 0

align 8
gdt_start:
    dq 0x0000000000000000
    dq 0x00CF9A000000FFFF            ; kod 32-bit
    dq 0x00CF92000000FFFF            ; dane 32-bit
gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1
    dd gdt_start

[bits 32]
protected_mode:
    mov ax, DATA_SEG
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x01000000
    jmp CODE_SEG:0x100000

times 512 * (1 + STAGE2_SECTORS) - ($ - $$) db 0