#include "syntax.h"

#include <ctype.h>
#include <string.h>

static int str_ends_with_ci(const char *s, const char *suffix) {
    size_t sl = strlen(s);
    size_t su = strlen(suffix);
    if (sl < su) return 0;
    s += sl - su;
    for (size_t i = 0; i < su; i++) {
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)suffix[i])) {
            return 0;
        }
    }
    return 1;
}

SyntaxLang syntax_detect(const char *path) {
    if (!path || !path[0]) return LANG_PLAIN;
    if (str_ends_with_ci(path, ".c") || str_ends_with_ci(path, ".h") ||
        str_ends_with_ci(path, ".cc") || str_ends_with_ci(path, ".cpp") ||
        str_ends_with_ci(path, ".cxx") || str_ends_with_ci(path, ".hpp") ||
        str_ends_with_ci(path, ".hh") || str_ends_with_ci(path, ".hxx")) {
        return LANG_C;
    }
    if (str_ends_with_ci(path, ".rs")) return LANG_RUST;
    if (str_ends_with_ci(path, ".py") || str_ends_with_ci(path, ".pyw")) return LANG_PYTHON;
    if (str_ends_with_ci(path, ".js") || str_ends_with_ci(path, ".mjs") ||
        str_ends_with_ci(path, ".cjs") || str_ends_with_ci(path, ".jsx") ||
        str_ends_with_ci(path, ".ts") || str_ends_with_ci(path, ".mts") ||
        str_ends_with_ci(path, ".cts") || str_ends_with_ci(path, ".tsx")) {
        return LANG_JS;
    }
    if (str_ends_with_ci(path, ".sh") || str_ends_with_ci(path, ".bash") ||
        str_ends_with_ci(path, ".zsh") || str_ends_with_ci(path, ".dash")) {
        return LANG_SHELL;
    }
    if (str_ends_with_ci(path, ".json") || str_ends_with_ci(path, ".jsonc")) {
        return LANG_JSON;
    }
    if (str_ends_with_ci(path, ".md") || str_ends_with_ci(path, ".markdown")) {
        return LANG_MARKDOWN;
    }
    return LANG_PLAIN;
}

const char *syntax_lang_name(SyntaxLang lang) {
    switch (lang) {
        case LANG_C: return "c";
        case LANG_RUST: return "rust";
        case LANG_PYTHON: return "python";
        case LANG_JS: return "js";
        case LANG_SHELL: return "sh";
        case LANG_JSON: return "json";
        case LANG_MARKDOWN: return "md";
        default: return "text";
    }
}

static int word_in_list(const char *word, size_t len, const char *const *list) {
    for (size_t i = 0; list[i] != NULL; i++) {
        if (strlen(list[i]) == len && memcmp(word, list[i], len) == 0) {
            return 1;
        }
    }
    return 0;
}

static int is_ident_start(unsigned char c) {
    return isalpha(c) || c == '_';
}

static int is_ident_char(unsigned char c) {
    return isalnum(c) || c == '_';
}

static int is_c_like_operator(unsigned char c) {
    return strchr("+-*/%=<>!&|^~?:;.,", (int)c) != NULL;
}

static const char *const C_KEYWORDS[] = {
    "auto", "break", "case", "const", "continue", "default", "do", "else",
    "enum", "extern", "for", "goto", "if", "inline", "register", "restrict",
    "return", "sizeof", "static", "struct", "switch", "typedef", "union",
    "volatile", "while", "class", "namespace", "template", "typename", "using",
    "public", "private", "protected", "virtual", "override", "new", "delete",
    "try", "catch", "throw", "constexpr", "noexcept", "nullptr", "NULL",
    "true", "false", NULL
};

static const char *const C_TYPES[] = {
    "void", "char", "short", "int", "long", "float", "double", "signed",
    "unsigned", "bool", "size_t", "ssize_t", "ptrdiff_t", "int8_t", "int16_t",
    "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t",
    "FILE", "string", "vector", NULL
};

static const char *const RUST_KEYWORDS[] = {
    "as", "async", "await", "break", "const", "continue", "crate", "dyn",
    "else", "enum", "extern", "false", "fn", "for", "if", "impl", "in",
    "let", "loop", "match", "mod", "move", "mut", "pub", "ref", "return",
    "self", "Self", "static", "struct", "super", "trait", "true", "type",
    "unsafe", "use", "where", "while", NULL
};

static const char *const RUST_TYPES[] = {
    "bool", "char", "str", "i8", "i16", "i32", "i64", "i128", "isize",
    "u8", "u16", "u32", "u64", "u128", "usize", "f32", "f64", "String",
    "Vec", "Option", "Result", "Box", "Some", "None", "Ok", "Err", NULL
};

static const char *const PY_KEYWORDS[] = {
    "and", "as", "assert", "async", "await", "break", "class", "continue",
    "def", "del", "elif", "else", "except", "False", "finally", "for",
    "from", "global", "if", "import", "in", "is", "lambda", "None",
    "nonlocal", "not", "or", "pass", "raise", "return", "True", "try",
    "while", "with", "yield", "match", "case", NULL
};

static const char *const PY_TYPES[] = {
    "int", "float", "str", "bool", "list", "dict", "set", "tuple", "bytes",
    "object", "self", "cls", NULL
};

static const char *const JS_KEYWORDS[] = {
    "async", "await", "break", "case", "catch", "class", "const", "continue",
    "default", "delete", "do", "else", "enum", "export", "extends", "false",
    "finally", "for", "from", "function", "if", "import", "in", "instanceof",
    "interface", "let", "new", "null", "of", "return", "static", "super",
    "switch", "this", "throw", "true", "try", "type", "typeof", "undefined",
    "var", "void", "while", "yield", "as", "implements", "readonly", NULL
};

static const char *const JS_TYPES[] = {
    "string", "number", "boolean", "bigint", "symbol", "any", "unknown",
    "never", "object", "Promise", "Array", "Map", "Set", "Record", NULL
};

static const char *const SH_KEYWORDS[] = {
    "if", "then", "else", "elif", "fi", "case", "esac", "for", "select",
    "while", "until", "do", "done", "in", "function", "local", "export",
    "readonly", "return", "exit", "break", "continue", "set", "unset",
    "true", "false", "source", "echo", "printf", "read", NULL
};

static const char *const JSON_KEYWORDS[] = {
    "true", "false", "null", NULL
};

static int highlight_markdown(const char *line, size_t len, uint8_t *tok) {
    size_t i = 0;
    while (i < len && (line[i] == ' ' || line[i] == '\t')) i++;
    if (i < len && line[i] == '#') {
        memset(tok + i, TOK_KEYWORD, len - i);
        return 0;
    }
    if (i + 1 < len && (line[i] == '-' || line[i] == '*' || line[i] == '+') && line[i + 1] == ' ') {
        tok[i] = TOK_OPERATOR;
        i += 2;
    } else if (i < len && line[i] == '>') {
        memset(tok + i, TOK_COMMENT, len - i);
        return 0;
    }
    while (i < len) {
        if (line[i] == '`') {
            size_t start = i++;
            while (i < len && line[i] != '`') i++;
            if (i < len) i++;
            memset(tok + start, TOK_STRING, i - start);
            continue;
        }
        if (i + 1 < len && line[i] == '*' && line[i + 1] == '*') {
            size_t start = i;
            i += 2;
            while (i + 1 < len && !(line[i] == '*' && line[i + 1] == '*')) i++;
            if (i + 1 < len) i += 2;
            else i = len;
            memset(tok + start, TOK_TYPE, i - start);
            continue;
        }
        if (line[i] == '[') {
            size_t start = i++;
            while (i < len && line[i] != ']') i++;
            if (i < len) i++;
            memset(tok + start, TOK_FUNC, i - start);
            continue;
        }
        if (line[i] == '(' && i > 0 && tok[i - 1] == TOK_FUNC) {
            size_t start = i++;
            while (i < len && line[i] != ')') i++;
            if (i < len) i++;
            memset(tok + start, TOK_PREPROC, i - start);
            continue;
        }
        i++;
    }
    return 0;
}

int syntax_highlight_line(SyntaxLang lang, const char *line, size_t len,
                          int in_block_comment, uint8_t *tok_out) {
    memset(tok_out, TOK_NORMAL, len);
    if (lang == LANG_PLAIN || len == 0) {
        return 0;
    }
    if (lang == LANG_MARKDOWN) {
        return highlight_markdown(line, len, tok_out);
    }

    int has_c_comments = (lang == LANG_C || lang == LANG_RUST || lang == LANG_JS || lang == LANG_JSON);
    int has_hash_comments = (lang == LANG_PYTHON || lang == LANG_SHELL);
    int has_preproc = (lang == LANG_C);
    const char *const *kw = NULL;
    const char *const *ty = NULL;

    switch (lang) {
        case LANG_C:      kw = C_KEYWORDS;    ty = C_TYPES;    break;
        case LANG_RUST:   kw = RUST_KEYWORDS; ty = RUST_TYPES; break;
        case LANG_PYTHON: kw = PY_KEYWORDS;   ty = PY_TYPES;   break;
        case LANG_JS:     kw = JS_KEYWORDS;   ty = JS_TYPES;   break;
        case LANG_SHELL:  kw = SH_KEYWORDS;   ty = NULL;       break;
        case LANG_JSON:   kw = JSON_KEYWORDS; ty = NULL;       break;
        default: break;
    }

    size_t i = 0;
    if (in_block_comment && has_c_comments) {
        while (i < len) {
            tok_out[i] = TOK_COMMENT;
            if (i + 1 < len && line[i] == '*' && line[i + 1] == '/') {
                tok_out[i + 1] = TOK_COMMENT;
                i += 2;
                in_block_comment = 0;
                break;
            }
            i++;
        }
        if (in_block_comment) {
            return 1;
        }
    }

    if (has_preproc) {
        size_t ws = i;
        while (ws < len && (line[ws] == ' ' || line[ws] == '\t')) ws++;
        if (ws < len && line[ws] == '#') {
            size_t j = ws + 1;
            while (j < len && (line[j] == ' ' || line[j] == '\t')) j++;
            while (j < len && is_ident_char((unsigned char)line[j])) j++;
            memset(tok_out + ws, TOK_PREPROC, j - ws);
            i = j;
        }
    }

    while (i < len) {
        unsigned char c = (unsigned char)line[i];

        if (has_c_comments && i + 1 < len && line[i] == '/' && line[i + 1] == '/') {
            memset(tok_out + i, TOK_COMMENT, len - i);
            return 0;
        }
        if (has_c_comments && i + 1 < len && line[i] == '/' && line[i + 1] == '*') {
            size_t start = i;
            i += 2;
            int closed = 0;
            while (i < len) {
                if (i + 1 < len && line[i] == '*' && line[i + 1] == '/') {
                    i += 2;
                    closed = 1;
                    break;
                }
                i++;
            }
            memset(tok_out + start, TOK_COMMENT, i - start);
            if (!closed) {
                return 1;
            }
            continue;
        }
        if (has_hash_comments && c == '#') {
            memset(tok_out + i, TOK_COMMENT, len - i);
            return 0;
        }
        if (lang == LANG_RUST && c == '#' && i + 1 < len && (line[i + 1] == '[' || line[i + 1] == '!')) {
            size_t start = i++;
            while (i < len && line[i] != ']') i++;
            if (i < len) i++;
            memset(tok_out + start, TOK_PREPROC, i - start);
            continue;
        }
        if (lang == LANG_PYTHON && c == '@') {
            size_t start = i++;
            while (i < len && (is_ident_char((unsigned char)line[i]) || line[i] == '.')) i++;
            memset(tok_out + start, TOK_PREPROC, i - start);
            continue;
        }
        if (lang == LANG_SHELL && c == '$') {
            size_t start = i++;
            if (i < len && line[i] == '{') {
                while (i < len && line[i] != '}') i++;
                if (i < len) i++;
            } else {
                while (i < len && is_ident_char((unsigned char)line[i])) i++;
            }
            memset(tok_out + start, TOK_TYPE, i - start);
            continue;
        }

        if (c == '"' || c == '\'' || (lang == LANG_JS && c == '`')) {
            unsigned char quote = c;
            size_t start = i++;
            while (i < len) {
                if (line[i] == '\\' && i + 1 < len) {
                    i += 2;
                    continue;
                }
                if ((unsigned char)line[i] == quote) {
                    i++;
                    break;
                }
                i++;
            }
            uint8_t kind = TOK_STRING;
            if (lang == LANG_JSON && quote == '"') {
                size_t k = i;
                while (k < len && (line[k] == ' ' || line[k] == '\t')) k++;
                if (k < len && line[k] == ':') {
                    kind = TOK_TYPE;
                }
            }
            memset(tok_out + start, kind, i - start);
            continue;
        }

        if (isdigit(c)) {
            size_t start = i++;
            if (line[start] == '0' && i < len && (line[i] == 'x' || line[i] == 'X' || line[i] == 'b' || line[i] == 'B')) {
                i++;
                while (i < len && (isxdigit((unsigned char)line[i]) || line[i] == '_')) i++;
            } else {
                while (i < len && (isdigit((unsigned char)line[i]) || line[i] == '.' || line[i] == '_')) i++;
                if (i < len && (line[i] == 'e' || line[i] == 'E')) {
                    i++;
                    if (i < len && (line[i] == '+' || line[i] == '-')) i++;
                    while (i < len && isdigit((unsigned char)line[i])) i++;
                }
            }
            while (i < len && (line[i] == 'u' || line[i] == 'U' || line[i] == 'l' || line[i] == 'L' || line[i] == 'f' || line[i] == 'F')) {
                i++;
            }
            memset(tok_out + start, TOK_NUMBER, i - start);
            continue;
        }

        if (is_ident_start(c)) {
            size_t start = i++;
            while (i < len && is_ident_char((unsigned char)line[i])) i++;
            size_t wlen = i - start;
            uint8_t kind = TOK_NORMAL;
            if (kw && word_in_list(line + start, wlen, kw)) {
                kind = TOK_KEYWORD;
            } else if (ty && word_in_list(line + start, wlen, ty)) {
                kind = TOK_TYPE;
            } else {
                size_t k = i;
                while (k < len && (line[k] == ' ' || line[k] == '\t')) k++;
                if (k < len && line[k] == '(') {
                    kind = TOK_FUNC;
                }
            }
            memset(tok_out + start, kind, wlen);
            continue;
        }

        if (is_c_like_operator(c)) {
            tok_out[i++] = TOK_OPERATOR;
            continue;
        }
        i++;
    }
    return 0;
}
