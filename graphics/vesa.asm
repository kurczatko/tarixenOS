VBE_INFO_BUFFER     equ 0x9400
VBE_CONTROLLER_BUFFER equ 0x9000
VBE_HANDOFF_BUFFER  equ 0x0500

; Liczba presetow w preset_table (musi byc zgodna z ustawienia.c)
PRESET_COUNT        equ 8

    mov word [selected_vbe_mode], 0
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

    mov dword [VBE_CONTROLLER_BUFFER], 0x32454256
    mov word [VBE_CONTROLLER_BUFFER + 4], 0
    mov ax, 0x4F00
    mov di, VBE_CONTROLLER_BUFFER
    int 0x10

    mov si, [VBE_CONTROLLER_BUFFER + 0x0E]
    mov ax, [VBE_CONTROLLER_BUFFER + 0x10]
    mov fs, ax
video_mode_loop:
    mov cx, [fs:si]
    cmp cx, 0xFFFF
    je video_mode_check_fallback
    mov ax, 0x4F01
    mov di, VBE_INFO_BUFFER
    push ds
    pop es
    int 0x10
    cmp ax, 0x004F
    jne video_mode_next
    mov ax, [VBE_INFO_BUFFER]
    and ax, 0x0091
    cmp ax, 0x0091
    jne video_mode_next
    cmp byte [VBE_INFO_BUFFER + 0x19], 24
    je video_mode_depth_ok2
    cmp byte [VBE_INFO_BUFFER + 0x19], 32
    jne video_mode_next
video_mode_depth_ok2:
    cmp byte [VBE_INFO_BUFFER + 0x1B], 6
    jne video_mode_next
    cmp dword [VBE_INFO_BUFFER + 0x28], 0
    je video_mode_next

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

    ; czy to dokladnie wybrana rozdzielczosc?
    cmp ax, [target_w]
    jne video_mode_check_fallback_store
    cmp dx, [target_h]
    jne video_mode_check_fallback_store
    mov cx, [fs:si]
    mov [selected_vbe_mode], cx
    mov ax, 0x4F02
    mov bx, [selected_vbe_mode]
    or bx, 0x4000
    push si
    int 0x10
    pop si
    cmp ax, 0x004F
    jne video_mode_next
    mov ax, 0x4F01
    mov cx, [selected_vbe_mode]
    mov di, VBE_INFO_BUFFER
    push ds
    pop es
    push si
    int 0x10
    pop si
    cmp ax, 0x004F
    jne video_mode_next
    push si
    mov si, VBE_INFO_BUFFER
    mov ax, 0x0050
    mov es, ax
    xor di, di
    mov cx, 64
    cld
    rep movsd
    mov al, [VBE_CONTROLLER_BUFFER + 5]
    mov [es:0x00FF], al
    pop si
    jmp video_mode_ready

video_mode_check_fallback_store:
    cmp word [selected_vbe_mode], 0
    jne video_mode_next
    mov cx, [fs:si]
    mov [selected_vbe_mode], cx
video_mode_next:
    add si, 2
    jmp video_mode_loop

video_mode_check_fallback:
    cmp word [selected_vbe_mode], 0
    je video_mode_error
    mov cx, [selected_vbe_mode]
    mov ax, 0x4F02
    mov bx, [selected_vbe_mode]
    or bx, 0x4000
    int 0x10
    cmp ax, 0x004F
    jne video_mode_error
    mov ax, 0x4F01
    mov di, VBE_INFO_BUFFER
    push ds
    pop es
    int 0x10
    cmp ax, 0x004F
    jne video_mode_error
    push si
    mov si, VBE_INFO_BUFFER
    mov ax, 0x0050
    mov es, ax
    xor di, di
    mov cx, 64
    cld
    rep movsd
    mov al, [VBE_CONTROLLER_BUFFER + 5]
    mov [es:0x00FF], al
    pop si
    jmp video_mode_ready

video_mode_error:
    mov ax, 0x0003
    int 0x10
    cli
    hlt
    jmp video_mode_error

selected_vbe_mode:
    dw 0
target_w:
    dw 1920
target_h:
    dw 1080

; szerokosc, wysokosc - kolejnosc jak w ustawienia.c
preset_table:
    dw 640, 480
    dw 800, 600
    dw 1024, 768
    dw 1280, 720
    dw 1280, 1024
    dw 1366, 768
    dw 1600, 900
    dw 1920, 1080

video_mode_ready: