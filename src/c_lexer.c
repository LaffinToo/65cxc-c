#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "c_lexer.h"
#include "clcl/ourohash65.h"

void c_lexer_init(CLexer *lexer, const char *source) {
    lexer->source  = source;
    lexer->current = source;
    lexer->line    = 1;
    lexer->col     = 1;
}

static char peek(CLexer *lexer) {
    return *lexer->current;
}

static char peek_next(CLexer *lexer) {
    if (*lexer->current == '\0') return '\0';
    return *(lexer->current + 1);
}

static char advance(CLexer *lexer) {
    char c = *lexer->current++;
    if (c == '\n') {
        lexer->line++;
        lexer->col = 1;
    } else {
        lexer->col++;
    }
    return c;
}

static void skip_whitespace_and_comments(CLexer *lexer) {
    for (;;) {
        char c = peek(lexer);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            advance(lexer);
        } else if (c == '/' && peek_next(lexer) == '/') {
            /* Single-line comment */
            while (peek(lexer) && peek(lexer) != '\n') {
                advance(lexer);
            }
        } else if (c == '/' && peek_next(lexer) == '*') {
            /* Block comment */
            advance(lexer); advance(lexer);
            while (peek(lexer) && !(peek(lexer) == '*' && peek_next(lexer) == '/')) {
                advance(lexer);
            }
            if (peek(lexer)) {
                advance(lexer); advance(lexer);
            }
        } else if (c == '#') {
            /* Skip preprocessor directive lines for now */
            while (peek(lexer) && peek(lexer) != '\n') {
                advance(lexer);
            }
        } else {
            break;
        }
    }
}

static CToken make_token(CLexer *lexer, CTokenType type, const char *start) {
    CToken tok;
    tok.type = type;
    tok.start = start;
    tok.length = (size_t)(lexer->current - start);
    tok.line = lexer->line;
    tok.col = lexer->col;
    tok.int_val = 0;
    tok.hash65 = 0;
    tok.str_val[0] = '\0';
    return tok;
}

static CToken make_error_token(CLexer *lexer, const char *msg) {
    CToken tok;
    tok.type = CTOK_ERROR;
    tok.start = msg;
    tok.length = strlen(msg);
    tok.line = lexer->line;
    tok.col = lexer->col;
    tok.int_val = 0;
    tok.hash65 = 0;
    strncpy(tok.str_val, msg, sizeof(tok.str_val) - 1);
    tok.str_val[sizeof(tok.str_val) - 1] = '\0';
    return tok;
}

static CTokenType check_keyword(const char *text, size_t len) {
    #define MATCH_KW(str, tok) if (len == strlen(str) && memcmp(text, str, len) == 0) return tok
    MATCH_KW("int", CTOK_INT);
    MATCH_KW("char", CTOK_CHAR);
    MATCH_KW("short", CTOK_SHORT);
    MATCH_KW("long", CTOK_LONG);
    MATCH_KW("void", CTOK_VOID);
    MATCH_KW("const", CTOK_CONST);
    MATCH_KW("if", CTOK_IF);
    MATCH_KW("else", CTOK_ELSE);
    MATCH_KW("while", CTOK_WHILE);
    MATCH_KW("do", CTOK_DO);
    MATCH_KW("for", CTOK_FOR);
    MATCH_KW("break", CTOK_BREAK);
    MATCH_KW("continue", CTOK_CONTINUE);
    MATCH_KW("switch", CTOK_SWITCH);
    MATCH_KW("case", CTOK_CASE);
    MATCH_KW("default", CTOK_DEFAULT);
    MATCH_KW("return", CTOK_RETURN);
    MATCH_KW("typedef", CTOK_TYPEDEF);
    MATCH_KW("enum", CTOK_ENUM);
    MATCH_KW("extern", CTOK_EXTERN);
    MATCH_KW("static", CTOK_STATIC);
    MATCH_KW("inline", CTOK_INLINE);
    MATCH_KW("sizeof", CTOK_SIZEOF);
    MATCH_KW("struct", CTOK_STRUCT);
    MATCH_KW("asm", CTOK_ASM);
    MATCH_KW("__asm", CTOK_ASM);
    MATCH_KW("__asm__", CTOK_ASM);
    MATCH_KW("__fnlower__", CTOK_FNLOWER);
    MATCH_KW("__zp", CTOK_ZP);
    MATCH_KW("zp", CTOK_ZP);
    MATCH_KW("__at", CTOK_AT);
    MATCH_KW("__at__", CTOK_AT);
    MATCH_KW("at", CTOK_AT);
    MATCH_KW("uint8_t", CTOK_UINT8);
    MATCH_KW("int8_t", CTOK_INT8);
    MATCH_KW("u8", CTOK_UINT8);
    MATCH_KW("i8", CTOK_INT8);
    MATCH_KW("uint16_t", CTOK_UINT16);
    MATCH_KW("int16_t", CTOK_INT16);
    MATCH_KW("u16", CTOK_UINT16);
    MATCH_KW("i16", CTOK_INT16);
    MATCH_KW("unsigned", CTOK_UNSIGNED);
    #undef MATCH_KW
    return CTOK_IDENT;
}

CToken c_lexer_next(CLexer *lexer) {
    skip_whitespace_and_comments(lexer);

    const char *start = lexer->current;
    if (*start == '\0') {
        return make_token(lexer, CTOK_EOF, start);
    }

    char c = advance(lexer);

    /* Identifiers & Keywords */
    if (isalpha((unsigned char)c) || c == '_') {
        while (isalnum((unsigned char)peek(lexer)) || peek(lexer) == '_') {
            advance(lexer);
        }
        size_t len = (size_t)(lexer->current - start);
        CTokenType type = check_keyword(start, len);
        CToken tok = make_token(lexer, type, start);
        tok.hash65 = ouro65(start, len, 0);
        if (len < sizeof(tok.str_val)) {
            memcpy(tok.str_val, start, len);
            tok.str_val[len] = '\0';
        }
        return tok;
    }

    /* Numbers: $-prefixed hex ($0C00) */
    if (c == '$') {
        const char *hex_start = lexer->current;
        while (isxdigit((unsigned char)peek(lexer))) advance(lexer);
        if (lexer->current == hex_start) {
            return make_error_token(lexer, "Expected hex digits after '$'");
        }
        while (peek(lexer) == 'u' || peek(lexer) == 'U' || peek(lexer) == 'l' || peek(lexer) == 'L') advance(lexer);
        CToken tok = make_token(lexer, CTOK_INT_LIT, start);
        tok.int_val = (int64_t)strtoll(hex_start, NULL, 16);
        return tok;
    }

    /* Numbers: Decimal, Hex (0x...), Binary (0b...) */
    if (isdigit((unsigned char)c)) {
        int base = 10;
        const char *num_start = start;
        if (c == '0' && (peek(lexer) == 'x' || peek(lexer) == 'X')) {
            advance(lexer);
            base = 16;
            while (isxdigit((unsigned char)peek(lexer))) advance(lexer);
        } else if (c == '0' && (peek(lexer) == 'b' || peek(lexer) == 'B')) {
            advance(lexer);
            base = 2;
            num_start = lexer->current;
            while (peek(lexer) == '0' || peek(lexer) == '1') advance(lexer);
        } else {
            while (isdigit((unsigned char)peek(lexer))) advance(lexer);
        }
        while (peek(lexer) == 'u' || peek(lexer) == 'U' || peek(lexer) == 'l' || peek(lexer) == 'L') advance(lexer);

        CToken tok = make_token(lexer, CTOK_INT_LIT, start);
        tok.int_val = (int64_t)strtoll(num_start, NULL, base);
        return tok;
    }

    /* Character Literal 'c' */
    if (c == '\'') {
        char ch = advance(lexer);
        if (ch == '\\') {
            char esc = advance(lexer);
            if (esc == 'n') ch = '\n';
            else if (esc == 'r') ch = '\r';
            else if (esc == 't') ch = '\t';
            else if (esc == '0') ch = '\0';
            else ch = esc;
        }
        if (peek(lexer) == '\'') advance(lexer);
        CToken tok = make_token(lexer, CTOK_CHAR_LIT, start);
        tok.int_val = (int32_t)(unsigned char)ch;
        return tok;
    }

    /* String Literal "..." */
    if (c == '"') {
        char buf[2048];
        size_t bi = 0;
        while (peek(lexer) && peek(lexer) != '"') {
            char ch = advance(lexer);
            if (ch == '\\' && peek(lexer)) {
                char esc = advance(lexer);
                if (esc == 'n') ch = '\n';
                else if (esc == 'r') ch = '\r';
                else if (esc == 't') ch = '\t';
                else if (esc == '0') ch = '\0';
                else if (esc == '\r' && peek(lexer) == '\n') { advance(lexer); continue; }
                else if (esc == '\n') continue;
                else ch = esc;
            }
            if (bi < sizeof(buf) - 1) {
                buf[bi++] = ch;
            }
        }
        buf[bi] = '\0';
        if (peek(lexer) == '"') advance(lexer);

        CToken tok = make_token(lexer, CTOK_STR_LIT, start);
        tok.hash65 = ouro65(buf, bi, 0);
        memcpy(tok.str_val, buf, bi + 1);
        return tok;
    }

    /* Operators and Delimiters */
    switch (c) {
        case '+':
            if (peek(lexer) == '+') { advance(lexer); return make_token(lexer, CTOK_PLUS_PLUS, start); }
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_PLUS_ASSIGN, start); }
            return make_token(lexer, CTOK_PLUS, start);
        case '-':
            if (peek(lexer) == '>') { advance(lexer); return make_token(lexer, CTOK_ARROW, start); }
            if (peek(lexer) == '-') { advance(lexer); return make_token(lexer, CTOK_MINUS_MINUS, start); }
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_MINUS_ASSIGN, start); }
            return make_token(lexer, CTOK_MINUS, start);
        case '.':
            if (peek(lexer) == '.' && lexer->current[1] == '.') {
                advance(lexer);
                advance(lexer);
                return make_token(lexer, CTOK_ELLIPSIS, start);
            }
            return make_token(lexer, CTOK_DOT, start);
        case '*':
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_STAR_ASSIGN, start); }
            return make_token(lexer, CTOK_STAR, start);
        case '/':
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_SLASH_ASSIGN, start); }
            return make_token(lexer, CTOK_SLASH, start);
        case '%':
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_PERCENT_ASSIGN, start); }
            return make_token(lexer, CTOK_PERCENT, start);
        case '&':
            if (peek(lexer) == '&') { advance(lexer); return make_token(lexer, CTOK_AMP_AMP, start); }
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_AMP_ASSIGN, start); }
            return make_token(lexer, CTOK_AMP, start);
        case '|':
            if (peek(lexer) == '|') { advance(lexer); return make_token(lexer, CTOK_PIPE_PIPE, start); }
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_PIPE_ASSIGN, start); }
            return make_token(lexer, CTOK_PIPE, start);
        case '^':
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_CARET_ASSIGN, start); }
            return make_token(lexer, CTOK_CARET, start);
        case '~': return make_token(lexer, CTOK_TILDE, start);
        case '!':
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_BANG_EQ, start); }
            return make_token(lexer, CTOK_BANG, start);
        case '<':
            if (peek(lexer) == '<') {
                advance(lexer);
                if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_LSHIFT_ASSIGN, start); }
                return make_token(lexer, CTOK_LSHIFT, start);
            }
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_LT_EQ, start); }
            return make_token(lexer, CTOK_LT, start);
        case '>':
            if (peek(lexer) == '>') {
                advance(lexer);
                if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_RSHIFT_ASSIGN, start); }
                return make_token(lexer, CTOK_RSHIFT, start);
            }
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_GT_EQ, start); }
            return make_token(lexer, CTOK_GT, start);
        case '=':
            if (peek(lexer) == '=') { advance(lexer); return make_token(lexer, CTOK_EQ_EQ, start); }
            return make_token(lexer, CTOK_ASSIGN, start);
        case '(': return make_token(lexer, CTOK_LPAREN, start);
        case ')': return make_token(lexer, CTOK_RPAREN, start);
        case '{': return make_token(lexer, CTOK_LBRACE, start);
        case '}': return make_token(lexer, CTOK_RBRACE, start);
        case '[': return make_token(lexer, CTOK_LBRACKET, start);
        case ']': return make_token(lexer, CTOK_RBRACKET, start);
        case ';': return make_token(lexer, CTOK_SEMICOLON, start);
        case ',': return make_token(lexer, CTOK_COMMA, start);
        case ':': return make_token(lexer, CTOK_COLON, start);
        case '?': return make_token(lexer, CTOK_QUESTION, start);
        default:
            return make_error_token(lexer, "Unexpected character");
    }
}

const char *c_token_type_name(CTokenType type) {
    switch (type) {
        case CTOK_EOF: return "EOF";
        case CTOK_IDENT: return "IDENT";
        case CTOK_INT_LIT: return "INT_LIT";
        case CTOK_CHAR_LIT: return "CHAR_LIT";
        case CTOK_STR_LIT: return "STR_LIT";
        case CTOK_INT: return "int";
        case CTOK_CHAR: return "char";
        case CTOK_SHORT: return "short";
        case CTOK_VOID: return "void";
        case CTOK_IF: return "if";
        case CTOK_ELSE: return "else";
        case CTOK_WHILE: return "while";
        case CTOK_DO: return "do";
        case CTOK_FOR: return "for";
        case CTOK_RETURN: return "return";
        case CTOK_ASM: return "asm";
        case CTOK_FNLOWER: return "__fnlower__";
        case CTOK_ZP: return "zp";
        case CTOK_AT: return "at";
        case CTOK_UINT8: return "uint8_t";
        case CTOK_INT8: return "int8_t";
        case CTOK_UINT16: return "uint16_t";
        case CTOK_INT16: return "int16_t";
        case CTOK_UNSIGNED: return "unsigned";
        case CTOK_PLUS: return "+";
        case CTOK_MINUS: return "-";
        case CTOK_STAR: return "*";
        case CTOK_SLASH: return "/";
        case CTOK_ASSIGN: return "=";
        case CTOK_SEMICOLON: return ";";
        default: return "TOKEN";
    }
}
