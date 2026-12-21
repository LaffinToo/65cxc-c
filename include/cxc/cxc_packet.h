#ifndef CODEX_CXC_PACKET_H
#define CODEX_CXC_PACKET_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "cxc.h"

#define CXC_DEFAULT_PACKET_SIZE 0

typedef enum {
    FIELD_TYPE_U16,
    FIELD_TYPE_U8_LOW,
    FIELD_TYPE_U8_HIGH,
    FIELD_TYPE_I16,
    FIELD_TYPE_U32
} CxCFieldType;

typedef struct {
    char         name[32];
    uint16_t     offset;      /* Byte offset inside packet payload (0, 2, 4...) */
    CxCFieldType type;
    int          array_len;   /* 0 for scalar, >0 for array length */
    bool         is_table;    /* True if initialized table8/table16 */
    uint8_t      elem_size;   /* 1 for table8, 2 for table16 */
    int          table_len;   /* Number of table elements */
    int32_t      table_data[256]; /* Initial values */
    int32_t      init_value;  /* Scalar initializer (when has_init) */
    bool         has_init;    /* True if a scalar initializer was present */
} CxCPacketField;

typedef struct {
    char           name[32];
    uint16_t       total_size;
    int            field_count;
    CxCPacketField fields[CXC_MAX_PACKET_FIELDS];
} CxCPacketDef;

void            cxc_packet_init(CxCPacketDef *pkt, const char *name);
int             cxc_packet_add_field(CxCPacketDef *pkt, const char *name, CxCFieldType type);
int             cxc_packet_add_array(CxCPacketDef *pkt, const char *name, int start_offset, int array_len, CxCFieldType type);
int             cxc_packet_add_table(CxCPacketDef *pkt, const char *name, int start_offset, int count, uint8_t elem_size, const int32_t *data);
CxCPacketField *cxc_packet_find_field(CxCPacketDef *pkt, const char *name);

#endif /* CODEX_CXC_PACKET_H */