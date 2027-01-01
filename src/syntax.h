#ifndef IPP_SYNTAX_H
#define IPP_SYNTAX_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    LANG_PLAIN = 0,
    LANG_C,
    LANG_RUST,
    LANG_PYTHON,
    LANG_JS,
    LANG_SHELL,
    LANG_JSON,
    LANG_MARKDOWN
} SyntaxLang;

typedef enum {
    TOK_NORMAL = 0,
    TOK_KEYWORD,
    TOK_TYPE,
    TOK_STRING,
    TOK_COMMENT,
    TOK_NUMBER,
    TOK_FUNC,
    TOK_PREPROC,
    TOK_OPERATOR
} SyntaxTok;

SyntaxLang syntax_detect(const char *path);
const char *syntax_lang_name(SyntaxLang lang);
int syntax_highlight_line(SyntaxLang lang, const char *line, size_t len,
                          int in_block_comment, uint8_t *tok_out);

#endif
