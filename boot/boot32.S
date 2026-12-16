    .code16
    .section .text
    .globl _start
_start:
    cli
    xor %ax, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov $0x7C00, %sp
    ljmp $0, $mbr_go
mbr_go:
    sti
    mov %dl, 0x5008
    mov $msg_boot, %si
    call print
    mov $0x41, %ah
    mov $0x55AA, %bx
    mov 0x5008, %dl
    int $0x13
    jc 1f
    cmp $0xAA55, %bx
    jne 1f
    movb $1, use_lba
    jmp 2f
1:
    mov $0x08, %ah
    mov 0x5008, %dl
    xor %di, %di
    int $0x13
    jc disk_err
    and $0x3F, %cl
    mov %cl, spt
    inc %dh
    mov %dh, heads
2:  mov $1, %eax
    mov $4, %cx
    mov $0x7E00, %bx
    call read_sectors
    jmp stage2

read_sectors:
    pushal
    cmpb $1, use_lba
    jne rs_chs
    mov %cx, dap_cnt
    mov %bx, dap_off
    mov %es, dap_seg
    mov %eax, dap_lba
    mov $3, %di
rs_retry:
    mov $dap, %si
    mov $0x42, %ah
    mov 0x5008, %dl
    int $0x13
    jnc rs_done
    xor %ah, %ah
    int $0x13
    dec %di
    jnz rs_retry
    jmp disk_err
rs_chs:
    push %eax
    push %cx
    xor %edx, %edx
    movzbl spt, %ecx
    div %ecx
    inc %dl
    mov %dl, %cl
    xor %edx, %edx
    movzbl heads, %esi
    div %esi
    mov %dl, %dh
    mov %al, %ch
    shl $6, %ah
    or %ah, %cl
    mov 0x5008, %dl
    mov $3, %di
rs_chs_retry:
    mov $0x0201, %ax
    int $0x13
    jnc rs_chs_ok
    xor %ah, %ah
    int $0x13
    dec %di
    jnz rs_chs_retry
    jmp disk_err
rs_chs_ok:
    pop %cx
    pop %eax
    inc %eax
    add $512, %bx
    dec %cx
    jnz rs_chs
rs_done:
    popal
    ret

disk_err:
    mov $msg_disk, %si
    call print
halt16:
    cli
    hlt
    jmp halt16

print:
    lodsb
    test %al, %al
    jz 1f
    mov $0x0E, %ah
    mov $7, %bx
    int $0x10
    jmp print
1:  ret

msg_boot: .asciz "Gamma"
msg_disk: .asciz " disk error"
use_lba: .byte 0
spt:     .byte 18
heads:   .byte 2
    .balign 4
dap:     .byte 16, 0
dap_cnt: .word 0
dap_off: .word 0
dap_seg: .word 0
dap_lba: .long 0, 0

    .org 440
    .long 0x47414D4D
    .word 0
    .org 446
    .fill 64, 1, 0
    .word 0xAA55

stage2:
    jmp s2_main
    .balign 4
kernel_sectors: .long 0
kernel_lba:     .long 5

s2_main:
    mov $msg_s2, %si
    call print
    mov $0x2401, %ax
    int $0x15
    in $0x92, %al
    test $2, %al
    jnz 1f
    or $2, %al
    and $0xFE, %al
    out %al, $0x92
1:
    mov $0x100000, %edi
    mov %edi, kdest
    mov kernel_lba, %eax
    mov %eax, klba
load_loop:
    mov kernel_sectors, %ecx
    test %ecx, %ecx
    jz load_done
    cmp $32, %ecx
    jbe 2f
    mov $32, %ecx
2:  mov %cx, kchunk
    push %es
    mov $0x2000, %ax
    mov %ax, %es
    xor %bx, %bx
    mov klba, %eax
    call read_sectors
    pop %es
    call go_unreal
    movzwl kchunk, %ecx
    shl $7, %ecx
    mov $0x20000, %esi
    mov kdest, %edi
3:  mov %ds:(%esi), %eax
    mov %eax, %es:(%edi)
    add $4, %esi
    add $4, %edi
    dec %ecx
    jnz 3b
    mov %edi, kdest
    movzwl kchunk, %eax
    add %eax, klba
    sub %eax, kernel_sectors
    mov $'.', %al
    mov $0x0E, %ah
    mov $7, %bx
    int $0x10
    jmp load_loop
load_done:

    xor %ebx, %ebx
    xor %bp, %bp
    mov $0x5100, %di
e820_next:
    mov $0xE820, %eax
    mov $24, %ecx
    mov $0x534D4150, %edx
    movl $1, %es:20(%di)
    int $0x15
    jc e820_done
    cmp $0x534D4150, %eax
    jne e820_done
    jcxz 4f
    inc %bp
    add $24, %di
    cmp $64, %bp
    jae e820_done
4:  test %ebx, %ebx
    jnz e820_next
e820_done:
    movzwl %bp, %eax
    mov %eax, 0x5000

    mov $0x6000, %di
    movl $0x32454256, (%di)
    mov $0x4F00, %ax
    int $0x10
    cmp $0x004F, %ax
    jne vbe_fail
    movw $0, prio
prio_loop:
    mov prio, %bx
    cmp $prio_count, %bx
    jae vbe_fail
    imul $6, %bx
    add $prio_table, %bx
    mov (%bx), %ax
    mov %ax, want_w
    mov 2(%bx), %ax
    mov %ax, want_h
    mov 4(%bx), %ax
    mov %al, want_bpp
    mov 0x600E, %ax
    mov %ax, mlist_off
    mov 0x6010, %ax
    mov %ax, mlist_seg
mode_loop:
    push %fs
    mov mlist_seg, %ax
    mov %ax, %fs
    mov mlist_off, %si
    mov %fs:(%si), %cx
    pop %fs
    addw $2, mlist_off
    cmp $0xFFFF, %cx
    je next_prio
    mov %cx, cur_mode
    mov $0x4F01, %ax
    mov $0x6400, %di
    int $0x10
    cmp $0x004F, %ax
    jne mode_loop
    mov 0x6400, %ax
    and $0x91, %ax
    cmp $0x91, %ax
    jne mode_loop
    mov 0x6412, %ax
    cmp want_w, %ax
    jne mode_loop
    mov 0x6414, %ax
    cmp want_h, %ax
    jne mode_loop
    mov 0x6419, %al
    cmp want_bpp, %al
    jne mode_loop
    mov cur_mode, %bx
    or $0x4000, %bx
    mov $0x4F02, %ax
    int $0x10
    cmp $0x004F, %ax
    jne mode_loop
    mov cur_mode, %cx
    mov $0x4F01, %ax
    mov $0x6400, %di
    int $0x10
    mov cur_mode, %ax
    mov %ax, 0x5004
    jmp enter_pm
next_prio:
    incw prio
    jmp prio_loop
vbe_fail:
    mov $msg_vbe, %si
    call print
    jmp halt16

enter_pm:
    cli
    lgdt gdt_desc
    mov %cr0, %eax
    or $1, %eax
    mov %eax, %cr0
    ljmp $0x08, $pm32

go_unreal:
    cli
    push %ds
    push %es
    lgdt gdt_desc
    mov %cr0, %eax
    or $1, %eax
    mov %eax, %cr0
    jmp 1f
1:  mov $0x10, %bx
    mov %bx, %ds
    mov %bx, %es
    and $0xFE, %al
    mov %eax, %cr0
    jmp 2f
2:  pop %es
    pop %ds
    sti
    ret

    .code32
pm32:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    mov %ax, %ss
    mov $0x90000, %esp
    mov $0x100000, %eax
    jmp *%eax

    .code16
msg_s2:  .asciz " loading"
msg_vbe: .asciz " - no VESA graphics mode found. Gamma needs a VESA 2.0 graphics card."
    .balign 2
prio_table:
    .word 1024, 768, 32
    .word 1024, 768, 24
    .word 1024, 768, 16
    .word 800, 600, 32
    .word 800, 600, 24
    .word 800, 600, 16
    .word 1280, 1024, 32
    .word 640, 480, 32
    .word 640, 480, 16
    .equ prio_count, 9
prio:      .word 0
want_w:    .word 0
want_h:    .word 0
want_bpp:  .byte 0
    .balign 2
cur_mode:  .word 0
mlist_off: .word 0
mlist_seg: .word 0
kchunk:    .word 0
    .balign 4
kdest:     .long 0
klba:      .long 0
    .balign 8
gdt:
    .quad 0
    .quad 0x00CF9A000000FFFF
    .quad 0x00CF92000000FFFF
gdt_desc:
    .word 23
    .long gdt
    .org 2560
