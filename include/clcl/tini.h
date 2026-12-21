#ifndef CODEX_MOD_TINI_H
#define CODEX_MOD_TINI_H

#include <stddef.h>
#include <stdint.h>

/* =========================================================================
 * tINI -- Tree-INI Technical Specification v0.1 Implementation
 * READ-ONLY derivative for cxc-c machine profiles: editing and
 * serialization prototypes from the full header are intentionally
 * absent (and unimplemented in mod_tini.c). get_int/get_bool added
 * for profile loaders.
 * ========================================================================= */

typedef enum {
    TINI_NODE_SECTION = 1,
    TINI_NODE_KVPAIR  = 2
} TiniNodeType;

typedef struct TiniNode TiniNode;

struct TiniNode {
    char        *key;       /* Section name or Key name */
    TiniNodeType type;      /* SECTION or KVPAIR */
    union {
        char     *str;      /* Key value string (if KVPAIR) */
        TiniNode *child;    /* First child node/kvpair (if SECTION) */
    } val;
    TiniNode    *next;      /* Sibling pointer */
};

typedef struct {
    TiniNode *root;         /* Root section list */
} TiniDoc;

/* --- Document Lifecycle API --- */
TiniDoc*    tini_doc_create(void);
void        tini_doc_free(TiniDoc *doc);

/* --- Parsing API --- */
int         tini_parse_string(TiniDoc *doc, const char *source);
int         tini_parse_file(TiniDoc *doc, const char *filepath);

/* --- Section Navigation (read-only) --- */
TiniNode*   tini_find_section(const TiniDoc *doc, const char *path);

/* --- Key/Value Read Access --- */
const char* tini_get_value(const TiniDoc *doc, const char *section_path, const char *key);
int         tini_get_int(const TiniDoc *doc, const char *section_path, const char *key, int fallback);
int         tini_get_bool(const TiniDoc *doc, const char *section_path, const char *key, int fallback);

/* Removed in read-only build (present in full CODEX_MOD_TINI_H):
 * tini_doc_serialize, tini_doc_write_file, tini_get_or_create_section,
 * tini_remove_section, tini_set_value, tini_replace_value, tini_remove_key */

#endif /* CODEX_MOD_TINI_H */
