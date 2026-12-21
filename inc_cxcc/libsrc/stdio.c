#ifndef _CXCC_STDIO_C
#define _CXCC_STDIO_C

void putchar(int c) {
#asm
    lda c
#if MACHINE_NEWLINE != 10
    cmp #10
    bne .no_nl
    lda #MACHINE_NEWLINE
.no_nl:
#endif
#if MACHINE_HIGHBIT
    ora #$80
#endif
    jsr COUT
#endasm
}

int getchar(void) {
    int ch;
#asm
    jsr RDKEY
    and #$7F
    sta ch
    lda #$00
    sta ch+1
#endasm
    return ch;
}

void fputs(char *s) {
#asm
    lda s
    sta $00
    lda s+1
    sta $01
    ldy #$00
#if _CXC_C_STRING
.loop:
    lda ($00),y
    pha
#if MACHINE_NEWLINE != 10
    and #$7F
    cmp #10
    bne .no_nl
    lda #MACHINE_NEWLINE
.no_nl:
#endif
#if MACHINE_HIGHBIT
    ora #$80
#else
    and #$7F
#endif
    sty $02
    jsr COUT
    ldy $02
    pla
    bmi .done
    iny
    bne .loop
    inc $01
    jmp .loop
.done:
#else
.loop:
    lda ($00),y
    beq .done
#if MACHINE_NEWLINE != 10
    cmp #10
    bne .no_nl
    lda #MACHINE_NEWLINE
.no_nl:
#endif
#if MACHINE_HIGHBIT
    ora #$80
#endif
    sty $02
    jsr COUT
    ldy $02
    iny
    bne .loop
    inc $01
    jmp .loop
.done:
#endif
#endasm
}

void puts(char *s) {
    fputs(s);
    putchar(MACHINE_NEWLINE);
}

char *gets(char *buf, int maxlen) {
    int i = 0;
    int done = 0;
    while (!done) {
        int c = getchar();
        if (c == 13 || c == 10) {
            putchar(MACHINE_NEWLINE);
            buf[i] = 0;
            done = 1;
        } else if (c == 8 || c == 127) {
            if (i > 0) {
                i--;
                putchar(8);
                putchar(' ');
                putchar(8);
            }
        } else if (i < maxlen - 1) {
            buf[i] = (char)c;
            putchar(c);
            i++;
        }
    }
    return buf;
}

void putu(unsigned int n) {
    char buf[8];
    int i = 0;
    if (n == 0) {
        putchar('0');
        return;
    }
    while (n > 0) {
        buf[i] = (char)('0' + (n % 10));
        n = n / 10;
        i++;
    }
    while (i > 0) {
        i--;
        putchar(buf[i]);
    }
}

void putd(int n) {
    if (n < 0) {
        putchar('-');
        putu((unsigned int)(0 - n));
        return;
    }
    putu((unsigned int)n);
}

void puthex8(unsigned int v) {
    unsigned int hi = (v >> 4) & 15;
    unsigned int lo = v & 15;
    if (hi < 10) putchar('0' + hi);
    else putchar('A' + hi - 10);
    if (lo < 10) putchar('0' + lo);
    else putchar('A' + lo - 10);
}

void puthex16(unsigned int v) {
    puthex8((v >> 8) & 255);
    puthex8(v & 255);
}

void putul(unsigned long n) {
    char buf[12];
    int i = 0;
    if (n == 0UL) {
        putchar('0');
        return;
    }
    while (n > 0UL) {
        buf[i] = (char)('0' + (int)(n % 10UL));
        n = n / 10UL;
        i++;
    }
    while (i > 0) {
        i--;
        putchar(buf[i]);
    }
}

void putl(long n) {
    unsigned int hi = *(unsigned int *)((char *)(&n) + 2);
    if (hi >= 32768) {
        putchar('-');
        putul((unsigned long)(0L - n));
        return;
    }
    putul((unsigned long)n);
}

void puthex32(unsigned long v) {
    char *vp = (char *)(&v);
    puthex16((unsigned int)(*(unsigned int *)(vp + 2)));
    puthex16((unsigned int)v);
}

void printfs(char *fmt, ...) {
    char *ap = (char *)(&fmt);
    int i = 0;
    ap = ap + 2;
    while (fmt[i] != 0) {
        if (fmt[i] == '%') {
            i++;
            if (fmt[i] == '%') {
                putchar('%');
            } else if (fmt[i] == 'c') {
                putchar((int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 's') {
                fputs((char *)(*ap));
                ap = ap + 2;
            } else if (fmt[i] != 0) {
                putchar('%');
                putchar(fmt[i]);
            }
            if (fmt[i] != 0) i++;
        } else {
            putchar(fmt[i]);
            i++;
        }
    }
}

void printi(char *fmt, ...) {
    char *ap = (char *)(&fmt);
    int i = 0;
    ap = ap + 2;
    while (fmt[i] != 0) {
        if (fmt[i] == '%') {
            i++;
            if (fmt[i] == '%') {
                putchar('%');
            } else if (fmt[i] == 'c') {
                putchar((int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 's') {
                fputs((char *)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 'd' || fmt[i] == 'i') {
                putd((int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 'u') {
                putu((unsigned int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 'x' || fmt[i] == 'X') {
                puthex16((unsigned int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] != 0) {
                putchar('%');
                putchar(fmt[i]);
            }
            if (fmt[i] != 0) i++;
        } else {
            putchar(fmt[i]);
            i++;
        }
    }
}

void printl(char *fmt, ...) {
    char *ap = (char *)(&fmt);
    int i = 0;
    ap = ap + 2;
    while (fmt[i] != 0) {
        if (fmt[i] == '%') {
            i++;
            if (fmt[i] == 'l' && (fmt[i + 1] == 'd' || fmt[i + 1] == 'u' || fmt[i + 1] == 'x' || fmt[i + 1] == 'X')) {
                i++;
                if (fmt[i] == 'd') {
                    putl(*(long *)ap);
                } else if (fmt[i] == 'u') {
                    putul(*(unsigned long *)ap);
                } else {
                    puthex32(*(unsigned long *)ap);
                }
                ap = ap + 4;
            } else if (fmt[i] == '%') {
                putchar('%');
            } else if (fmt[i] == 'c') {
                putchar((int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 's') {
                fputs((char *)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 'd' || fmt[i] == 'i') {
                putd((int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 'u') {
                putu((unsigned int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 'x' || fmt[i] == 'X') {
                puthex16((unsigned int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] != 0) {
                putchar('%');
                putchar(fmt[i]);
            }
            if (fmt[i] != 0) i++;
        } else {
            putchar(fmt[i]);
            i++;
        }
    }
}

void printf(char *fmt, ...) {
    char *ap = (char *)(&fmt);
    int i = 0;
    ap = ap + 2;
    while (fmt[i] != 0) {
        if (fmt[i] == '%') {
            i++;
            if (fmt[i] == 'l' && (fmt[i + 1] == 'd' || fmt[i + 1] == 'u' || fmt[i + 1] == 'x' || fmt[i + 1] == 'X')) {
                i++;
                if (fmt[i] == 'd') {
                    putl(*(long *)ap);
                } else if (fmt[i] == 'u') {
                    putul(*(unsigned long *)ap);
                } else {
                    puthex32(*(unsigned long *)ap);
                }
                ap = ap + 4;
            } else if (fmt[i] == '%') {
                putchar('%');
            } else if (fmt[i] == 'c') {
                putchar((int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 's') {
                fputs((char *)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 'd' || fmt[i] == 'i') {
                putd((int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 'u') {
                putu((unsigned int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] == 'x' || fmt[i] == 'X') {
                puthex16((unsigned int)(*ap));
                ap = ap + 2;
            } else if (fmt[i] != 0) {
                putchar('%');
                putchar(fmt[i]);
            }
            if (fmt[i] != 0) i++;
        } else {
            putchar(fmt[i]);
            i++;
        }
    }
}

#endif
