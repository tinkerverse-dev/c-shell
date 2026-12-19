#define _POSIX_C_SOURCE 200809L

#include "shell.h"

#include <stdlib.h>
#include <string.h>

static int append_arg(Command *cmd, const char *word) {
    char **grown = (char **)realloc(cmd->argv, (cmd->argc + 2U) * sizeof(char *));
    if (grown == NULL) {
        return -1;
    }
    cmd->argv = grown;
    cmd->argv[cmd->argc] = strdup(word);
    if (cmd->argv[cmd->argc] == NULL) {
        return -1;
    }
    cmd->argc++;
    cmd->argv[cmd->argc] = NULL;
    return 0;
}

static void free_command(Command *cmd) {
    for (size_t i = 0; i < cmd->argc; i++) {
        free(cmd->argv[i]);
    }
    free(cmd->argv);
    free(cmd->redir_in);
    free(cmd->redir_out);
    free(cmd->redir_err);
}

static void free_pipeline(Pipeline *pl) {
    for (size_t i = 0; i < pl->count; i++) {
        free_command(&pl->cmds[i]);
    }
    free(pl->cmds);
}

static int is_chain_token(TokenType tt) {
    return tt == TOK_AND || tt == TOK_OR || tt == TOK_SEMI || tt == TOK_BG;
}

int shell_parse(const TokenList *tokens, CommandSequence *seq) {
    if (tokens == NULL || seq == NULL) {
        return -1;
    }
    memset(seq, 0, sizeof(*seq));
    if (tokens->count == 0U) {
        return 0;
    }

    size_t seq_cap = 0U;
    size_t idx = 0U;
    while (idx < tokens->count) {
        Pipeline pl;
        memset(&pl, 0, sizeof(pl));
        size_t pl_cap = 0U;

        for (;;) {
            Command cmd;
            memset(&cmd, 0, sizeof(cmd));

            while (idx < tokens->count) {
                const Token *t = &tokens->items[idx];
                if (t->type == TOK_PIPE || is_chain_token(t->type)) {
                    break;
                }
                if (t->type == TOK_WORD) {
                    if (append_arg(&cmd, t->text) != 0) {
                        free_command(&cmd);
                        free_pipeline(&pl);
                        shell_free_sequence(seq);
                        return -1;
                    }
                    idx++;
                } else if (t->type == TOK_REDIR_ERR_TO_OUT) {
                    free(cmd.redir_err);
                    cmd.redir_err = NULL;
                    cmd.append_err = 0;
                    cmd.err_to_out = 1;
                    idx++;
                } else {
                    if (idx + 1U >= tokens->count || tokens->items[idx + 1U].type != TOK_WORD) {
                        free_command(&cmd);
                        free_pipeline(&pl);
                        shell_free_sequence(seq);
                        return -1;
                    }
                    const char *target = tokens->items[idx + 1U].text;
                    char *dup = strdup(target);
                    if (dup == NULL) {
                        free_command(&cmd);
                        free_pipeline(&pl);
                        shell_free_sequence(seq);
                        return -1;
                    }
                    if (t->type == TOK_REDIR_IN) {
                        free(cmd.redir_in);
                        cmd.redir_in = dup;
                    } else if (t->type == TOK_REDIR_OUT || t->type == TOK_REDIR_APPEND) {
                        free(cmd.redir_out);
                        cmd.redir_out = dup;
                        cmd.append_out = (t->type == TOK_REDIR_APPEND);
                    } else {
                        free(cmd.redir_err);
                        cmd.redir_err = dup;
                        cmd.append_err = (t->type == TOK_REDIR_ERR_APPEND);
                        cmd.err_to_out = 0;
                    }
                    idx += 2U;
                }
            }

            if (cmd.argc == 0U) {
                free_command(&cmd);
                free_pipeline(&pl);
                shell_free_sequence(seq);
                return -1;
            }

            if (pl.count == pl_cap) {
                size_t nc = (pl_cap == 0U) ? 4U : (pl_cap * 2U);
                Command *grown = (Command *)realloc(pl.cmds, nc * sizeof(Command));
                if (grown == NULL) {
                    free_command(&cmd);
                    free_pipeline(&pl);
                    shell_free_sequence(seq);
                    return -1;
                }
                pl.cmds = grown;
                pl_cap = nc;
            }
            pl.cmds[pl.count++] = cmd;

            if (idx < tokens->count && tokens->items[idx].type == TOK_PIPE) {
                idx++;
                if (idx >= tokens->count) {
                    free_pipeline(&pl);
                    shell_free_sequence(seq);
                    return -1;
                }
                continue;
            }
            break;
        }

        ChainOp next_op = COND_NONE;
        if (idx < tokens->count) {
            TokenType tt = tokens->items[idx].type;
            if (tt == TOK_AND) {
                next_op = COND_AND;
            } else if (tt == TOK_OR) {
                next_op = COND_OR;
            } else if (tt == TOK_SEMI) {
                next_op = COND_SEMI;
            } else if (tt == TOK_BG) {
                next_op = COND_BG;
                pl.background = 1;
            }
            idx++;
            if ((next_op == COND_AND || next_op == COND_OR) && idx >= tokens->count) {
                free_pipeline(&pl);
                shell_free_sequence(seq);
                return -1;
            }
        }

        if (seq->count == seq_cap) {
            size_t nc = (seq_cap == 0U) ? 4U : (seq_cap * 2U);
            Pipeline *pg = (Pipeline *)realloc(seq->pipelines, nc * sizeof(Pipeline));
            if (pg == NULL) {
                free_pipeline(&pl);
                shell_free_sequence(seq);
                return -1;
            }
            seq->pipelines = pg;
            ChainOp *og = (ChainOp *)realloc(seq->ops, nc * sizeof(ChainOp));
            if (og == NULL) {
                free_pipeline(&pl);
                shell_free_sequence(seq);
                return -1;
            }
            seq->ops = og;
            seq_cap = nc;
        }
        seq->pipelines[seq->count] = pl;
        seq->ops[seq->count] = next_op;
        seq->count++;
    }
    return 0;
}

void shell_free_sequence(CommandSequence *seq) {
    if (seq == NULL) {
        return;
    }
    for (size_t i = 0; i < seq->count; i++) {
        free_pipeline(&seq->pipelines[i]);
    }
    free(seq->pipelines);
    free(seq->ops);
    seq->pipelines = NULL;
    seq->ops = NULL;
    seq->count = 0U;
}
