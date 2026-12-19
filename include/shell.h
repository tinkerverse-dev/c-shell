#ifndef TINKERVERSE_SHELL_H
#define TINKERVERSE_SHELL_H

#include <stddef.h>
#include <sys/types.h>

#define SHELL_MAX_JOBS 32U

typedef enum {
    TOK_WORD = 0,
    TOK_PIPE,
    TOK_REDIR_IN,
    TOK_REDIR_OUT,
    TOK_REDIR_APPEND,
    TOK_REDIR_ERR,
    TOK_REDIR_ERR_APPEND,
    TOK_REDIR_ERR_TO_OUT,
    TOK_AND,
    TOK_OR,
    TOK_SEMI,
    TOK_BG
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
    char *redir_err;
    int append_err;
    int err_to_out;
} Command;

typedef struct {
    Command *cmds;
    size_t count;
    int background;
} Pipeline;

typedef enum {
    COND_NONE = 0,
    COND_AND,
    COND_OR,
    COND_SEMI,
    COND_BG
} ChainOp;

typedef struct {
    Pipeline *pipelines;
    ChainOp *ops;
    size_t count;
} CommandSequence;

typedef struct {
    int id;
    pid_t pid;
    int active;
    int done;
    int exit_status;
    char cmd[128];
} ShellJob;

typedef struct {
    int last_status;
    int should_exit;
    int exit_code;
    int interactive;
    int next_job_id;
    ShellJob jobs[SHELL_MAX_JOBS];
} ShellState;

void shell_init(ShellState *state, int interactive);
void shell_setup_signals(int interactive);
void shell_reap_jobs(ShellState *state);

int shell_tokenize(const char *line, int last_status, TokenList *out);
int shell_tokenize_raw(const char *line, TokenList *out);
char *shell_expand_word(const char *raw, int last_status);
void shell_free_tokens(TokenList *list);

int shell_parse(const TokenList *tokens, CommandSequence *seq);
void shell_free_sequence(CommandSequence *seq);

int shell_is_builtin(const char *name);
int shell_run_builtin(ShellState *state, const Command *cmd);
char *shell_find_in_path(const char *name);

int shell_eval_line(ShellState *state, const char *line);

#endif
