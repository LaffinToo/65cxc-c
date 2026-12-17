#ifndef _CXCC_STDLIB_H
#define _CXCC_STDLIB_H

int abs(int x);
int atoi(char *s);
char *utoa(unsigned int n, char *buf);
char *itoa(int n, char *buf);
void srand(unsigned int seed);
unsigned int rand(void);
void *malloc(unsigned int size);
void free(void *ptr);

#include "libsrc/stdlib.c"

#endif
