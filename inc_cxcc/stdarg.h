#ifndef _CXCC_STDARG_H
#define _CXCC_STDARG_H

typedef char *va_list;

#define va_start(ap, last) (ap = (char *)(&last) + sizeof(last))
#define va_end(ap)         ((void)0)

#endif /* _CXCC_STDARG_H */
