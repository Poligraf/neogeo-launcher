| Test cartridge: our own program, no data of any game. Mixes 68000 instructions into a checksum, shows it,
| moves sprites with the joystick and sends sound commands, so that two builds of the emulator can be compared.
        .equ SUM,   0x100000
        .equ FRAME, 0x100004
        .equ FLAG,  0x100008
        .equ POSX,  0x10000a
        .equ POSY,  0x10000c
        .equ BUF,   0x100100
        .text
        .long 0x10F300, 0xC00402
        .org 0x64
        .long vblank
        .org 0x100
        .ascii "NEO-GEO"
        .byte 0
        .word 0x0999
        .long 0x100000
        .long 0x100000
        .word 0x100
        .byte 2, 0
        .long dips, dips, dips
        .org 0x122
        jmp user
        jmp ret
        jmp ret
        jmp ret
        .org 0x200
dips:   .ascii "PANDORY TESTCART"
        .word 0xFFFF, 0xFFFF
        .byte 0xFF, 0xFF
        .fill 10, 1, 0
        .org 0x300
ret:    rts
user:   tst.b 0x10FDAE
        bne.s main
        jmp 0xC00444
main:   lea 0x10F300, %sp
        move.b %d0, 0x300001
        move.w #7, 0x3C000C
        move.l #0x1234ABCD, SUM
        move.w #100, POSX
        move.w #100, POSY
        move.b #1, 0x10FDAF
        lea 0x400000, %a0               | palettes
        move.w #0x0FFF, %d0
        move.w #255, %d1
1:      move.w %d0, (%a0)+
        sub.w #0x0113, %d0
        dbra %d1, 1b
        move.w #1, 0x3C0004             | sprite tiles
        move.w #0, 0x3C0000
        move.w #511, %d1
        moveq #1, %d0
2:      move.w %d0, 0x3C0002
        move.w #0x0100, 0x3C0002
        addq.w #1, %d0
        dbra %d1, 2b
        move.w #0x2000, %sr
loop:   tst.b FLAG
        beq.s loop
        clr.b FLAG
        addq.l #1, FRAME
        move.b %d0, 0x300001
        bsr.w input
        bsr.w work
        bsr.w show
        bsr.w sprites
        move.l FRAME, %d0
        andi.w #31, %d0
        bne.s loop
        move.l SUM, %d0
        andi.w #3, %d0
        addq.w #4, %d0
        move.b %d0, 0x320000
        bra.s loop

vblank: movem.l %d0-%d7/%a0-%a6, -(%sp)
        move.w #4, 0x3C000C
        move.b %d0, 0x300001
        move.b #1, FLAG
        jsr 0xC0044A
        movem.l (%sp)+, %d0-%d7/%a0-%a6
        rte

input:  move.b 0x300000, %d0
        not.b %d0
        btst #0, %d0
        beq.s 1f
        subq.w #2, POSY
1:      btst #1, %d0
        beq.s 2f
        addq.w #2, POSY
2:      btst #2, %d0
        beq.s 3f
        subq.w #2, POSX
3:      btst #3, %d0
        beq.s 4f
        addq.w #2, POSX
4:      andi.l #0xF0, %d0
        add.l %d0, SUM
        move.b 0x10FD96, %d0
        eor.b %d0, SUM+3
        rts

work:   movem.l %d2-%d7/%a2-%a3, -(%sp)
        move.l SUM, %d0
        move.l FRAME, %d1
        lea BUF, %a0
        move.w #199, %d7
1:      add.l %d1, %d0
        rol.l #3, %d0
        move.l %d0, %d2
        mulu.w %d1, %d2
        muls.w %d0, %d1
        add.l %d2, %d1
        move.l %d1, %d3
        move.w %d0, %d4
        ori.w #1, %d4
        andi.l #0x7FFF, %d3
        divu.w %d4, %d3
        eor.l %d3, %d0
        move.l %d2, %d5
        divs.w %d4, %d5
        add.w %d5, %d0
        moveq #0, %d6
        add.l %d0, %d2
        addx.l %d6, %d1
        sub.l %d1, %d3
        subx.l %d2, %d5
        roxr.l #1, %d5
        asl.l #2, %d5
        asr.w #3, %d5
        lsr.l #5, %d5
        roxl.w #1, %d5
        abcd %d0, %d1
        sbcd %d2, %d3
        nbcd %d5
        neg.w %d3
        negx.l %d2
        ext.w %d1
        ext.l %d3
        swap %d1
        scs %d6
        svc %d6
        sgt %d6
        add.w %d6, %d0
        exg %d1, %d2
        btst %d7, %d0
        beq.s 2f
        bchg #5, %d1
2:      bset %d2, %d3
        cmp.w %d1, %d0
        ble.s 3f
        not.l %d0
3:      cmpi.b #0x40, %d1
        bhi.s 4f
        addq.b #7, %d0
4:      move.l %d0, (%a0)+
        move.w %d1, -(%sp)
        add.w (%sp)+, %d0
        move.w %d7, %d6
        andi.w #62, %d6
        lea BUF, %a1
        add.w (%a1,%d6.w), %d0
        move.w table(%pc,%d6.w), %d5
        eor.w %d5, %d0
        movem.l %d0-%d3, -(%sp)
        movem.l (%sp)+, %d0-%d3
        move.w %d0, %d6
        andi.w #12, %d6
        movea.l jumps(%pc,%d6.w), %a2
        jsr (%a2)
        move.w %sr, %d6
        add.w %d6, %d0
        cmpa.l #BUF+256, %a0
        blt.s 5f
        lea BUF, %a0
5:      dbra %d7, 1b
        add.l %d1, %d0
        move.l %d0, SUM
        movem.l (%sp)+, %d2-%d7/%a2-%a3
        rts
jumps:  .long f0, f1, f2, f3
table:  .word 1,3,7,15,31,63,127,255,511,1023,2047,4095,8191,16383,32767,0x8000
        .word 0x1111,0x2222,0x3333,0x4444,0x5555,0x6666,0x7777,0x8888,0x9999,0xaaaa,0xbbbb,0xcccc,0xdddd,0xeeee,0xffff,0x1234
f0:     addi.l #0x01020304, %d0
        rts
f1:     eori.l #0x55AA55AA, %d0
        rts
f2:     link %a6, #-8
        move.l %d0, -4(%a6)
        ror.w #5, %d0
        add.l -4(%a6), %d0
        unlk %a6
        rts
f3:     pea 0x1234.w
        add.l (%sp)+, %d0
        tas BUF+300
        rts

show:   move.w #1, 0x3C0004
        move.w #0x7000+0x42, 0x3C0000
        move.l SUM, %d0
        move.w #7, %d1
        move.w #32, 0x3C0004
1:      rol.l #4, %d0
        move.w %d0, %d2
        andi.w #15, %d2
        addi.w #0x1030, %d2
        move.w %d2, 0x3C0002
        dbra %d1, 1b
        move.w %d0, 0x401FFE
        rts

sprites:
        move.w #0x200, 0x3C0004
        moveq #1, %d3
1:      move.w %d3, %d0
        addi.w #0x8000, %d0
        move.w %d0, 0x3C0000
        move.w #0x0FFF, %d1
        move.w %d1, 0x3C0002            | shrink
        move.w POSY, %d1
        move.w %d3, %d2
        lsl.w #3, %d2
        add.w %d2, %d1
        neg.w %d1
        addi.w #496, %d1
        lsl.w #7, %d1
        addq.w #4, %d1
        move.w %d1, 0x3C0002            | Y, height
        move.w POSX, %d1
        move.w %d3, %d2
        lsl.w #5, %d2
        add.w %d2, %d1
        add.w FRAME+2, %d1
        lsl.w #7, %d1
        move.w %d1, 0x3C0002            | X
        addq.w #1, %d3
        cmpi.w #9, %d3
        bne.s 1b
        rts
        .org 0xFFFE
        .word 0
