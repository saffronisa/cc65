; write.s -- sys_write wrapper for Saffron
; int __fastcall__ write(int fd, const void* buf, unsigned count);

.section .text
.global _write

_write:
    ; ABI: r8 = count (fastcall last arg), stack = [buf, fd] (2 bytes each)
    mov     r5, r8                  ; r5 = count
    ld.16   r4, [r2]                ; r4 = buf (load pointer, 16-bit for now)
    ldiuh    r4, #0                  ; zero-extend
    add.64  r2, r2, #2              ; pop buf
    ld.16   r6, [r2]                ; r6 = fd
    add.64  r2, r2, #2              ; pop fd
    ldi     r8, #4                  ; syscall 4 = sys_write
    syscall #0
    ret
