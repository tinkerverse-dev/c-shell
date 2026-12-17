#define _POSIX_C_SOURCE 200809L

#include "shell.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static int apply_redirections(const Command *cmd) {
    if (cmd->redir_in != NULL) {
        int fd = open(cmd->redir_in, O_RDONLY);
        if (fd < 0) {
            perror(cmd->redir_in);
            return -1;
        }
        dup2(fd, STDIN_FILENO);
        close(fd);
    }
    if (cmd->redir_out != NULL) {
        int flags = O_WRONLY | O_CREAT | (cmd->append_out ? O_APPEND : O_TRUNC);
        int fd = open(cmd->redir_out, flags, 0644);
        if (fd < 0) {
            perror(cmd->redir_out);
            return -1;
        }
        dup2(fd, STDOUT_FILENO);
        close(fd);
    }
    return 0;
}

static int run_single_builtin_with_redir(ShellState *state, const Command *cmd) {
    int saved_in = -1;
    int saved_out = -1;
    if (cmd->redir_in != NULL) {
        saved_in = dup(STDIN_FILENO);
    }
    if (cmd->redir_out != NULL) {
        saved_out = dup(STDOUT_FILENO);
    }

    int rc = 1;
    if (apply_redirections(cmd) == 0) {
        rc = shell_run_builtin(state, cmd);
    }

    if (saved_in >= 0) {
        dup2(saved_in, STDIN_FILENO);
        close(saved_in);
    }
    if (saved_out >= 0) {
        dup2(saved_out, STDOUT_FILENO);
        close(saved_out);
    }
    return rc;
}

static int run_pipeline(ShellState *state, const Pipeline *pl) {
    if (pl->count == 1U && shell_is_builtin(pl->cmds[0].argv[0])) {
        return run_single_builtin_with_redir(state, &pl->cmds[0]);
    }

    pid_t *pids = (pid_t *)calloc(pl->count, sizeof(pid_t));
    if (pids == NULL) {
        return 1;
    }

    int prev_read = -1;
    for (size_t i = 0; i < pl->count; i++) {
        int pipefd[2] = {-1, -1};
        if (i + 1U < pl->count) {
            if (pipe(pipefd) != 0) {
                perror("pipe");
                free(pids);
                return 1;
            }
        }

        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            free(pids);
            return 1;
        }
        if (pid == 0) {
            if (prev_read >= 0) {
                dup2(prev_read, STDIN_FILENO);
                close(prev_read);
            }
            if (pipefd[1] >= 0) {
                close(pipefd[0]);
                dup2(pipefd[1], STDOUT_FILENO);
                close(pipefd[1]);
            }
            if (apply_redirections(&pl->cmds[i]) != 0) {
                _exit(1);
            }
            if (shell_is_builtin(pl->cmds[i].argv[0])) {
                int brc = shell_run_builtin(state, &pl->cmds[i]);
                _exit(brc);
            }
            execvp(pl->cmds[i].argv[0], pl->cmds[i].argv);
            perror(pl->cmds[i].argv[0]);
            _exit(127);
        }

        pids[i] = pid;
        if (prev_read >= 0) {
            close(prev_read);
        }
        if (pipefd[1] >= 0) {
            close(pipefd[1]);
        }
        prev_read = pipefd[0];
    }

    int last_code = 0;
    for (size_t i = 0; i < pl->count; i++) {
        int status = 0;
        if (waitpid(pids[i], &status, 0) > 0 && i + 1U == pl->count) {
            if (WIFEXITED(status)) {
                last_code = WEXITSTATUS(status);
            } else if (WIFSIGNALED(status)) {
                last_code = 128 + WTERMSIG(status);
            }
        }
    }
    free(pids);
    return last_code;
}

int shell_eval_line(ShellState *state, const char *line) {
    TokenList tokens;
    if (shell_tokenize(line, state->last_status, &tokens) != 0) {
        state->last_status = 2;
        return 2;
    }
    if (tokens.count == 0U) {
        shell_free_tokens(&tokens);
        return state->last_status;
    }

    CommandSequence seq;
    if (shell_parse(&tokens, &seq) != 0) {
        shell_free_tokens(&tokens);
        state->last_status = 2;
        return 2;
    }
    shell_free_tokens(&tokens);

    int should_run = 1;
    for (size_t i = 0; i < seq.count; i++) {
        if (should_run) {
            state->last_status = run_pipeline(state, &seq.pipelines[i]);
        }
        if (state->should_exit) {
            break;
        }
        ChainOp op = seq.ops[i];
        if (op == COND_AND) {
            should_run = (state->last_status == 0);
        } else if (op == COND_OR) {
            should_run = (state->last_status != 0);
        } else {
            should_run = 1;
        }
    }

    shell_free_sequence(&seq);
    return state->last_status;
}
