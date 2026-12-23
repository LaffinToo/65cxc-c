; .opt bitmask test (standalone assembler): 1=peephole, 2=shrink, 3=both.
; Assembled size must strictly decrease 0 > 1 > 3 and 0 > 2 > 3, and the
; executed result must be identical at every level (t0 at zp $02 == 7).
; Makefile step 9 generates the 0/1/2 variants by sed'ing the .opt line.
        .setcpu "6502"
        .opt 3
        .org $0800
start:  lda #$00
        sta $10
        lda $10
        pha
        pla
        beq l1
        jmp done
l1:     lda #$00
        sta $10
        lda $10
        cmp #$00
        bne done
        lda #$07
done:   sta $02
hang:   jmp hang
