#ifndef _CXCC_STDIO_H
#define _CXCC_STDIO_H

void putchar(int c);
int getchar(void);
void fputs(char *s);
void puts(char *s);
char *gets(char *buf, int maxlen);

void putu(unsigned int n);
void putd(int n);
void puthex8(unsigned int v);
void puthex16(unsigned int v);
void putul(unsigned long n);
void putl(long n);
void puthex32(unsigned long v);

void printfs(char *fmt, ...);
void printi(char *fmt, ...);
void printl(char *fmt, ...);
void printf(char *fmt, ...);

#ifdef __CXC_C__
#fnlower printf
printl:long,printi:int,printfs:str,fputs
#endfnlower
#endif

#include "libsrc/stdio.c"

#endif
