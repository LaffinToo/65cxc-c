#ifndef _CXCC_STRING_H
#define _CXCC_STRING_H

void *array_indexer(void *array, unsigned char idx, unsigned char size, char cmp);
int strlen(char *s);
char *memset(char *dst, int val, int len);
char *memcpy(char *dst, char *src, int len);
char *strcpy(char *dst, char *src);
int strcmp(char *a, char *b);

#include "libsrc/string.c"

#endif
