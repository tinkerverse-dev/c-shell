#ifndef TINKERVERSE_SHELL_H
#define TINKERVERSE_SHELL_H

#include <stddef.h>

typedef enum {
    TOK_WORD = 0,
    TOK_PIPE,
    TOK_REDIR_IN,
    TOK_REDIR_OUT,
    TOK_REDIR_APPEND,
    TOK_AND,
    TOK_OR,
    TOK_SEMI
} TokenType;

typedef struct {
    TokenType type;
    char *text;
} Token;

typedef struct {
    Token *items;
    size_t count;
} TokenList;

typedef struct {
    char **argv;
    size_t argc;
    char *redir_in;
    char *redir_out;
    int append_out;
} Command;

typedef struct {
    Command *cmds;
    size_t count;
} Pipeline;

typedef enum {
    COND_NONE = 0,
    COND_AND,
    COND_OR,
    COND_SEMI
} ChainOp;

typedef struct {
    Pipeline *pipelines;
    ChainOp *ops;
    size_t count;
} CommandSequence;

typedef struct {
    int last_status;
    int should_exit;
    int exit_code;
} ShellState;

int shell_tokenize(const char *line, int last_status, TokenList *out);
void shell_free_tokens(TokenList *list);

int shell_parse(const TokenList *tokens, CommandSequence *seq);
void shell_free_sequence(CommandSequence *seq);

int shell_is_builtin(const char *name);
int shell_run_builtin(ShellState *state, const Command *cmd);
char *shell_find_in_path(const char *name);

int shell_eval_line(ShellState *state, const char *line);

#endif
