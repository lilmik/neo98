; SPDX-License-Identifier: GPL-2.0-or-later
; DOSBox Pure mode 13h. Count retraces, rotate the DAC on Space, report on Esc.
; Result is four little-endian words: BIOS ticks, retraces, Space count and errors.
bits 16
cpu 386
org 100h

    cld
    mov ax, 13h
    int 10h
    mov ax, 0a000h
    mov es, ax
    xor di, di
    mov ax, 1010h
    mov bx, 4
.stripe:
    mov cx, 8000
    rep stosw
    add ax, 101h
    dec bx
    jnz .stripe
    call set_colors
    mov ax, 40h
    mov fs, ax
    mov ax, [fs:6ch]
    mov [start], ax
.frame:
    mov dx, 3dah
.active:
    in al, dx
    test al, 8
    jnz .active
.blank:
    in al, dx
    test al, 8
    jz .blank
    inc word [frames]
    ; Move a white tick across the top. Elapsed time comes from the BIOS clock.
    mov di, [column]
    mov byte [es:di], 10h
    inc di
    cmp di, 320
    jb .show
    xor di, di
.show:
    mov [column], di
    mov byte [es:di], 15
    mov ah, 1
    int 16h
    jz .frame
    xor ah, ah
    int 16h
    cmp al, 27
    je .finish
    cmp al, ' '
    jne .frame
    inc word [rotations]
    call set_colors
    jmp .frame
.finish:
    mov ax, [fs:6ch]
    sub ax, [start]
    mov [ticks], ax
    cmp byte [es:8000], 10h
    jne .error
    cmp byte [es:24000], 11h
    jne .error
    cmp byte [es:40000], 12h
    jne .error
    cmp byte [es:56000], 13h
    je .done
.error:
    inc word [errors]
.done:
    mov ax, 3
    int 10h
    mov ah, 3ch
    xor cx, cx
    mov dx, name
    int 21h
    jc .fail
    mov bx, ax
    mov ah, 40h
    mov cx, 8
    mov dx, ticks
    int 21h
    jc .fail
    cmp ax, 8
    jne .fail
    mov ah, 3eh
    int 21h
    jc .fail
    mov ax, 4c00h
    int 21h
.fail:
    mov ax, 4c01h
    int 21h

set_colors:
    mov dx, 3c8h
    mov al, 10h
    out dx, al
    mov ax, [rotations]
    and ax, 3
    mov si, 3
    mul si
    mov dx, 3c9h
    mov si, palette
    add si, ax
    mov cx, 12
    rep outsb
    ret

palette times 2 db 63,0,0, 0,63,0, 0,0,63, 63,63,0
name db 'C:\VGA98.BIN',0
start dw 0
column dw 0
ticks dw 0
frames dw 0
rotations dw 0
errors dw 0
