#define _POSIX_C_SOURCE 200809L

#include "shell.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

static int sb_init(StrBuf *sb) {
    sb->cap = 64U;
    sb->len = 0U;
    sb->data = (char *)malloc(sb->cap);
    if (sb->data == NULL) {
        return -1;
    }
    sb->data[0] = '\0';
    return 0;
}

static int sb_push_char(StrBuf *sb, char ch) {
    if (sb->len + 2U > sb->cap) {
        size_t next_cap = sb->cap * 2U;
        char *grown = (char *)realloc(sb->data, next_cap);
        if (grown == NULL) {
            return -1;
        }
        sb->data = grown;
        sb->cap = next_cap;
    }
    sb->data[sb->len++] = ch;
    sb->data[sb->len] = '\0';
    return 0;
}

static int sb_push_str(StrBuf *sb, const char *s) {
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (sb_push_char(sb, s[i]) != 0) {
            return -1;
        }
    }
    return 0;
}

static int validate_braced_var(const char *line, size_t *pos) {
    size_t p = *pos + 2U;
    if (line[p] == '?' && line[p + 1U] == '}') {
        *pos = p + 2U;
        return 0;
    }
    size_t start = p;
    while (line[p] != '\0' && line[p] != '}') {
        if (!isalnum((unsigned char)line[p]) && line[p] != '_') {
            return -1;
        }
        p++;
    }
    size_t nlen = p - start;
    if (line[p] != '}' || nlen == 0U || nlen >= 128U || isdigit((unsigned char)line[start])) {
        return -1;
    }
    *pos = p + 1U;
    return 0;
}

static int expand_var(const char *line, size_t *pos, int last_status, StrBuf *sb) {
    (*pos)++;
    if (line[*pos] == '?') {
        char num[32];
        snprintf(num, sizeof(num), "%d", last_status);
        (*pos)++;
        return sb_push_str(sb, num);
    }
    if (line[*pos] == '{') {
        (*pos)++;
        if (line[*pos] == '?' && line[*pos + 1U] == '}') {
            char num[32];
            snprintf(num, sizeof(num), "%d", last_status);
            (*pos) += 2U;
            return sb_push_str(sb, num);
        }
        char name[128];
        size_t nlen = 0U;
        while (line[*pos] != '\0' && line[*pos] != '}' && nlen + 1U < sizeof(name)) {
            if (!isalnum((unsigned char)line[*pos]) && line[*pos] != '_') {
                return -1;
            }
            name[nlen++] = line[*pos];
            (*pos)++;
        }
        if (line[*pos] != '}' || nlen == 0U || isdigit((unsigned char)name[0])) {
            return -1;
        }
        (*pos)++;
        name[nlen] = '\0';
        const char *val = getenv(name);
        return (val != NULL) ? sb_push_str(sb, val) : 0;
    }
    if (!isalpha((unsigned char)line[*pos]) && line[*pos] != '_') {
        return sb_push_char(sb, '$');
    }
    char name[128];
    size_t nlen = 0U;
    while ((isalnum((unsigned char)line[*pos]) || line[*pos] == '_') && nlen + 1U < sizeof(name)) {
        name[nlen++] = line[*pos];
        (*pos)++;
    }
    while (isalnum((unsigned char)line[*pos]) || line[*pos] == '_') {
        (*pos)++;
    }
    name[nlen] = '\0';
    const char *val = getenv(name);
    return (val != NULL) ? sb_push_str(sb, val) : 0;
}

static int push_token(TokenList *out, size_t *cap, TokenType type, char *text) {
    if (text == NULL) {
        return -1;
    }
    if (out->count == *cap) {
        size_t next_cap = (*cap == 0U) ? 16U : (*cap * 2U);
        Token *grown = (Token *)realloc(out->items, next_cap * sizeof(Token));
        if (grown == NULL) {
            free(text);
            return -1;
        }
        out->items = grown;
        *cap = next_cap;
    }
    out->items[out->count].type = type;
    out->items[out->count].text = text;
    out->count++;
    return 0;
}

static int is_dquote_escapable(char ch) {
    return ch == '$' || ch == '`' || ch == '"' || ch == '\\' || ch == '\n';
}

char *shell_expand_word(const char *raw, int last_status) {
    if (raw == NULL) {
        return NULL;
    }
    StrBuf word;
    if (sb_init(&word) != 0) {
        return NULL;
    }
    size_t i = 0U;
    while (raw[i] != '\0') {
        char c = raw[i];
        if (c == '\'') {
            i++;
            while (raw[i] != '\0' && raw[i] != '\'') {
                if (sb_push_char(&word, raw[i++]) != 0) {
                    free(word.data);
                    return NULL;
                }
            }
            if (raw[i] != '\'') {
                free(word.data);
                return NULL;
            }
            i++;
        } else if (c == '"') {
            i++;
            while (raw[i] != '\0' && raw[i] != '"') {
                if (raw[i] == '\\' && raw[i + 1U] != '\0') {
                    if (is_dquote_escapable(raw[i + 1U])) {
                        i++;
                        if (sb_push_char(&word, raw[i++]) != 0) {
                            free(word.data);
                            return NULL;
                        }
                    } else {
                        if (sb_push_char(&word, raw[i++]) != 0) {
                            free(word.data);
                            return NULL;
                        }
                    }
                } else if (raw[i] == '$') {
                    if (expand_var(raw, &i, last_status, &word) != 0) {
                        free(word.data);
                        return NULL;
                    }
                } else {
                    if (sb_push_char(&word, raw[i++]) != 0) {
                        free(word.data);
                        return NULL;
                    }
                }
            }
            if (raw[i] != '"') {
                free(word.data);
                return NULL;
            }
            i++;
        } else if (c == '\\') {
            if (raw[i + 1U] == '\0') {
                free(word.data);
                return NULL;
            }
            i++;
            if (sb_push_char(&word, raw[i++]) != 0) {
                free(word.data);
                return NULL;
            }
        } else if (c == '$') {
            if (expand_var(raw, &i, last_status, &word) != 0) {
                free(word.data);
                return NULL;
            }
        } else {
            if (sb_push_char(&word, raw[i++]) != 0) {
                free(word.data);
                return NULL;
            }
        }
    }
    return word.data;
}

int shell_tokenize_raw(const char *line, TokenList *out) {
    if (line == NULL || out == NULL) {
        return -1;
    }
    out->items = NULL;
    out->count = 0U;
    size_t cap = 0U;
    size_t i = 0U;

    while (line[i] != '\0') {
        if (isspace((unsigned char)line[i])) {
            i++;
            continue;
        }
        if (line[i] == '#') {
            break;
        }
        if (line[i] == '2' && line[i + 1U] == '>' && line[i + 2U] == '&' && line[i + 3U] == '1') {
            if (push_token(out, &cap, TOK_REDIR_ERR_TO_OUT, strdup("2>&1")) != 0) {
                shell_free_tokens(out);
                return -1;
            }
            i += 4U;
            continue;
        }
        if (line[i] == '2' && line[i + 1U] == '>' && line[i + 2U] == '>') {
            if (push_token(out, &cap, TOK_REDIR_ERR_APPEND, strdup("2>>")) != 0) {
                shell_free_tokens(out);
                return -1;
            }
            i += 3U;
            continue;
        }
        if (line[i] == '2' && line[i + 1U] == '>') {
            if (push_token(out, &cap, TOK_REDIR_ERR, strdup("2>")) != 0) {
                shell_free_tokens(out);
                return -1;
            }
            i += 2U;
            continue;
        }
        if (line[i] == '&' && line[i + 1U] == '&') {
            if (push_token(out, &cap, TOK_AND, strdup("&&")) != 0) {
                shell_free_tokens(out);
                return -1;
            }
            i += 2U;
            continue;
        }
        if (line[i] == '|' && line[i + 1U] == '|') {
            if (push_token(out, &cap, TOK_OR, strdup("||")) != 0) {
                shell_free_tokens(out);
                return -1;
            }
            i += 2U;
            continue;
        }
        if (line[i] == '>' && line[i + 1U] == '>') {
            if (push_token(out, &cap, TOK_REDIR_APPEND, strdup(">>")) != 0) {
                shell_free_tokens(out);
                return -1;
            }
            i += 2U;
            continue;
        }
        if (line[i] == '|' || line[i] == '<' || line[i] == '>' || line[i] == ';' || line[i] == '&') {
            TokenType tt = TOK_PIPE;
            const char *sym = "|";
            if (line[i] == '<') {
                tt = TOK_REDIR_IN;
                sym = "<";
            } else if (line[i] == '>') {
                tt = TOK_REDIR_OUT;
                sym = ">";
            } else if (line[i] == ';') {
                tt = TOK_SEMI;
                sym = ";";
            } else if (line[i] == '&') {
                tt = TOK_BG;
                sym = "&";
            }
            if (push_token(out, &cap, tt, strdup(sym)) != 0) {
                shell_free_tokens(out);
                return -1;
            }
            i++;
            continue;
        }

        size_t start = i;
        while (line[i] != '\0' && !isspace((unsigned char)line[i])) {
            char c = line[i];
            if (c == '|' || c == '<' || c == '>' || c == ';' || c == '&') {
                break;
            }
            if (c == '\'') {
                i++;
                while (line[i] != '\0' && line[i] != '\'') {
                    i++;
                }
                if (line[i] != '\'') {
                    shell_free_tokens(out);
                    return -1;
                }
                i++;
            } else if (c == '"') {
                i++;
                while (line[i] != '\0' && line[i] != '"') {
                    if (line[i] == '\\' && line[i + 1U] != '\0') {
                        i += is_dquote_escapable(line[i + 1U]) ? 2U : 1U;
                    } else if (line[i] == '$' && line[i + 1U] == '{') {
                        if (validate_braced_var(line, &i) != 0) {
                            shell_free_tokens(out);
                            return -1;
                        }
                    } else {
                        i++;
                    }
                }
                if (line[i] != '"') {
                    shell_free_tokens(out);
                    return -1;
                }
                i++;
            } else if (c == '\\') {
                if (line[i + 1U] == '\0') {
                    shell_free_tokens(out);
                    return -1;
                }
                i += 2U;
            } else if (c == '$' && line[i + 1U] == '{') {
                if (validate_braced_var(line, &i) != 0) {
                    shell_free_tokens(out);
                    return -1;
                }
            } else {
                i++;
            }
        }
        size_t wlen = i - start;
        char *raw_word = (char *)malloc(wlen + 1U);
        if (raw_word == NULL) {
            shell_free_tokens(out);
            return -1;
        }
        memcpy(raw_word, line + start, wlen);
        raw_word[wlen] = '\0';
        if (push_token(out, &cap, TOK_WORD, raw_word) != 0) {
            shell_free_tokens(out);
            return -1;
        }
    }
    return 0;
}

int shell_tokenize(const char *line, int last_status, TokenList *out) {
    if (shell_tokenize_raw(line, out) != 0) {
        return -1;
    }
    for (size_t i = 0U; i < out->count; i++) {
        if (out->items[i].type == TOK_WORD) {
            char *expanded = shell_expand_word(out->items[i].text, last_status);
            if (expanded == NULL) {
                shell_free_tokens(out);
                return -1;
            }
            free(out->items[i].text);
            out->items[i].text = expanded;
        }
    }
    return 0;
}

void shell_free_tokens(TokenList *list) {
    if (list == NULL || list->items == NULL) {
        return;
    }
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].text);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0U;
}
