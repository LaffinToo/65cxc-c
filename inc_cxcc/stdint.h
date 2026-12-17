#ifndef _CXCC_STDINT_H
#define _CXCC_STDINT_H

/* Note: int8_t, uint8_t, int16_t, uint16_t are built-in keywords in 65cxc-c */
typedef long           int32_t;
typedef unsigned long  uint32_t;
typedef int            intptr_t;
typedef unsigned int   uintptr_t;

#define INT8_MIN   (-128)
#define INT8_MAX   127
#define UINT8_MAX  255

#define INT16_MIN  (-32768)
#define INT16_MAX  32767
#define UINT16_MAX 65535U

#define INT32_MIN  (-2147483647L - 1L)
#define INT32_MAX  2147483647L
#define UINT32_MAX 4294967295UL

#define INTPTR_MIN  INT16_MIN
#define INTPTR_MAX  INT16_MAX
#define UINTPTR_MAX UINT16_MAX

#endif /* _CXCC_STDINT_H */
