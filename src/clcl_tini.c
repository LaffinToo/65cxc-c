#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdbool.h>
#include "clcl/tini.h"

/* --- Memory Helpers --- */
static char* tini_strdup(const char *s) {
    if (!s) return NULL;
    size_t len = strlen(s);
    char *copy = (char *)malloc(len + 1);
    if (copy) {
        memcpy(copy, s, len + 1);
    }
    return copy;
}

static char* trim_str(char *str) {
    if (!str) return NULL;
    while (isspace((unsigned char)*str)) str++;
    if (*str == 0) return str;
    char *end = str + strlen(str) - 1;
    while (end > str && isspace((unsigned char)*end)) {
        *end = 0;
        end--;
    }
    return str;
}

/* Reentrant Path Segment Scanner: extracts next token delimited by '/' */
static int get_next_path_token(const char **cursor, char *out, size_t max_len) {
    if (!cursor || !*cursor || !**cursor) return 0;

    /* Skip leading slashes */
    while (**cursor == '/') (*cursor)++;
    if (!**cursor) return 0;

    size_t idx = 0;
    while (**cursor && **cursor != '/' && idx + 1 < max_len) {
        out[idx++] = **cursor;
        (*cursor)++;
    }
    out[idx] = 0;

    /* Skip trailing slash for next call */
    if (**cursor == '/') (*cursor)++;
    return (idx > 0);
}

/* Reentrant Line Scanner */
static int get_next_line(const char **cursor, char *out, size_t max_len) {
    if (!cursor || !*cursor || !**cursor) return 0;

    size_t idx = 0;
    while (**cursor && **cursor != '\r' && **cursor != '\n' && idx + 1 < max_len) {
        out[idx++] = **cursor;
        (*cursor)++;
    }
    out[idx] = 0;

    /* Skip \r and \n */
    while (**cursor == '\r' || **cursor == '\n') {
        (*cursor)++;
    }
    return 1;
}

static TiniNode* node_create(const char *key, TiniNodeType type) {
    TiniNode *n = (TiniNode *)calloc(1, sizeof(TiniNode));
    if (!n) return NULL;
    n->key = tini_strdup(key);
    n->type = type;
    return n;
}

static void node_free(TiniNode *n) {
    while (n) {
        TiniNode *next = n->next;
        if (n->key) free(n->key);
        if (n->type == TINI_NODE_KVPAIR) {
            if (n->val.str) free(n->val.str);
        } else if (n->type == TINI_NODE_SECTION) {
            if (n->val.child) node_free(n->val.child);
        }
        free(n);
        n = next;
    }
}

/* --- Document Lifecycle --- */
TiniDoc* tini_doc_create(void) {
    TiniDoc *doc = (TiniDoc *)calloc(1, sizeof(TiniDoc));
    return doc;
}

void tini_doc_free(TiniDoc *doc) {
    if (!doc) return;
    if (doc->root) {
        node_free(doc->root);
    }
    free(doc);
}

/* --- Section Navigation (read) --- */
static TiniNode* find_child_section(TiniNode *parent, const char *name) {
    TiniNode *curr = parent ? parent->val.child : NULL;
    while (curr) {
        if (curr->type == TINI_NODE_SECTION && curr->key && strcmp(curr->key, name) == 0) {
            return curr;
        }
        curr = curr->next;
    }
    return NULL;
}

static TiniNode* find_root_section(const TiniDoc *doc, const char *name) {
    if (!doc) return NULL;
    TiniNode *curr = doc->root;
    while (curr) {
        if (curr->type == TINI_NODE_SECTION && curr->key && strcmp(curr->key, name) == 0) {
            return curr;
        }
        curr = curr->next;
    }
    return NULL;
}

TiniNode* tini_find_section(const TiniDoc *doc, const char *path) {
    if (!doc || !path) return NULL;

    const char *p = path;
    char token[256];
    TiniNode *curr = NULL;

    if (get_next_path_token(&p, token, sizeof(token))) {
        curr = find_root_section(doc, token);
        while (curr && get_next_path_token(&p, token, sizeof(token))) {
            curr = find_child_section(curr, token);
        }
    }

    return curr;
}

/* --- Parse-time construction (internal only; no editing API) --- */
static TiniNode* add_child_section(TiniNode *parent, const char *name) {
    TiniNode *new_sec = node_create(name, TINI_NODE_SECTION);
    if (!new_sec) return NULL;

    if (!parent->val.child) {
        parent->val.child = new_sec;
    } else {
        TiniNode *curr = parent->val.child;
        while (curr->next) curr = curr->next;
        curr->next = new_sec;
    }
    return new_sec;
}

static TiniNode* add_root_section(TiniDoc *doc, const char *name) {
    TiniNode *new_sec = node_create(name, TINI_NODE_SECTION);
    if (!new_sec) return NULL;

    if (!doc->root) {
        doc->root = new_sec;
    } else {
        TiniNode *curr = doc->root;
        while (curr->next) curr = curr->next;
        curr->next = new_sec;
    }
    return new_sec;
}

static TiniNode* find_or_create_section(TiniDoc *doc, const char *path) {
    if (!doc || !path) return NULL;

    const char *p = path;
    char token[256];
    TiniNode *curr = NULL;

    if (get_next_path_token(&p, token, sizeof(token))) {
        curr = find_root_section(doc, token);
        if (!curr) {
            curr = add_root_section(doc, token);
        }
        while (curr && get_next_path_token(&p, token, sizeof(token))) {
            TiniNode *child = find_child_section(curr, token);
            if (!child) {
                child = add_child_section(curr, token);
            }
            curr = child;
        }
    }

    return curr;
}

/* Parser-only KV insert (last duplicate key wins). Not exported. */
static int upsert_kv(TiniNode *sec, const char *key, const char *value) {
    if (!sec || !key) return 0;

    TiniNode *curr = sec->val.child;
    while (curr) {
        if (curr->type == TINI_NODE_KVPAIR && curr->key && strcmp(curr->key, key) == 0) {
            if (curr->val.str) free(curr->val.str);
            curr->val.str = tini_strdup(value);
            return 1;
        }
        curr = curr->next;
    }

    TiniNode *new_kv = node_create(key, TINI_NODE_KVPAIR);
    if (!new_kv) return 0;
    new_kv->val.str = tini_strdup(value);

    if (!sec->val.child) {
        sec->val.child = new_kv;
    } else {
        TiniNode *tail = sec->val.child;
        while (tail->next) tail = tail->next;
        tail->next = new_kv;
    }
    return 1;
}

/* --- Key/Value Read Access --- */
static TiniNode* find_kv_in_section(TiniNode *sec, const char *key) {
    if (!sec) return NULL;
    TiniNode *curr = sec->val.child;
    while (curr) {
        if (curr->type == TINI_NODE_KVPAIR && curr->key && strcmp(curr->key, key) == 0) {
            return curr;
        }
        curr = curr->next;
    }
    return NULL;
}

const char* tini_get_value(const TiniDoc *doc, const char *section_path, const char *key) {
    TiniNode *sec = tini_find_section(doc, section_path);
    if (!sec) return NULL;
    TiniNode *kv = find_kv_in_section(sec, key);
    return kv ? kv->val.str : NULL;
}

/* Accepts $XXXX hex, 0xXXXX hex, or decimal (optional leading '-'). */
int tini_get_int(const TiniDoc *doc, const char *section_path, const char *key, int fallback) {
    const char *v = tini_get_value(doc, section_path, key);
    if (!v) return fallback;
    while (isspace((unsigned char)*v)) v++;
    if (*v == 0) return fallback;

    int neg = 0;
    if (*v == '-') { neg = 1; v++; }
    else if (*v == '+') { v++; }

    long n;
    if (*v == '$')      n = strtol(v + 1, NULL, 16);
    else                n = strtol(v, NULL, 0);
    return neg ? (int)-n : (int)n;
}

static int eq_ci(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

int tini_get_bool(const TiniDoc *doc, const char *section_path, const char *key, int fallback) {
    const char *v = tini_get_value(doc, section_path, key);
    if (!v) return fallback;
    while (isspace((unsigned char)*v)) v++;
    if (eq_ci(v, "1") || eq_ci(v, "true") || eq_ci(v, "yes") || eq_ci(v, "on")) return 1;
    if (eq_ci(v, "0") || eq_ci(v, "false") || eq_ci(v, "no") || eq_ci(v, "off")) return 0;
    return fallback;
}

/* --- Parser Implementation --- */
int tini_parse_string(TiniDoc *doc, const char *source) {
    if (!doc || !source) return 0;

    const char *cursor = source;
    char line[1024];
    char current_sec_path[512] = {0};
    /* Raw block capture: sections ending in /header or /footer capture
     * lines verbatim (asm text) into a "$text" KV pair on the section.
     * Used for [output/<format>/header|footer] profile blocks. */
    char raw_sec[512] = {0};
    char *raw_buf = NULL;
    size_t raw_len = 0, raw_cap = 0;
    bool raw_mode = false;

    while (get_next_line(&cursor, line, sizeof(line))) {
        char *trimmed = trim_str(line);

        if (raw_mode && *trimmed != '[') {
            size_t ll = strlen(line);
            while (ll > 0 && (line[ll - 1] == '\n' || line[ll - 1] == '\r')) ll--;
            if (raw_len + ll + 2 > raw_cap) {
                size_t nc = (raw_len + ll + 2) * 2 + 256;
                char *nb = (char *)realloc(raw_buf, nc);
                if (nb) { raw_buf = nb; raw_cap = nc; }
            }
            if (raw_buf) {
                memcpy(raw_buf + raw_len, line, ll);
                raw_len += ll;
                raw_buf[raw_len++] = '\n';
                raw_buf[raw_len] = '\0';
            }
            continue;
        }
        if (raw_mode) {  /* section header ends the raw block: flush it */
            if (raw_buf && raw_sec[0]) {
                TiniNode *sec = find_or_create_section(doc, raw_sec);
                if (sec) upsert_kv(sec, "$text", raw_buf);
            }
            free(raw_buf); raw_buf = NULL; raw_len = raw_cap = 0;
            raw_mode = false; raw_sec[0] = '\0';
        }

        /* Skip blank lines and comments */
        if (*trimmed == 0 || *trimmed == '#' || *trimmed == ';') {
            continue;
        }

        /* Section Header: [path/to/section] */
        if (*trimmed == '[') {
            char *end = strchr(trimmed, ']');
            if (end) {
                *end = 0;
                char *sec_name = trim_str(trimmed + 1);
                while (*sec_name == '/') sec_name++;
                strncpy(current_sec_path, sec_name, sizeof(current_sec_path) - 1);
                current_sec_path[sizeof(current_sec_path) - 1] = 0;
                find_or_create_section(doc, current_sec_path);
                {
                    size_t sl = strlen(current_sec_path);
                    if (sl >= 7 && strcmp(current_sec_path + sl - 7, "/header") == 0) raw_mode = true;
                    else if (sl >= 7 && strcmp(current_sec_path + sl - 7, "/footer") == 0) raw_mode = true;
                    if (raw_mode) {
                        strncpy(raw_sec, current_sec_path, sizeof(raw_sec) - 1);
                        raw_sec[sizeof(raw_sec) - 1] = '\0';
                    }
                }
            }
        }
        /* Read-only build: "-Key" (delete) and "~Key=Value" (replace-only)
           patch operators are removed; such lines are ignored. */
        else if (*trimmed == '-' || *trimmed == '~') {
            continue;
        }
        /* Standard Key/Value: Key=Value */
        else {
            char *eq = strchr(trimmed, '=');
            if (eq && current_sec_path[0]) {
                *eq = 0;
                char *key_name = trim_str(trimmed);
                char *val_str  = trim_str(eq + 1);
                /* Strip inline comment (unquoted ';' or '#') from the value:
                 * profiles write e.g. "cpu=65c02   ; historical default". */
                {
                    bool in_q = false, in_sq = false;
                    for (char *p = val_str; *p; p++) {
                        if (*p == '"' && !in_sq && (p == val_str || p[-1] != '\\')) in_q = !in_q;
                        else if (*p == '\'' && !in_q && (p == val_str || p[-1] != '\\')) in_sq = !in_sq;
                        else if (!in_q && !in_sq && (*p == ';' || *p == '#')) { *p = '\0'; break; }
                    }
                    val_str = trim_str(val_str);
                }
                TiniNode *sec = find_or_create_section(doc, current_sec_path);
                if (sec) upsert_kv(sec, key_name, val_str);
            }
        }
    }

    if (raw_mode && raw_buf && raw_sec[0]) {  /* EOF inside a raw block */
        TiniNode *sec = find_or_create_section(doc, raw_sec);
        if (sec) upsert_kv(sec, "$text", raw_buf);
    }
    free(raw_buf);

    return 1;
}

int tini_parse_file(TiniDoc *doc, const char *filepath) {
    FILE *f = fopen(filepath, "rb");
    if (!f) return 0;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (sz < 0) { fclose(f); return 0; }
    char *content = (char *)malloc(sz + 1);
    if (!content) { fclose(f); return 0; }

    size_t read_bytes = fread(content, 1, sz, f);
    content[read_bytes] = 0;
    fclose(f);

    int res = tini_parse_string(doc, content);
    free(content);
    return res;
}
