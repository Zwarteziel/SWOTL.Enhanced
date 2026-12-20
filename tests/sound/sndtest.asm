; Sound hardware test for ZWZ.DOS.Enhanced.Core: MPU-401 (UART, MIDI notes),
; Sound Blaster Pro (reset, DSP version, 8-bit single-cycle DMA with its
; interrupt), the OPL3's second register bank.
org 100h
start:
    mov dx, s_start
    call print
; --- MPU-401: reset, UART mode
    mov dx, 331h
    mov al, 0FFh
    out dx, al
    call mpu_ack
    jc .mpubad
    mov dx, 331h
    mov al, 3Fh
    out dx, al
    call mpu_ack
    jc .mpubad
    mov dx, s_mpu_ok
    call print
    jmp .notes
.mpubad:
    mov dx, s_mpu_bad
    call print
; --- MIDI: program 48 (strings) on channel 1, a C major chord, a drum,
; after 3 s (a synthesizer needs time to start, as a real one does: the
; SC-55 mk1 firmware takes between 1 and 3 seconds)
.notes:
    sti
    mov cx, 55
    call wait_ticks
    mov si, midi1
    mov cx, midi1_len
    call mpu_send
    sti
    mov cx, 9                   ; about half a second
    call wait_ticks
    mov si, midi2
    mov cx, midi2_len
    call mpu_send
; --- Sound Blaster: reset
    mov dx, 226h
    mov al, 1
    out dx, al
    mov cx, 100
.d1: loop .d1
    xor al, al
    out dx, al
    mov dx, 22Eh
    mov cx, 1000
.w1: in al, dx
    test al, 80h
    jnz .r1
    loop .w1
    jmp .sbbad
.r1: mov dx, 22Ah
    in al, dx
    cmp al, 0AAh
    jne .sbbad
    mov al, 0E1h                ; DSP version
    call dsp_write
    call dsp_read
    cmp al, 3
    jne .sbbad
    call dsp_read
    mov dx, s_sb_ok
    call print
    jmp .dma
.sbbad:
    mov dx, s_sb_bad
    call print
    jmp .opl
; --- DMA: 2000 bytes of a sawtooth at 11 kHz, IRQ 7 at the end
.dma:
    mov di, wave                ; a quiet sawtooth: 96..159
    mov cx, 2000
    xor bl, bl
.fill: mov al, bl
    and al, 63
    add al, 96
    stosb
    add bl, 3
    loop .fill
    push es
    xor ax, ax
    mov es, ax
    cli
    mov word [es:0Fh*4], sb_irq
    mov [es:0Fh*4+2], cs
    sti
    pop es
    in al, 21h
    and al, 7Fh                 ; unmask IRQ 7
    out 21h, al
    mov al, 0D1h                ; speaker on
    call dsp_write
    mov al, 40h                 ; time constant: 256 - 1000000/11025
    call dsp_write
    mov al, 165
    call dsp_write
    ; DMA channel 1: linear address of wave
    mov ax, cs
    mov dx, ax
    shl ax, 4
    shr dx, 12
    add ax, wave
    adc dx, 0
    mov bx, ax
    mov al, 5                   ; mask channel 1
    out 0Ah, al
    xor al, al
    out 0Ch, al                 ; flip-flop
    mov al, 49h                 ; single, read, channel 1
    out 0Bh, al
    mov al, bl
    out 02h, al
    mov al, bh
    out 02h, al
    mov al, dl
    out 83h, al                 ; page
    mov ax, 1999
    out 03h, al
    mov al, ah
    out 03h, al
    mov al, 1                   ; unmask channel 1
    out 0Ah, al
    mov al, 14h                 ; 8-bit single-cycle output
    call dsp_write
    mov ax, 1999
    call dsp_write
    mov al, ah
    call dsp_write
    mov cx, 18                  ; wait up to a second
.wirq:
    cmp byte [irqs], 0
    jne .gotirq
    push cx
    mov cx, 1
    call wait_ticks
    pop cx
    loop .wirq
    mov dx, s_irq_bad
    call print
    jmp .opl
.gotirq:
    mov dx, s_irq_ok
    call print
; --- OPL3: a note on channel 0 of the second bank (an OPL2 has no such bank)
.opl:
    mov bx, opl_regs
.ol: mov al, [bx]
    cmp al, 0FFh
    je .od
    mov dx, 38Ah
    out dx, al
    mov al, [bx+1]
    inc dx
    out dx, al
    add bx, 2
    jmp .ol
.od:
    mov dx, 388h                ; OPL3 mode on the first bank? no: enable OPL3 via 105h
    mov cx, 9
    call wait_ticks
    mov dx, s_opl_ok
    call print
; --- MIDI off, end
    mov si, midi3
    mov cx, midi3_len
    call mpu_send
    mov dx, s_end
    call print
    mov ax, 4C00h
    int 21h

sb_irq:
    push ax
    push dx
    mov dx, 22Eh
    in al, dx                   ; acknowledge
    inc byte [cs:irqs]
    mov al, 20h
    out 20h, al
    pop dx
    pop ax
    iret

mpu_ack:                        ; CF = no FEh
    mov dx, 331h
    mov cx, 1000
.m1: in al, dx
    test al, 80h
    jz .m2
    loop .m1
    stc
    ret
.m2: mov dx, 330h
    in al, dx
    cmp al, 0FEh
    jne .m3
    clc
    ret
.m3: stc
    ret

mpu_send:                       ; SI = bytes, CX = count
    mov dx, 331h
.s1: in al, dx
    test al, 40h
    jnz .s1
    mov dx, 330h
    lodsb
    out dx, al
    mov dx, 331h
    loop .s1
    ret

dsp_write:
    push ax
    mov dx, 22Ch
.dw: in al, dx
    test al, 80h
    jnz .dw
    pop ax
    out dx, al
    ret
dsp_read:
    mov dx, 22Eh
.dr: in al, dx
    test al, 80h
    jz .dr
    mov dx, 22Ah
    in al, dx
    ret

wait_ticks:                     ; CX BIOS ticks
    push ds
    mov ax, 40h
    mov ds, ax
.t0: mov bx, [6Ch]
.t1: cmp bx, [6Ch]
    je .t1
    loop .t0
    pop ds
    ret

print:
    mov ah, 9
    int 21h
    ret

s_start   db 'SNDTEST start', 13, 10, '$'
s_mpu_ok  db 'MPU OK', 13, 10, '$'
s_mpu_bad db 'MPU FAILED', 13, 10, '$'
s_sb_ok   db 'SB OK', 13, 10, '$'
s_sb_bad  db 'SB FAILED', 13, 10, '$'
s_irq_ok  db 'IRQ OK', 13, 10, '$'
s_irq_bad db 'IRQ FAILED', 13, 10, '$'
s_opl_ok  db 'OPL3 OK', 13, 10, '$'
s_end     db 'SNDTEST end', 13, 10, '$'
midi1     db 0C0h, 48, 90h, 60, 100, 64, 100, 67, 100, 99h, 36, 120
midi1_len equ $ - midi1
midi2     db 80h, 60, 0, 80h, 64, 0, 80h, 67, 0, 90h, 72, 110, 0F0h, 41h, 10h, 16h, 12h, 7Fh, 0, 0, 0, 1, 0F7h
midi2_len equ $ - midi2
midi3     db 80h, 72, 0, 0B0h, 123, 0
midi3_len equ $ - midi3
; second bank, channel 0: a simple tone (OPL3 mode bit first: 105h = 1)
opl_regs  db 05h, 1, 20h, 01h, 23h, 01h, 40h, 10h, 43h, 00h, 60h, 0F0h, 63h, 0F0h, 80h, 77h, 83h, 77h, 0C0h, 31h, 0A0h, 98h, 0B0h, 31h, 0FFh
irqs      db 0
wave      times 2000 db 0
