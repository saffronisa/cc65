; putchar.s -- write one character to stdout
; int __fastcall__ putchar(int c);

.section .text
.global _putchar

_putchar:
    ; r8 = character (fastcall)
    ; Allocate 1 byte on stack for the char buffer
    sub.64  r2, r2, #8          ; align to 8 bytes
    st.8    [r2], r8            ; store char
    mov     r4, r2              ; r4 = buf ptr
    ldi     r5, #1              ; r5 = count = 1
    ldi     r6, #1              ; r6 = fd = stdout
    ldi     r8, #4              ; sys_write
    syscall #0
    ld.8    r8, [r4]            ; restore return value (char written)
    add.64  r2, r2, #8          ; restore sp
    ret
