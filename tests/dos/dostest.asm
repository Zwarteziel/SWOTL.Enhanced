; DOS layer test for ZWZ.DOS.Enhanced.Core: EXEC, EMS, CD-ROM (MSCDEX), mouse event handler, files
org 100h
start:
    mov sp, stack_top
    mov ah, 4Ah                 ; shrink to 4K so EXEC has room
    mov bx, 100h
    int 21h
    mov dx, s_start
    call print
; --- current drive
    mov ah, 19h
    int 21h
    cmp al, 2
    jne .drvbad
    mov dx, s_drive_ok
    call print
.drvbad:
; --- EXEC child.com " hi"
    mov word [pb_tail+2], cs
    mov word [pb_fcb1+2], cs
    mov word [pb_fcb2+2], cs
    mov ax, 4B00h
    mov dx, n_child
    mov bx, pblock
    int 21h
    jc .execbad
    mov ah, 4Dh
    int 21h
    cmp al, 7
    jne .execbad
    mov dx, s_exec_ok
    call print
    jmp .ems
.execbad:
    mov dx, s_exec_bad
    call print
; --- EMS
.ems:
    mov ax, 3D00h
    mov dx, n_emm
    int 21h
    jc .emsbad
    mov bx, ax
    mov ah, 3Eh
    int 21h
    mov ah, 41h
    int 67h
    or ah, ah
    jnz .emsbad
    cmp bx, 0E000h
    jne .emsbad
    mov ah, 43h
    mov bx, 4
    int 67h
    or ah, ah
    jnz .emsbad
    mov [emsh], dx
    mov ax, 4400h               ; page 0 <- logical 0
    xor bx, bx
    int 67h
    push es
    mov ax, 0E000h
    mov es, ax
    mov byte [es:0], 55h
    mov ax, 4400h               ; page 0 <- logical 1
    mov bx, 1
    mov dx, [emsh]
    int 67h
    mov byte [es:0], 0AAh
    mov ax, 4400h               ; back to logical 0
    xor bx, bx
    mov dx, [emsh]
    int 67h
    mov al, [es:0]
    pop es
    cmp al, 55h
    jne .emsbad
    mov ah, 45h
    mov dx, [emsh]
    int 67h
    mov dx, s_ems_ok
    call print
    jmp .cd
.emsbad:
    mov dx, s_ems_bad
    call print
; --- CD-ROM
.cd:
    mov ax, 1500h
    xor bx, bx
    int 2Fh
    cmp bx, 1
    jne .cdbad
    cmp cx, 3
    jne .cdbad
    mov ax, 3D00h
    mov dx, n_cdfile
    int 21h
    jc .cdbad
    mov bx, ax
    mov ah, 3Fh
    mov cx, 5
    mov dx, buf
    int 21h
    jc .cdbad
    mov ah, 3Eh
    int 21h
    cmp word [buf], 'HE'
    jne .cdbad
    cmp word [buf+2], 'LL'
    jne .cdbad
    mov ah, 1Ah                 ; find first on the CD
    mov dx, dta
    int 21h
    mov ah, 4Eh
    mov cx, 0
    mov dx, n_cdfind
    int 21h
    jc .cdbad
    cmp word [dta+1Eh], 'HE'
    jne .cdbad
    mov dx, s_cd_ok
    call print
    jmp .mouse
.cdbad:
    mov dx, s_cd_bad
    call print
; --- mouse event handler
.mouse:
    xor ax, ax
    int 33h
    mov ax, 0Ch
    mov cx, 1Fh                 ; moves and left/right buttons
    push cs
    pop es
    mov dx, mhandler
    int 33h
    sti
    push ds
    mov ax, 40h
    mov ds, ax
    mov bx, [6Ch]
    add bx, 110                 ; about 6 seconds
.wait:
    cmp [6Ch], bx
    jb .wait
    pop ds
    xor ax, ax                  ; reset removes the handler
    int 33h
    cmp word [mcount], 0
    je .mbad
    test word [mconds], 1
    jz .mbad
    test word [mconds], 2
    jz .mbad
    mov dx, s_mouse_ok
    call print
    jmp .files
.mbad:
    mov dx, s_mouse_bad
    call print
; --- files: create, extended open, truename
.files:
    mov ah, 3Ch
    xor cx, cx
    mov dx, n_new
    int 21h
    jc .fbad
    mov bx, ax
    mov ah, 40h
    mov cx, 4
    mov dx, s_data
    int 21h
    mov ah, 3Eh
    int 21h
    mov ax, 6C00h               ; open existing, fail if missing
    mov bx, 0
    mov dx, 1
    mov si, n_new
    int 21h
    jc .fbad
    cmp cx, 1
    jne .fbad
    mov bx, ax
    mov ah, 3Eh
    int 21h
    mov ah, 60h
    mov si, n_new
    push cs
    pop es
    mov di, buf
    int 21h
    cmp word [buf], 'C:'
    jne .fbad
    mov dx, s_files_ok
    call print
    jmp .done
.fbad:
    mov dx, s_files_bad
    call print
.done:
    mov dx, s_end
    call print
    mov ax, 4C00h
    int 21h

mhandler:                       ; AX = condition
    push ds
    push cs
    pop ds
    inc word [mcount]
    or [mconds], ax
    pop ds
    retf

print:
    mov ah, 9
    int 21h
    ret

s_start     db 'DOSTEST start', 13, 10, '$'
s_drive_ok  db 'DRIVE OK', 13, 10, '$'
s_exec_ok   db 'EXEC OK', 13, 10, '$'
s_exec_bad  db 'EXEC FAILED', 13, 10, '$'
s_ems_ok    db 'EMS OK', 13, 10, '$'
s_ems_bad   db 'EMS FAILED', 13, 10, '$'
s_cd_ok     db 'CD OK', 13, 10, '$'
s_cd_bad    db 'CD FAILED', 13, 10, '$'
s_mouse_ok  db 'MOUSE OK', 13, 10, '$'
s_mouse_bad db 'MOUSE FAILED', 13, 10, '$'
s_files_ok  db 'FILES OK', 13, 10, '$'
s_files_bad db 'FILES FAILED', 13, 10, '$'
s_end       db 'DOSTEST end', 13, 10, '$'
s_data      db 'DATA'
n_child     db 'child.com', 0
n_emm       db 'EMMXXXX0', 0
n_cdfile    db 'D:\DOCS\HELLO.TXT', 0
n_cdfind    db 'D:\DOCS\*.TXT', 0
n_new       db 'saves\new.dat', 0
tail        db 3, ' hi', 13
fcb         times 16 db 0
pblock      dw 0
pb_tail     dw tail, 0
pb_fcb1     dw fcb, 0
pb_fcb2     dw fcb, 0
emsh        dw 0
mcount      dw 0
mconds      dw 0
buf         times 64 db 0
dta         times 64 db 0
            times 256 db 0
stack_top:
