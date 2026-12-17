#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "c_preprocessor.h"

#define C_MAX_MACROS 256
#define C_MAX_IF_DEPTH 32

typedef struct {
    char name[64];
    char value[256];
    bool is_func;
    int  param_count;
    char params[8][32];
} CMacro;

typedef struct {
    CMacro macros[C_MAX_MACROS];
    int    macro_count;
    bool   if_active[C_MAX_IF_DEPTH];
    bool   if_taken[C_MAX_IF_DEPTH];
    int    if_depth;
    bool   in_block_comment;
} CPrepState;

static int find_macro(const CPrepState *st, const char *name) {
    for (int i = 0; i < st->macro_count; i++) {
        if (strcmp(st->macros[i].name, name) == 0) return i;
    }
    return -1;
}

static void set_macro(CPrepState *st, const char *name, const char *value) {
    int idx = find_macro(st, name);
    if (idx < 0) {
        if (st->macro_count >= C_MAX_MACROS) return;
        idx = st->macro_count++;
        strncpy(st->macros[idx].name, name, 63);
        st->macros[idx].name[63] = '\0';
    }
    st->macros[idx].is_func = false;
    st->macros[idx].param_count = 0;
    strncpy(st->macros[idx].value, value ? value : "", 255);
    st->macros[idx].value[255] = '\0';
}

static void set_func_macro(CPrepState *st, const char *name, char params[8][32], int param_count, const char *value) {
    int idx = find_macro(st, name);
    if (idx < 0) {
        if (st->macro_count >= C_MAX_MACROS) return;
        idx = st->macro_count++;
        strncpy(st->macros[idx].name, name, 63);
        st->macros[idx].name[63] = '\0';
    }
    st->macros[idx].is_func = true;
    st->macros[idx].param_count = param_count;
    for (int i = 0; i < param_count; i++) {
        strncpy(st->macros[idx].params[i], params[i], 31);
        st->macros[idx].params[i][31] = '\0';
    }
    strncpy(st->macros[idx].value, value ? value : "", 255);
    st->macros[idx].value[255] = '\0';
}

static void undef_macro(CPrepState *st, const char *name) {
    int idx = find_macro(st, name);
    if (idx >= 0) {
        st->macros[idx] = st->macros[st->macro_count - 1];
        st->macro_count--;
    }
}

static bool is_if_emitting(const CPrepState *st) {
    for (int i = 0; i < st->if_depth; i++) {
        if (!st->if_active[i]) return false;
    }
    return true;
}

static long eval_if_atom(const CPrepState *st, const char **pp) {
    const char *p = *pp;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '!') {
        p++;
        long v = eval_if_atom(st, &p);
        *pp = p;
        return !v;
    }
    if (*p == '(') {
        p++;
        long v = eval_if_atom(st, &p);
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == ')') p++;
        *pp = p;
        return v;
    }
    if (strncmp(p, "defined", 7) == 0 && !isalnum((unsigned char)p[7]) && p[7] != '_') {
        p += 7;
        while (*p && isspace((unsigned char)*p)) p++;
        bool paren = (*p == '(');
        if (paren) { p++; while (*p && isspace((unsigned char)*p)) p++; }
        char id[64]; int k = 0;
        while ((isalnum((unsigned char)*p) || *p == '_') && k < 63) id[k++] = *p++;
        id[k] = '\0';
        if (paren) { while (*p && isspace((unsigned char)*p)) p++; if (*p == ')') p++; }
        *pp = p;
        return find_macro(st, id) >= 0 ? 1 : 0;
    }
    if (isdigit((unsigned char)*p)) {
        char *end = NULL;
        long v = strtol(p, &end, 0);
        *pp = end;
        return v;
    }
    if (isalpha((unsigned char)*p) || *p == '_') {
        char id[64]; int k = 0;
        while ((isalnum((unsigned char)*p) || *p == '_') && k < 63) id[k++] = *p++;
        id[k] = '\0';
        *pp = p;
        int idx = find_macro(st, id);
        if (idx < 0 || st->macros[idx].value[0] == '\0') return 0;
        const char *vp = st->macros[idx].value;
        return eval_if_atom(st, &vp);
    }
    *pp = p;
    return 0;
}

static long eval_if_expr(const CPrepState *st, const char *expr) {
    const char *p = expr;
    long lhs = eval_if_atom(st, &p);
    for (;;) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (strncmp(p, "==", 2) == 0) { p += 2; lhs = (lhs == eval_if_atom(st, &p)); }
        else if (strncmp(p, "!=", 2) == 0) { p += 2; lhs = (lhs != eval_if_atom(st, &p)); }
        else if (strncmp(p, "&&", 2) == 0) { p += 2; long r = eval_if_atom(st, &p); lhs = (lhs && r); }
        else if (strncmp(p, "||", 2) == 0) { p += 2; long r = eval_if_atom(st, &p); lhs = (lhs || r); }
        else if (strncmp(p, ">=", 2) == 0) { p += 2; lhs = (lhs >= eval_if_atom(st, &p)); }
        else if (strncmp(p, "<=", 2) == 0) { p += 2; lhs = (lhs <= eval_if_atom(st, &p)); }
        else if (*p == '>') { p++; lhs = (lhs > eval_if_atom(st, &p)); }
        else if (*p == '<') { p++; lhs = (lhs < eval_if_atom(st, &p)); }
        else break;
    }
    return lhs;
}

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} StrBuf;

static void buf_init(StrBuf *b) {
    b->cap = 4096;
    b->len = 0;
    b->data = (char *)malloc(b->cap);
    if (b->data) b->data[0] = '\0';
}

static void buf_append_len(StrBuf *b, const char *str, size_t len) {
    if (!str || len == 0) return;
    if (b->len + len + 1 > b->cap) {
        size_t new_cap = b->cap * 2;
        if (new_cap < b->len + len + 1024) new_cap = b->len + len + 1024;
        char *new_data = (char *)realloc(b->data, new_cap);
        if (!new_data) return;
        b->data = new_data;
        b->cap = new_cap;
    }
    memcpy(b->data + b->len, str, len);
    b->len += len;
    b->data[b->len] = '\0';
}

static void buf_append(StrBuf *b, const char *str) {
    if (!str) return;
    buf_append_len(b, str, strlen(str));
}

static void buf_free(StrBuf *b) {
    if (b->data) free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static char *read_file_text(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);
    return buf;
}

static bool file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f) {
        fclose(f);
        return true;
    }
    return false;
}

static void get_directory(const char *path, char *out_dir, size_t dir_size) {
    if (!path || !out_dir || dir_size == 0) return;
    out_dir[0] = '\0';
    const char *last_slash = strrchr(path, '/');
    const char *last_bslash = strrchr(path, '\\');
    const char *sep = (last_slash > last_bslash) ? last_slash : last_bslash;
    if (sep) {
        size_t len = (size_t)(sep - path);
        if (len >= dir_size) len = dir_size - 1;
        memcpy(out_dir, path, len);
        out_dir[len] = '\0';
    } else {
        out_dir[0] = '.';
        out_dir[1] = '\0';
    }
}

static bool check_path_exists(const char *dir, const char *filename, char *out_path, size_t max_out) {
    char candidate[512];
    if (dir && dir[0]) {
        snprintf(candidate, sizeof(candidate), "%s/%s", dir, filename);
    } else {
        snprintf(candidate, sizeof(candidate), "%s", filename);
    }
    if (file_exists(candidate)) {
        if (out_path && max_out > 0) {
            strncpy(out_path, candidate, max_out - 1);
            out_path[max_out - 1] = '\0';
        }
        return true;
    }
    return false;
}

static bool check_local(const char *filename, const char *cur_filepath, char *out_path, size_t max_out) {
    if (cur_filepath) {
        char cur_dir[256];
        get_directory(cur_filepath, cur_dir, sizeof(cur_dir));
        if (check_path_exists(cur_dir, filename, out_path, max_out)) return true;
    }
    if (check_path_exists(".", filename, out_path, max_out)) return true;
    if (check_path_exists(NULL, filename, out_path, max_out)) return true;
    return false;
}

static bool check_inc_paths(const char *filename, const char **include_paths, int inc_count, char *out_path, size_t max_out) {
    if (include_paths) {
        for (int i = 0; i < inc_count; i++) {
            if (include_paths[i] && check_path_exists(include_paths[i], filename, out_path, max_out)) return true;
        }
    }
    if (check_path_exists("inc_cxcc", filename, out_path, max_out)) return true;
    if (check_path_exists("include", filename, out_path, max_out)) return true;
    return false;
}

static bool check_lib_paths(const char *filename, const char **lib_paths, int lib_count, char *out_path, size_t max_out) {
    if (lib_paths) {
        for (int i = 0; i < lib_count; i++) {
            if (lib_paths[i] && check_path_exists(lib_paths[i], filename, out_path, max_out)) return true;
        }
    }
    if (check_path_exists("lib", filename, out_path, max_out)) return true;
    return false;
}

static bool resolve_include_path(const char *filename, bool is_system,
                                 const char *cur_filepath,
                                 const char **include_paths, int inc_count,
                                 const char **lib_paths, int lib_count,
                                 char *out_path, size_t max_out) {
    /* Fallback system:
     * Quoted ("file.h"):   1. local  -> 2. -I (and include/) -> 3. -L (and lib/) -> fail
     * System (<file.h>):   1. -I (and include/) -> 2. local  -> 3. -L (and lib/) -> fail
     */
    if (is_system) {
        if (check_inc_paths(filename, include_paths, inc_count, out_path, max_out)) return true;
        if (check_local(filename, cur_filepath, out_path, max_out)) return true;
        if (check_lib_paths(filename, lib_paths, lib_count, out_path, max_out)) return true;
    } else {
        if (check_local(filename, cur_filepath, out_path, max_out)) return true;
        if (check_inc_paths(filename, include_paths, inc_count, out_path, max_out)) return true;
        if (check_lib_paths(filename, lib_paths, lib_count, out_path, max_out)) return true;
    }
    return false;
}

static void append_c_escaped(StrBuf *out, const char *s, size_t len) {
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        if (c == '\\') buf_append(out, "\\\\");
        else if (c == '"') buf_append(out, "\\\"");
        else if (c == '\n') buf_append(out, "\\n");
        else if (c == '\r') { /* skip CR */ }
        else if (c == '\t') buf_append(out, "\\t");
        else buf_append_len(out, &c, 1);
    }
}

static void expand_macros_line(CPrepState *st, const char *line, size_t len, StrBuf *out, bool asm_mode, int exp_depth) {
    size_t i = 0;
    while (i < len) {
        if (!asm_mode && st->in_block_comment) {
            if (i + 1 < len && line[i] == '*' && line[i + 1] == '/') {
                buf_append_len(out, "*/", 2);
                st->in_block_comment = false;
                i += 2;
            } else {
                buf_append_len(out, &line[i], 1);
                i++;
            }
            continue;
        }
        if (asm_mode && line[i] == ';') {
            buf_append_len(out, line + i, len - i);
            break;
        }
        if (!asm_mode && i + 1 < len && line[i] == '/' && line[i + 1] == '/') {
            buf_append_len(out, line + i, len - i);
            break;
        }
        if (!asm_mode && i + 1 < len && line[i] == '/' && line[i + 1] == '*') {
            buf_append_len(out, "/*", 2);
            st->in_block_comment = true;
            i += 2;
            continue;
        }
        if (line[i] == '"' || line[i] == '\'') {
            char q = line[i];
            size_t start = i++;
            while (i < len) {
                if (line[i] == '\\' && i + 1 < len) { i += 2; continue; }
                if (line[i] == q) { i++; break; }
                i++;
            }
            buf_append_len(out, line + start, i - start);
            continue;
        }
        if (isalpha((unsigned char)line[i]) || line[i] == '_') {
            size_t start = i;
            while (i < len && (isalnum((unsigned char)line[i]) || line[i] == '_')) i++;
            size_t id_len = i - start;
            if (id_len < 64 && exp_depth < 8) {
                char id[64];
                memcpy(id, line + start, id_len);
                id[id_len] = '\0';
                int m = find_macro(st, id);
                if (m >= 0 && st->macros[m].is_func) {
                    size_t j = i;
                    while (j < len && isspace((unsigned char)line[j])) j++;
                    if (j < len && line[j] == '(') {
                        j++;
                        char args[8][256];
                        int argc_m = 0;
                        int pd = 0;
                        size_t astart = j;
                        while (j < len && !(pd == 0 && line[j] == ')')) {
                            if (line[j] == '"' || line[j] == '\'') {
                                char q = line[j++];
                                while (j < len) {
                                    if (line[j] == '\\' && j + 1 < len) { j += 2; continue; }
                                    if (line[j] == q) { j++; break; }
                                    j++;
                                }
                                continue;
                            }
                            if (line[j] == '(') pd++;
                            else if (line[j] == ')') pd--;
                            else if (pd == 0 && line[j] == ',' && argc_m < 8) {
                                size_t alen = j - astart;
                                while (alen > 0 && isspace((unsigned char)line[astart])) { astart++; alen--; }
                                while (alen > 0 && isspace((unsigned char)line[astart + alen - 1])) alen--;
                                if (alen > 255) alen = 255;
                                memcpy(args[argc_m], line + astart, alen);
                                args[argc_m][alen] = '\0';
                                argc_m++;
                                astart = j + 1;
                            }
                            j++;
                        }
                        if (j < len && line[j] == ')') {
                            if (argc_m < 8 && (j > astart || argc_m > 0 || st->macros[m].param_count > 0)) {
                                size_t alen = j - astart;
                                while (alen > 0 && isspace((unsigned char)line[astart])) { astart++; alen--; }
                                while (alen > 0 && isspace((unsigned char)line[astart + alen - 1])) alen--;
                                if (alen > 255) alen = 255;
                                memcpy(args[argc_m], line + astart, alen);
                                args[argc_m][alen] = '\0';
                                argc_m++;
                            }
                            j++;
                            StrBuf sub = {0};
                            const char *body = st->macros[m].value;
                            size_t blen = strlen(body);
                            size_t bi = 0;
                            while (bi < blen) {
                                if (body[bi] == '"' || body[bi] == '\'') {
                                    char q = body[bi];
                                    size_t qs = bi++;
                                    while (bi < blen) {
                                        if (body[bi] == '\\' && bi + 1 < blen) { bi += 2; continue; }
                                        if (body[bi] == q) { bi++; break; }
                                        bi++;
                                    }
                                    buf_append_len(&sub, body + qs, bi - qs);
                                    continue;
                                }
                                if (isalpha((unsigned char)body[bi]) || body[bi] == '_') {
                                    size_t ps = bi;
                                    while (bi < blen && (isalnum((unsigned char)body[bi]) || body[bi] == '_')) bi++;
                                    size_t plen = bi - ps;
                                    int matched_p = -1;
                                    for (int pi = 0; pi < st->macros[m].param_count && pi < argc_m; pi++) {
                                        if (strlen(st->macros[m].params[pi]) == plen &&
                                            memcmp(body + ps, st->macros[m].params[pi], plen) == 0) {
                                            matched_p = pi;
                                            break;
                                        }
                                    }
                                    if (matched_p >= 0) buf_append(&sub, args[matched_p]);
                                    else buf_append_len(&sub, body + ps, plen);
                                } else {
                                    buf_append_len(&sub, &body[bi], 1);
                                    bi++;
                                }
                            }
                            i = j;
                            if (sub.data) {
                                expand_macros_line(st, sub.data, sub.len, out, asm_mode, exp_depth + 1);
                                free(sub.data);
                            }
                            continue;
                        }
                    }
                } else if (m >= 0 && strcmp(st->macros[m].value, id) != 0) {
                    expand_macros_line(st, st->macros[m].value, strlen(st->macros[m].value), out, asm_mode, exp_depth + 1);
                    continue;
                }
            }
            buf_append_len(out, line + start, id_len);
            continue;
        }
        buf_append_len(out, &line[i], 1);
        i++;
    }
}

static bool preprocess_recursive(const char *source, const char *filepath,
                                 const char **include_paths, int inc_count,
                                 const char **lib_paths, int lib_count,
                                 char include_stack[C_MAX_INCLUDE_DEPTH][256],
                                 int depth,
                                 char included_files[128][256], int *included_file_count,
                                 CPrepState *st,
                                 StrBuf *out_buf,
                                 char *out_error, size_t err_size) {
    if (depth >= C_MAX_INCLUDE_DEPTH) {
        if (out_error && err_size > 0) {
            snprintf(out_error, err_size, "Exceeded maximum nested include depth of %d", C_MAX_INCLUDE_DEPTH);
        }
        return false;
    }

    /* Record filepath on include stack */
    strncpy(include_stack[depth], filepath ? filepath : "<stdin>", 255);
    include_stack[depth][255] = '\0';

    const char *p = source;
    int line_num = 1;
    bool in_asm = false;
    bool in_fnlower = false;
    char fnlower_name[64];
    fnlower_name[0] = '\0';
    StrBuf asm_buf;
    buf_init(&asm_buf);

    while (*p) {
        const char *line_start = p;
        while (*p && *p != '\n') p++;
        size_t line_len = (size_t)(p - line_start);
        if (*p == '\n') p++; /* consume newline */

        /* Check if line starts with preprocessor directive '#' */
        const char *s = line_start;
        while (s < line_start + line_len && isspace((unsigned char)*s)) s++;

        if (!st->in_block_comment && s < line_start + line_len && *s == '#') {
            s++; /* skip '#' */
            while (s < line_start + line_len && isspace((unsigned char)*s)) s++;
            const char *line_end = line_start + line_len;

            /* Conditional directives: #ifdef, #ifndef, #if, #elif, #else, #endif */
            if (strncmp(s, "ifdef", 5) == 0 && (s + 5 == line_end || isspace((unsigned char)s[5]))) {
                s += 5;
                while (s < line_end && isspace((unsigned char)*s)) s++;
                char id[64]; int k = 0;
                while (s < line_end && (isalnum((unsigned char)*s) || *s == '_') && k < 63) id[k++] = *s++;
                id[k] = '\0';
                if (st->if_depth < C_MAX_IF_DEPTH) {
                    bool cond = (find_macro(st, id) >= 0);
                    st->if_active[st->if_depth] = cond;
                    st->if_taken[st->if_depth] = cond;
                    st->if_depth++;
                }
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }
            if (strncmp(s, "ifndef", 6) == 0 && (s + 6 == line_end || isspace((unsigned char)s[6]))) {
                s += 6;
                while (s < line_end && isspace((unsigned char)*s)) s++;
                char id[64]; int k = 0;
                while (s < line_end && (isalnum((unsigned char)*s) || *s == '_') && k < 63) id[k++] = *s++;
                id[k] = '\0';
                if (st->if_depth < C_MAX_IF_DEPTH) {
                    bool cond = (find_macro(st, id) < 0);
                    st->if_active[st->if_depth] = cond;
                    st->if_taken[st->if_depth] = cond;
                    st->if_depth++;
                }
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }
            if (strncmp(s, "if", 2) == 0 && (s + 2 == line_end || isspace((unsigned char)s[2]) || s[2] == '(' || s[2] == '!')) {
                s += 2;
                char expr[256];
                size_t elen = (size_t)(line_end - s);
                if (elen >= sizeof(expr)) elen = sizeof(expr) - 1;
                memcpy(expr, s, elen);
                expr[elen] = '\0';
                if (st->if_depth < C_MAX_IF_DEPTH) {
                    bool cond = (eval_if_expr(st, expr) != 0);
                    st->if_active[st->if_depth] = cond;
                    st->if_taken[st->if_depth] = cond;
                    st->if_depth++;
                }
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }
            if (strncmp(s, "elif", 4) == 0 && (s + 4 == line_end || isspace((unsigned char)s[4]) || s[4] == '(' || s[4] == '!')) {
                s += 4;
                char expr[256];
                size_t elen = (size_t)(line_end - s);
                if (elen >= sizeof(expr)) elen = sizeof(expr) - 1;
                memcpy(expr, s, elen);
                expr[elen] = '\0';
                if (st->if_depth > 0) {
                    int idx = st->if_depth - 1;
                    if (st->if_taken[idx]) {
                        st->if_active[idx] = false;
                    } else {
                        bool cond = (eval_if_expr(st, expr) != 0);
                        st->if_active[idx] = cond;
                        if (cond) st->if_taken[idx] = true;
                    }
                }
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }
            if (strncmp(s, "else", 4) == 0 && (s + 4 == line_end || isspace((unsigned char)s[4]))) {
                if (st->if_depth > 0) {
                    int idx = st->if_depth - 1;
                    st->if_active[idx] = !st->if_taken[idx];
                    st->if_taken[idx] = true;
                }
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }
            if (strncmp(s, "endif", 5) == 0 && (s + 5 == line_end || isspace((unsigned char)s[5]))) {
                if (st->if_depth > 0) st->if_depth--;
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }

            if (!is_if_emitting(st)) {
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }

            /* #asm / #endasm */
            if (strncmp(s, "asm", 3) == 0 && (s + 3 == line_end || isspace((unsigned char)s[3]))) {
                in_asm = true;
                asm_buf.len = 0;
                if (asm_buf.data) asm_buf.data[0] = '\0';
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }
            if (strncmp(s, "endasm", 6) == 0 && (s + 6 == line_end || isspace((unsigned char)s[6]))) {
                in_asm = false;
                buf_append(out_buf, "__asm__(\"");
                append_c_escaped(out_buf, asm_buf.data ? asm_buf.data : "", asm_buf.len);
                buf_append(out_buf, "\");\n");
                line_num++;
                continue;
            }

            /* #fnlower <name> ... #endfnlower */
            if (strncmp(s, "fnlower", 7) == 0 && (s + 7 == line_end || isspace((unsigned char)s[7]))) {
                s += 7;
                while (s < line_end && isspace((unsigned char)*s)) s++;
                int k = 0;
                while (s < line_end && (isalnum((unsigned char)*s) || *s == '_') && k < 63) fnlower_name[k++] = *s++;
                fnlower_name[k] = '\0';
                in_fnlower = true;
                asm_buf.len = 0;
                if (asm_buf.data) asm_buf.data[0] = '\0';
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }
            if (strncmp(s, "endfnlower", 10) == 0 && (s + 10 == line_end || isspace((unsigned char)s[10]))) {
                in_fnlower = false;
                buf_append(out_buf, "__fnlower__(\"");
                append_c_escaped(out_buf, fnlower_name, strlen(fnlower_name));
                buf_append(out_buf, "\",\"");
                append_c_escaped(out_buf, asm_buf.data ? asm_buf.data : "", asm_buf.len);
                buf_append(out_buf, "\");\n");
                line_num++;
                continue;
            }

            /* #define NAME [VALUE] */
            if (strncmp(s, "define", 6) == 0 && isspace((unsigned char)s[6])) {
                s += 6;
                while (s < line_end && isspace((unsigned char)*s)) s++;
                char id[64]; int k = 0;
                while (s < line_end && (isalnum((unsigned char)*s) || *s == '_') && k < 63) id[k++] = *s++;
                id[k] = '\0';
                if (s < line_end && *s == '(') {
                    s++;
                    char params[8][32];
                    int pcount = 0;
                    while (s < line_end && *s != ')') {
                        while (s < line_end && (isspace((unsigned char)*s) || *s == ',')) s++;
                        if (s < line_end && *s == ')') break;
                        int pk = 0;
                        char pname[32];
                        while (s < line_end && (isalnum((unsigned char)*s) || *s == '_') && pk < 31) pname[pk++] = *s++;
                        pname[pk] = '\0';
                        if (pk > 0 && pcount < 8) {
                            strncpy(params[pcount], pname, 31);
                            params[pcount][31] = '\0';
                            pcount++;
                        }
                    }
                    if (s < line_end && *s == ')') s++;
                    while (s < line_end && isspace((unsigned char)*s)) s++;
                    const char *vstart = s;
                    const char *vend = line_end;
                    for (const char *c = vstart; c + 1 < vend; c++) {
                        if (c[0] == '/' && c[1] == '/') { vend = c; break; }
                    }
                    while (vend > vstart && (isspace((unsigned char)vend[-1]) || vend[-1] == '\r')) vend--;
                    char val[256];
                    size_t vlen = (size_t)(vend - vstart);
                    if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
                    memcpy(val, vstart, vlen);
                    val[vlen] = '\0';
                    set_func_macro(st, id, params, pcount, val);
                } else if (s < line_end) {
                    while (s < line_end && isspace((unsigned char)*s)) s++;
                    /* Trim trailing whitespace and CR and // comment */
                    const char *vstart = s;
                    const char *vend = line_end;
                    for (const char *c = vstart; c + 1 < vend; c++) {
                        if (c[0] == '/' && c[1] == '/') { vend = c; break; }
                    }
                    while (vend > vstart && (isspace((unsigned char)vend[-1]) || vend[-1] == '\r')) vend--;
                    char val[256];
                    size_t vlen = (size_t)(vend - vstart);
                    if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
                    memcpy(val, vstart, vlen);
                    val[vlen] = '\0';
                    set_macro(st, id, val);
                } else if (s == line_end) {
                    set_macro(st, id, "1");
                }
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }

            /* #undef NAME */
            if (strncmp(s, "undef", 5) == 0 && isspace((unsigned char)s[5])) {
                s += 5;
                while (s < line_end && isspace((unsigned char)*s)) s++;
                char id[64]; int k = 0;
                while (s < line_end && (isalnum((unsigned char)*s) || *s == '_') && k < 63) id[k++] = *s++;
                id[k] = '\0';
                undef_macro(st, id);
                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }

            /* 1. #include directive (require_once semantics) */
            if (strncmp(s, "include", 7) == 0 && (isspace((unsigned char)s[7]) || s[7] == '"' || s[7] == '<')) {
                s += 7;
                while (s < line_start + line_len && isspace((unsigned char)*s)) s++;

                char delim_close = '\0';
                bool is_system = false;
                if (*s == '"') {
                    delim_close = '"';
                    is_system = false;
                    s++;
                } else if (*s == '<') {
                    delim_close = '>';
                    is_system = true;
                    s++;
                } else {
                    if (out_error && err_size > 0) {
                        snprintf(out_error, err_size, "%s:%d: Expected '\"' or '<' after #include",
                                 include_stack[depth], line_num);
                    }
                    return false;
                }

                const char *fn_start = s;
                while (s < line_start + line_len && *s != delim_close) s++;
                if (s >= line_start + line_len || *s != delim_close) {
                    if (out_error && err_size > 0) {
                        snprintf(out_error, err_size, "%s:%d: Unterminated include filename",
                                 include_stack[depth], line_num);
                    }
                    return false;
                }
                char inc_filename[256];
                size_t fn_len = (size_t)(s - fn_start);
                if (fn_len >= sizeof(inc_filename)) fn_len = sizeof(inc_filename) - 1;
                memcpy(inc_filename, fn_start, fn_len);
                inc_filename[fn_len] = '\0';

                /* Resolve include path using fallback (local -> -I -> -L -> fail) */
                char resolved_path[512];
                if (!resolve_include_path(inc_filename, is_system, filepath,
                                         include_paths, inc_count,
                                         lib_paths, lib_count,
                                         resolved_path, sizeof(resolved_path))) {
                    if (out_error && err_size > 0) {
                        snprintf(out_error, err_size, "%s:%d: Cannot open include file '%s'",
                                 include_stack[depth], line_num, inc_filename);
                    }
                    return false;
                }

                /* require_once semantics: if already included, skip cleanly */
                bool already_included = false;
                for (int f = 0; f < *included_file_count; f++) {
                    if (strcmp(included_files[f], resolved_path) == 0) {
                        already_included = true;
                        break;
                    }
                }
                if (already_included) {
                    buf_append(out_buf, "\n");
                    line_num++;
                    continue;
                }

                /* Circular include check */
                for (int d = 0; d <= depth; d++) {
                    if (strcmp(include_stack[d], resolved_path) == 0) {
                        if (out_error && err_size > 0) {
                            snprintf(out_error, err_size, "%s:%d: Circular include detected for '%s'",
                                     include_stack[depth], line_num, resolved_path);
                        }
                        return false;
                    }
                }

                /* Record as included (require_once) */
                if (*included_file_count < 128) {
                    strncpy(included_files[(*included_file_count)++], resolved_path, 255);
                    included_files[*included_file_count - 1][255] = '\0';
                }

                /* Read included file */
                char *inc_text = read_file_text(resolved_path);
                if (!inc_text) {
                    if (out_error && err_size > 0) {
                        snprintf(out_error, err_size, "%s:%d: Failed reading include file '%s'",
                                 include_stack[depth], line_num, resolved_path);
                    }
                    return false;
                }

                /* Recursively preprocess included file */
                bool ok = preprocess_recursive(inc_text, resolved_path,
                                               include_paths, inc_count,
                                               lib_paths, lib_count,
                                               include_stack, depth + 1,
                                               included_files, included_file_count,
                                               st,
                                               out_buf, out_error, err_size);
                free(inc_text);
                if (!ok) { buf_free(&asm_buf); return false; }

                buf_append(out_buf, "\n");
                line_num++;
                continue;
            }

            /* Any other unrecognized '#' directive: skip and emit blank line to maintain line numbering */
            buf_append(out_buf, "\n");
            line_num++;
            continue;
        }

        if (!is_if_emitting(st)) {
            buf_append(out_buf, "\n");
            line_num++;
            continue;
        }

        if (in_asm || in_fnlower) {
            expand_macros_line(st, line_start, line_len, &asm_buf, true, 0);
            buf_append(&asm_buf, in_fnlower ? "," : "\n");
            buf_append(out_buf, "\n");
            line_num++;
            continue;
        }

        /* Regular source line: expand object-like macros */
        expand_macros_line(st, line_start, line_len, out_buf, false, 0);
        buf_append(out_buf, "\n");
        line_num++;
    }

    if (in_asm) {
        buf_free(&asm_buf);
        if (out_error && err_size > 0) {
            snprintf(out_error, err_size, "%s:%d: Unterminated #asm block (missing #endasm)",
                     include_stack[depth], line_num);
        }
        return false;
    }

    buf_free(&asm_buf);
    return true;
}

char *c_preprocess_source_ex(const char *source, const char *filepath,
                             const char **include_paths, int inc_count,
                             const char **lib_paths, int lib_count,
                             bool *io_string_hb,
                             char *out_error, size_t err_size) {
    if (!source) return NULL;
    if (out_error && err_size > 0) out_error[0] = '\0';

    StrBuf out_buf;
    buf_init(&out_buf);

    char include_stack[C_MAX_INCLUDE_DEPTH][256];
    memset(include_stack, 0, sizeof(include_stack));

    char included_files[128][256];
    int included_file_count = 0;
    memset(included_files, 0, sizeof(included_files));

    if (filepath) {
        strncpy(included_files[included_file_count++], filepath, 255);
        included_files[included_file_count - 1][255] = '\0';
    }

    static CPrepState st;
    memset(&st, 0, sizeof(st));
    set_macro(&st, "_CXC_C", "1");
    set_macro(&st, "__CXC_C__", "1");
    set_macro(&st, "_CXC_C_STRING", (io_string_hb && *io_string_hb) ? "1" : "0");

    bool ok = preprocess_recursive(source, filepath,
                                   include_paths, inc_count,
                                   lib_paths, lib_count,
                                   include_stack, 0,
                                   included_files, &included_file_count,
                                   &st,
                                   &out_buf, out_error, err_size);
    if (!ok) {
        buf_free(&out_buf);
        return NULL;
    }

    if (io_string_hb) {
        int m = find_macro(&st, "_CXC_C_STRING");
        if (m >= 0 && atoi(st.macros[m].value) != 0) {
            *io_string_hb = true;
        }
    }

    return out_buf.data;
}

char *c_preprocess_source(const char *source, const char *filepath,
                          const char **include_paths, int inc_count,
                          const char **lib_paths, int lib_count,
                          char *out_error, size_t err_size) {
    return c_preprocess_source_ex(source, filepath, include_paths, inc_count,
                                  lib_paths, lib_count, NULL, out_error, err_size);
}
