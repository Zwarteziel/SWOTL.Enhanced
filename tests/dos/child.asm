org 100h
    mov dx, msg
    mov ah, 9
    int 21h
    mov cl, [80h]               ; the command tail, made printable
    xor ch, ch
    mov si, 81h
    mov di, line
    rep movsb
    mov byte [di], '$'
    mov dx, line
    mov ah, 9
    int 21h
    mov dx, crlf
    int 21h
    mov ax, 4C07h
    int 21h
msg  db 'CHILD:$'
crlf db 13, 10, '$'
line times 130 db 0
