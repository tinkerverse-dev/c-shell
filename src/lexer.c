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

int shell_tokenize(const char *line, int last_status, TokenList *out) {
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

        StrBuf word;
        if (sb_init(&word) != 0) {
            shell_free_tokens(out);
            return -1;
        }
        while (line[i] != '\0' && !isspace((unsigned char)line[i])) {
            char c = line[i];
            if (c == '|' || c == '<' || c == '>' || c == ';' || c == '&') {
                break;
            }
            if (c == '\'') {
                i++;
                while (line[i] != '\0' && line[i] != '\'') {
                    if (sb_push_char(&word, line[i++]) != 0) {
                        free(word.data);
                        shell_free_tokens(out);
                        return -1;
                    }
                }
                if (line[i] != '\'') {
                    free(word.data);
                    shell_free_tokens(out);
                    return -1;
                }
                i++;
            } else if (c == '"') {
                i++;
                while (line[i] != '\0' && line[i] != '"') {
                    if (line[i] == '\\' && line[i + 1U] != '\0') {
                        if (is_dquote_escapable(line[i + 1U])) {
                            i++;
                            if (sb_push_char(&word, line[i++]) != 0) {
                                free(word.data);
                                shell_free_tokens(out);
                                return -1;
                            }
                        } else {
                            if (sb_push_char(&word, line[i++]) != 0) {
                                free(word.data);
                                shell_free_tokens(out);
                                return -1;
                            }
                        }
                    } else if (line[i] == '$') {
                        if (expand_var(line, &i, last_status, &word) != 0) {
                            free(word.data);
                            shell_free_tokens(out);
                            return -1;
                        }
                    } else {
                        if (sb_push_char(&word, line[i++]) != 0) {
                            free(word.data);
                            shell_free_tokens(out);
                            return -1;
                        }
                    }
                }
                if (line[i] != '"') {
                    free(word.data);
                    shell_free_tokens(out);
                    return -1;
                }
                i++;
            } else if (c == '\\') {
                if (line[i + 1U] == '\0') {
                    free(word.data);
                    shell_free_tokens(out);
                    return -1;
                }
                i++;
                if (sb_push_char(&word, line[i++]) != 0) {
                    free(word.data);
                    shell_free_tokens(out);
                    return -1;
                }
            } else if (c == '$') {
                if (expand_var(line, &i, last_status, &word) != 0) {
                    free(word.data);
                    shell_free_tokens(out);
                    return -1;
                }
            } else {
                if (sb_push_char(&word, line[i++]) != 0) {
                    free(word.data);
                    shell_free_tokens(out);
                    return -1;
                }
            }
        }
        if (push_token(out, &cap, TOK_WORD, word.data) != 0) {
            shell_free_tokens(out);
            return -1;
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
