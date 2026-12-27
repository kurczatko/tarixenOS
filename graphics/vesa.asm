VBE_INFO_BUFFER     equ 0x9400
VBE_CONTROLLER_BUFFER equ 0x9000
VBE_HANDOFF_BUFFER  equ 0x0500

; Liczba presetow w preset_table
PRESET_COUNT        equ 9

    xor ax, ax
    mov ds, ax
    mov es, ax

    mov word [best_exact32_mode], 0
    mov word [best_exact24_mode], 0
    mov word [best_fb32_mode], 0
    mov word [best_fb24_mode], 0
    mov dword [best_fb32_area], 0
    mov dword [best_fb24_area], 0
    mov word [target_w], 1920
    mov word [target_h], 1080

    ; --- wybrana rozdzielczosc zapisana w CMOS przez aplikacje USTAWIENIA ---
    ; 0x7D = magic 0xA5, 0x7E = numer presetu, 0x7F = ~numer presetu
    mov al, 0x7D
    out 0x70, al
    in al, 0x71
    cmp al, 0xA5
    jne cmos_preset_done
    mov al, 0x7E
    out 0x70, al
    in al, 0x71
    mov bl, al
    mov al, 0x7F
    out 0x70, al
    in al, 0x71
    not al
    cmp al, bl
    jne cmos_preset_done
    cmp bl, PRESET_COUNT
    jae cmos_preset_done
    xor bh, bh
    shl bx, 2
    mov ax, [preset_table + bx]
    mov [target_w], ax
    mov ax, [preset_table + bx + 2]
    mov [target_h], ax
cmos_preset_done:

    ; wyzeruj bufor VbeInfoBlock (512 bajtow) przed wywolaniem 0x4F00
    xor eax, eax
    mov di, VBE_CONTROLLER_BUFFER
    mov cx, 128
    cld
    rep stosd

    mov dword [VBE_CONTROLLER_BUFFER], 0x32454256   ; "VBE2"
    mov ax, 0x4F00
    mov di, VBE_CONTROLLER_BUFFER
    push ds
    push es
    int 0x10
    pop es
    pop ds
    cmp ax, 0x004F
    jne video_mode_error
    cmp dword [VBE_CONTROLLER_BUFFER], 0x41534556   ; "VESA"
    jne video_mode_error

    mov si, [VBE_CONTROLLER_BUFFER + 0x0E]
    mov ax, [VBE_CONTROLLER_BUFFER + 0x10]
    mov fs, ax
    test ax, ax
    jnz video_mode_loop
    test si, si
    jz video_mode_error

video_mode_loop:
    mov cx, [fs:si]
    cmp cx, 0xFFFF
    je video_mode_select

    ; wyzeruj bufor ModeInfoBlock (256 bajtow), aby nie zostaly smieci w polach VBE 3.0
    xor ax, ax
    mov es, ax
    xor eax, eax
    mov di, VBE_INFO_BUFFER
    mov cx, 64
    cld
    rep stosd

    ; pobierz informacje o trybie, chroniac rejestry przed modyfikacja przez BIOS (VirtualBox)
    mov cx, [fs:si]
    mov [cur_vbe_mode], cx
    mov ax, 0x4F01
    mov di, VBE_INFO_BUFFER
    push ds
    push es
    push fs
    push si
    int 0x10
    pop si
    pop fs
    pop es
    pop ds
    cmp ax, 0x004F
    jne video_mode_next

    ; bit 0 = obslugiwany, bit 4 = graficzny, bit 7 = LFB
    mov ax, [VBE_INFO_BUFFER]
    and ax, 0x0091
    cmp ax, 0x0091
    jne video_mode_next

    ; tylko model Direct Color (6) i niezerowy adres LFB
    cmp byte [VBE_INFO_BUFFER + 0x1B], 6
    jne video_mode_next
    cmp dword [VBE_INFO_BUFFER + 0x28], 0
    je video_mode_next

    ; wymagaj poprawnej wartosci BytesPerScanLine (lub LinBytesPerScanLine dla VBE 3.0)
    mov ax, [VBE_INFO_BUFFER + 0x10]
    cmp byte [VBE_CONTROLLER_BUFFER + 5], 3
    jb .pitch_ok_chk
    mov dx, [VBE_INFO_BUFFER + 0x32]
    test dx, dx
    jz .pitch_ok_chk
    mov ax, dx
.pitch_ok_chk:
    test ax, ax
    jz video_mode_next

    ; akceptuj tylko 24 lub 32 bpp (preferujemy 32 bpp dla zgodnosci z VirtualBox)
    mov bl, [VBE_INFO_BUFFER + 0x19]
    cmp bl, 32
    je .depth_ok
    cmp bl, 24
    jne video_mode_next
.depth_ok:

    ; kernel obsluguje tylko rozdzielczosci od 640x480 do 1920x1080
    mov ax, [VBE_INFO_BUFFER + 0x12]
    mov dx, [VBE_INFO_BUFFER + 0x14]
    cmp ax, 640
    jb video_mode_next
    cmp ax, 1920
    ja video_mode_next
    cmp dx, 480
    jb video_mode_next
    cmp dx, 1080
    ja video_mode_next

    ; dokladne dopasowanie do target_w x target_h?
    cmp ax, [target_w]
    jne .check_fallback
    cmp dx, [target_h]
    jne .check_fallback
    mov cx, [cur_vbe_mode]
    cmp bl, 32
    jne .store_exact24
    mov [best_exact32_mode], cx
    jmp video_mode_next
.store_exact24:
    cmp word [best_exact24_mode], 0
    jne video_mode_next
    mov [best_exact24_mode], cx
    jmp video_mode_next

.check_fallback:
    ; oblicz pole (w * h) w 32-bitowym EAX i zachowaj najwiekszy tryb
    movzx eax, ax
    movzx edx, dx
    mul edx
    mov cx, [cur_vbe_mode]
    cmp bl, 32
    jne .check_fb24
    cmp eax, [best_fb32_area]
    jbe video_mode_next
    mov [best_fb32_area], eax
    mov [best_fb32_mode], cx
    jmp video_mode_next
.check_fb24:
    cmp eax, [best_fb24_area]
    jbe video_mode_next
    mov [best_fb24_area], eax
    mov [best_fb24_mode], cx

video_mode_next:
    add si, 2
    jmp video_mode_loop

video_mode_select:
    ; kolejnosc priorytetow: exact 32bpp -> exact 24bpp -> max 32bpp -> max 24bpp
    mov cx, [best_exact32_mode]
    test cx, cx
    jz .try_exact24
    call try_set_vbe_mode
    jnc video_mode_ready
.try_exact24:
    mov cx, [best_exact24_mode]
    test cx, cx
    jz .try_fb32
    call try_set_vbe_mode
    jnc video_mode_ready
.try_fb32:
    mov cx, [best_fb32_mode]
    test cx, cx
    jz .try_fb24
    call try_set_vbe_mode
    jnc video_mode_ready
.try_fb24:
    mov cx, [best_fb24_mode]
    test cx, cx
    jz video_mode_error
    call try_set_vbe_mode
    jnc video_mode_ready
    jmp video_mode_error

; wejscie: CX = numer trybu VBE
; wyjscie: CF = 0 przy sukcesie (dane zapisane pod 0x0500), CF = 1 przy bledzie
try_set_vbe_mode:
    mov [selected_vbe_mode], cx

    ; ustaw tryb z LFB (bit 14 = 1), wyzeruj bit 15 (czysc VRAM)
    mov bx, cx
    and bx, 0x3FFF
    or bx, 0x4000
    mov ax, 0x4F02
    push ds
    push es
    push fs
    push si
    int 0x10
    pop si
    pop fs
    pop es
    pop ds
    cmp ax, 0x004F
    jne .fail

    ; wymus poczatek wyswietlania na (0, 0) (jesli BIOS obsluguje 0x4F07)
    mov ax, 0x4F07
    xor bx, bx
    xor cx, cx
    xor dx, dx
    push ds
    push es
    push fs
    push si
    int 0x10
    pop si
    pop fs
    pop es
    pop ds

    ; wyzeruj bufor i ponownie pobierz ModeInfoBlock juz po przelaczeniu trybu
    xor ax, ax
    mov ds, ax
    mov es, ax
    xor eax, eax
    mov di, VBE_INFO_BUFFER
    mov cx, 64
    cld
    rep stosd

    mov cx, [selected_vbe_mode]
    mov ax, 0x4F01
    mov di, VBE_INFO_BUFFER
    push ds
    push es
    push fs
    push si
    int 0x10
    pop si
    pop fs
    pop es
    pop ds
    cmp ax, 0x004F
    jne .fail

    cmp dword [VBE_INFO_BUFFER + 0x28], 0
    je .fail

    ; kopiuj ModeInfoBlock do 0x0050:0x0000 (0x0500) i zapisz glowny numer wersji VBE w 0x05FF
    xor ax, ax
    mov ds, ax
    mov si, VBE_INFO_BUFFER
    mov ax, 0x0050
    mov es, ax
    xor di, di
    mov cx, 64
    cld
    rep movsd
    mov al, [VBE_CONTROLLER_BUFFER + 5]
    mov [es:0x00FF], al

    xor ax, ax
    mov es, ax
    clc
    ret
.fail:
    xor ax, ax
    mov ds, ax
    mov es, ax
    stc
    ret

video_mode_error:
    mov ax, 0x0003
    int 0x10
    cli
    hlt
    jmp video_mode_error

cur_vbe_mode:       dw 0
selected_vbe_mode:  dw 0
best_exact32_mode:  dw 0
best_exact24_mode:  dw 0
best_fb32_mode:     dw 0
best_fb24_mode:     dw 0
best_fb32_area:     dd 0
best_fb24_area:     dd 0
target_w:           dw 1920
target_h:           dw 1080

; szerokosc, wysokosc - kolejnosc jak w ustawienia.c
preset_table:
    dw 640, 480
    dw 800, 600
    dw 1024, 768
    dw 1280, 720
    dw 1280, 1024
    dw 1366, 768
    dw 1600, 900
    dw 1680, 1050
    dw 1920, 1080

video_mode_ready:
