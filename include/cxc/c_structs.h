#ifndef CODEX_C_STRUCTS_H
#define CODEX_C_STRUCTS_H

#include <stdint.h>
#include <stdbool.h>

#define C_MAX_STRUCTS 16
#define C_MAX_STRUCT_MEMBERS 16

typedef enum {
    C_TYPE_VOID_M,
    C_TYPE_CHAR_M,
    C_TYPE_INT_M,
    C_TYPE_PTR_M,
    C_TYPE_ARRAY_M,
    C_TYPE_STRUCT_M
} CStructMemberType;

typedef struct {
    char name[32];
    uint8_t type;
    uint16_t offset;
    uint8_t elem_size;
} CStructMember;

typedef struct {
    char tag[32];
    uint16_t total_size;
    int member_count;
    CStructMember members[C_MAX_STRUCT_MEMBERS];
} CStructDef;

static inline CStructMember *find_struct_member(CStructDef *sd, const char *name) {
    if (!sd || !name) return 0;
    for (int i = 0; i < sd->member_count; i++) {
        if (strcmp(sd->members[i].name, name) == 0) {
            return &sd->members[i];
        }
    }
    return 0;
}

#endif /* CODEX_C_STRUCTS_H */
