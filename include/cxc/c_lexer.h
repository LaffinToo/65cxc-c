#ifndef CODEX_C_LEXER_H
#define CODEX_C_LEXER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    /* Special */
    CTOK_EOF,
    CTOK_ERROR,

    /* Literals & Identifiers */
    CTOK_IDENT,
    CTOK_INT_LIT,
    CTOK_CHAR_LIT,
    CTOK_STR_LIT,

    /* Keywords */
    CTOK_INT,
    CTOK_CHAR,
    CTOK_SHORT,
    CTOK_LONG,
    CTOK_VOID,
    CTOK_CONST,
    CTOK_IF,
    CTOK_ELSE,
    CTOK_WHILE,
    CTOK_DO,
    CTOK_FOR,
    CTOK_BREAK,
    CTOK_CONTINUE,
    CTOK_SWITCH,
    CTOK_CASE,
    CTOK_DEFAULT,
    CTOK_RETURN,
    CTOK_TYPEDEF,
    CTOK_ENUM,
    CTOK_EXTERN,
    CTOK_STATIC,
    CTOK_INLINE,
    CTOK_SIZEOF,
    CTOK_STRUCT,
    CTOK_ASM,
    CTOK_FNLOWER,
    CTOK_ZP,
    CTOK_AT,
    CTOK_UINT8,
    CTOK_INT8,
    CTOK_UINT16,
    CTOK_INT16,
    CTOK_UNSIGNED,

    /* Operators */
    CTOK_DOT,           /* . */
    CTOK_ELLIPSIS,      /* ... */
    CTOK_ARROW,         /* -> */
    CTOK_PLUS,          /* + */
    CTOK_MINUS,         /* - */
    CTOK_STAR,          /* * */
    CTOK_SLASH,         /* / */
    CTOK_PERCENT,       /* % */
    CTOK_AMP,           /* & */
    CTOK_PIPE,          /* | */
    CTOK_CARET,         /* ^ */
    CTOK_TILDE,         /* ~ */
    CTOK_BANG,          /* ! */

    CTOK_LSHIFT,        /* << */
    CTOK_RSHIFT,        /* >> */

    CTOK_EQ_EQ,         /* == */
    CTOK_BANG_EQ,       /* != */
    CTOK_LT,            /* < */
    CTOK_LT_EQ,         /* <= */
    CTOK_GT,            /* > */
    CTOK_GT_EQ,         /* >= */

    CTOK_AMP_AMP,       /* && */
    CTOK_PIPE_PIPE,     /* || */

    CTOK_PLUS_PLUS,     /* ++ */
    CTOK_MINUS_MINUS,   /* -- */

    CTOK_ASSIGN,        /* = */
    CTOK_PLUS_ASSIGN,   /* += */
    CTOK_MINUS_ASSIGN,  /* -= */
    CTOK_STAR_ASSIGN,   /* *= */
    CTOK_SLASH_ASSIGN,  /* /= */
    CTOK_AMP_ASSIGN,    /* &= */
    CTOK_PIPE_ASSIGN,   /* |= */
    CTOK_CARET_ASSIGN,  /* ^= */
    CTOK_PERCENT_ASSIGN,/* %= */
    CTOK_LSHIFT_ASSIGN, /* <<= */
    CTOK_RSHIFT_ASSIGN, /* >>= */

    /* Delimiters */
    CTOK_LPAREN,        /* ( */
    CTOK_RPAREN,        /* ) */
    CTOK_LBRACE,        /* { */
    CTOK_RBRACE,        /* } */
    CTOK_LBRACKET,      /* [ */
    CTOK_RBRACKET,      /* ] */
    CTOK_SEMICOLON,     /* ; */
    CTOK_COMMA,         /* , */
    CTOK_COLON,         /* : */
    CTOK_QUESTION       /* ? */
} CTokenType;

typedef struct {
    CTokenType type;
    const char *start;
    size_t length;
    int line;
    int col;
    int64_t int_val;
    uint16_t hash65;
    char str_val[2048];
} CToken;

typedef struct {
    const char *source;
    const char *current;
    int line;
    int col;
} CLexer;

void c_lexer_init(CLexer *lexer, const char *source);
CToken c_lexer_next(CLexer *lexer);
const char *c_token_type_name(CTokenType type);

#endif /* CODEX_C_LEXER_H */
