#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cxc_packet.h"

void cxc_packet_init(CxCPacketDef *pkt, const char *name) {
    memset(pkt, 0, sizeof(*pkt));
    if (name) {
        strncpy(pkt->name, name, sizeof(pkt->name) - 1);
    } else {
        strcpy(pkt->name, "State");
    }
    pkt->total_size  = 0;
    pkt->field_count = 0;
}

int cxc_packet_add_field(CxCPacketDef *pkt, const char *name, CxCFieldType type) {
    if (pkt->field_count >= CXC_MAX_PACKET_FIELDS || !name) return 0;
    uint8_t elem_sz = (type == FIELD_TYPE_U8_LOW || type == FIELD_TYPE_U8_HIGH) ? 1 : (type == FIELD_TYPE_U32 ? 4 : 2);

    /* Check if already exists; if so, keep existing */
    for (int i = 0; i < pkt->field_count; i++) {
        if (strcmp(pkt->fields[i].name, name) == 0) {
            return 1;
        }
    }

    CxCPacketField *f = &pkt->fields[pkt->field_count++];
    memset(f, 0, sizeof(*f));
    strncpy(f->name, name, sizeof(f->name) - 1);
    f->offset    = pkt->total_size;
    f->type      = type;
    f->elem_size = elem_sz;
    f->array_len = 0;
    pkt->total_size += elem_sz;
    return 1;
}

int cxc_packet_add_array(CxCPacketDef *pkt, const char *name, int start_offset, int array_len, CxCFieldType type) {
    if (pkt->field_count >= CXC_MAX_PACKET_FIELDS || !name) return 0;
    uint8_t elem_sz = (type == FIELD_TYPE_U8_LOW || type == FIELD_TYPE_U8_HIGH) ? 1 : (type == FIELD_TYPE_U32) ? 4 : 2;
    if (start_offset < 0) start_offset = (int)pkt->total_size;

    CxCPacketField *f = &pkt->fields[pkt->field_count++];
    memset(f, 0, sizeof(*f));
    strncpy(f->name, name, sizeof(f->name) - 1);
    f->offset    = (uint16_t)start_offset;
    f->type      = type;
    f->elem_size = elem_sz;
    f->array_len = array_len;

    uint16_t required_size = (uint16_t)(start_offset + (array_len * elem_sz));
    if (required_size > pkt->total_size) {
        pkt->total_size = required_size;
    }
    return 1;
}

int cxc_packet_add_table(CxCPacketDef *pkt, const char *name, int start_offset, int count, uint8_t elem_size, const int32_t *data) {
    if (pkt->field_count >= CXC_MAX_PACKET_FIELDS || !name) return 0;

    CxCPacketField *f = &pkt->fields[pkt->field_count++];
    memset(f, 0, sizeof(*f));
    strncpy(f->name, name, sizeof(f->name) - 1);
    f->offset    = (uint16_t)start_offset;
    f->type      = (elem_size == 1) ? FIELD_TYPE_U8_LOW : FIELD_TYPE_U16;
    f->array_len = count;
    f->is_table  = true;
    f->elem_size = elem_size;
    f->table_len = count;
    if (data && count > 0) {
        int n = (count > 256) ? 256 : count;
        memcpy(f->table_data, data, n * sizeof(int32_t));
    }

    uint16_t required_size = (uint16_t)(start_offset + (count * elem_size));
    if (required_size > pkt->total_size) {
        pkt->total_size = required_size;
    }
    return 1;
}

CxCPacketField *cxc_packet_find_field(CxCPacketDef *pkt, const char *name) {
    if (!pkt || !name) return NULL;
    for (int i = 0; i < pkt->field_count; i++) {
        if (strcmp(pkt->fields[i].name, name) == 0) {
            return &pkt->fields[i];
        }
    }
    return NULL;
}