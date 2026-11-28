; crt0.s -- Saffron startup code for cc65
; Assemble with: vasmsaffron_oldstyle -Felf crt0.s -o crt0.o

.section .text
.global _start
.extern _main

_start:
    ; Initialize stack pointer (adjust address for your memory map)
    ldiu    r2, #0xEFFFFF
    ldiuh   r2, #0x000000

    ; Zero the BSS section
    ldiu    r10, #__BSS_START__
    ldiuh   r10, #(__BSS_START__ >> 24)
    ldiu    r11, #__BSS_SIZE__
    ldiuh   r11, #(__BSS_SIZE__ >> 24)
    cmp.64  r11, r0
    beq     .bss_done
.bss_loop:
    st.8    [r10], r0
    add.64  r10, r10, #1
    sub.64  r11, r11, #1
    cmp.64  r11, r0
    bne     .bss_loop
.bss_done:

    ; Call main()
    call    _main

    ; Exit: syscall #1 (sys_exit) with return code in r3
    mov     r3, r8
    ldi     r8, #1
    syscall #0

    ; Should not reach here
    hlt
