#ifndef _CXCC_STRING_C
#define _CXCC_STRING_C

void *array_indexer(void *array, unsigned char idx, unsigned char size, char cmp) {
#asm
    lda array
    sta $00
    lda array+1
    sta $01
    lda idx
    beq .done
    tax
    lda size
    beq .scan_mode
    sta $02
.stride_loop:
    clc
    lda $00
    adc $02
    sta $00
    bcc .no_carry
    inc $01
.no_carry:
    dex
    bne .stride_loop
    jmp .done
.scan_mode:
    lda cmp
    bmi .scan_hb
    sta $02
    ldy #$00
.scan_loop:
    lda ($00),y
    inc $00
    bne .no_inc
    inc $01
.no_inc:
    cmp $02
    bne .scan_loop
    dex
    bne .scan_loop
    jmp .done
.scan_hb:
    ldy #$00
.hb_loop:
    lda ($00),y
    pha
    inc $00
    bne .hb_no_inc
    inc $01
.hb_no_inc:
    pla
    bpl .hb_loop
    dex
    bne .hb_loop
.done:
    lda $00
    sta array
    lda $01
    sta array+1
#endasm
    return array;
}

int strlen(char *s) {
    int len;
#asm
    lda s
    sta $00
    lda s+1
    sta $01
    lda #$00
    sta $02
    ldy #$00
#if _CXC_C_STRING
.loop:
    lda ($00),y
    bmi .done_hb
    iny
    bne .loop
    inc $01
    inc $02
    jmp .loop
.done_hb:
    iny
    bne .done
    inc $02
.done:
#else
.loop:
    lda ($00),y
    beq .done
    iny
    bne .loop
    inc $01
    inc $02
    jmp .loop
.done:
#endif
    sty $03
    lda $03
    sta len
    lda $02
    sta len+1
#endasm
    return len;
}

char *memset(char *dst, int val, int len) {
#asm
    lda dst
    sta $00
    lda dst+1
    sta $01
    lda len
    sta $02
    lda len+1
    sta $03
    lda val
    sta $04
    ldy #$00
.loop:
    lda $02
    ora $03
    beq .done
    lda $04
    sta ($00),y
    inc $00
    bne .no_inc
    inc $01
.no_inc:
    lda $02
    bne .dec_lo
    dec $03
.dec_lo:
    dec $02
    jmp .loop
.done:
#endasm
    return dst;
}

char *memcpy(char *dst, char *src, int len) {
#asm
    lda dst
    sta $00
    lda dst+1
    sta $01
    lda src
    sta $02
    lda src+1
    sta $03
    lda len
    sta $04
    lda len+1
    sta $05
    ldy #$00
.loop:
    lda $04
    ora $05
    beq .done
    lda ($02),y
    sta ($00),y
    inc $00
    bne .no_dinc
    inc $01
.no_dinc:
    inc $02
    bne .no_sinc
    inc $03
.no_sinc:
    lda $04
    bne .dec_lo
    dec $05
.dec_lo:
    dec $04
    jmp .loop
.done:
#endasm
    return dst;
}

char *strcpy(char *dst, char *src) {
#asm
    lda dst
    sta $00
    lda dst+1
    sta $01
    lda src
    sta $02
    lda src+1
    sta $03
    ldy #$00
.loop:
    lda ($02),y
    sta ($00),y
#if _CXC_C_STRING
    bmi .done
#else
    beq .done
#endif
    iny
    bne .loop
    inc $01
    inc $03
    jmp .loop
.done:
#endasm
    return dst;
}

int strcmp(char *a, char *b) {
    int res;
#asm
    lda a
    sta $00
    lda a+1
    sta $01
    lda b
    sta $02
    lda b+1
    sta $03
    ldy #$00
.loop:
    lda ($00),y
    cmp ($02),y
    bne .diff
    lda ($00),y
#if _CXC_C_STRING
    bmi .equal
#else
    beq .equal
#endif
    iny
    bne .loop
    inc $01
    inc $03
    jmp .loop
.diff:
    sec
    sbc ($02),y
    sta res
    lda #$00
    sbc #$00
    sta res+1
    jmp .done
.equal:
    lda #$00
    sta res
    sta res+1
.done:
#endasm
    return res;
}

#endif
