#define _POSIX_C_SOURCE 200809L

#include "shell.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

void shell_init(ShellState *state, int interactive) {
    if (state == NULL) {
        return;
    }
    memset(state, 0, sizeof(*state));
    state->interactive = interactive;
    state->next_job_id = 1;
}

void shell_setup_signals(int interactive) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = interactive ? SIG_IGN : SIG_DFL;
    (void)sigaction(SIGINT, &sa, NULL);
}

static void reset_child_signals(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = SIG_DFL;
    (void)sigaction(SIGINT, &sa, NULL);
    (void)sigaction(SIGPIPE, &sa, NULL);
}

static int decode_status(int status) {
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return 128 + WTERMSIG(status);
    }
    return 1;
}

static pid_t waitpid_retry(pid_t pid, int *status, int options) {
    pid_t r;
    do {
        r = waitpid(pid, status, options);
    } while (r < 0 && errno == EINTR);
    return r;
}

void shell_reap_jobs(ShellState *state) {
    if (state == NULL) {
        return;
    }
    for (size_t i = 0U; i < SHELL_MAX_JOBS; i++) {
        if (state->jobs[i].active && !state->jobs[i].done) {
            int st = 0;
            pid_t r = waitpid(state->jobs[i].pid, &st, WNOHANG);
            if (r == state->jobs[i].pid) {
                state->jobs[i].done = 1;
                state->jobs[i].exit_status = decode_status(st);
            } else if (r < 0 && errno == ECHILD) {
                state->jobs[i].active = 0;
                state->jobs[i].done = 0;
            }
        }
    }
}

static void register_job(ShellState *state, pid_t pid, const char *cmd_name) {
    if (state == NULL || pid <= 0) {
        return;
    }
    int slot = -1;
    for (size_t i = 0U; i < SHELL_MAX_JOBS; i++) {
        if (!state->jobs[i].active) {
            slot = (int)i;
            break;
        }
    }
    if (slot < 0) {
        for (size_t i = 0U; i < SHELL_MAX_JOBS; i++) {
            if (state->jobs[i].done) {
                slot = (int)i;
                break;
            }
        }
    }
    if (slot >= 0) {
        state->jobs[slot].id = state->next_job_id++;
        state->jobs[slot].pid = pid;
        state->jobs[slot].active = 1;
        state->jobs[slot].done = 0;
        state->jobs[slot].exit_status = 0;
        snprintf(state->jobs[slot].cmd, sizeof(state->jobs[slot].cmd), "%s",
                 cmd_name != NULL ? cmd_name : "job");
    }
}

static int apply_redirections(const Command *cmd) {
    if (cmd->redir_err != NULL) {
        int flags = O_WRONLY | O_CREAT | (cmd->append_err ? O_APPEND : O_TRUNC);
        int fd = open(cmd->redir_err, flags, 0644);
        if (fd < 0) {
            perror(cmd->redir_err);
            return -1;
        }
        dup2(fd, STDERR_FILENO);
        close(fd);
    }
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
    if (cmd->redir_err == NULL && cmd->err_to_out) {
        dup2(STDOUT_FILENO, STDERR_FILENO);
    }
    return 0;
}

static int run_single_builtin_with_redir(ShellState *state, const Command *cmd) {
    int saved_in = -1;
    int saved_out = -1;
    int saved_err = -1;
    if (cmd->redir_in != NULL) {
        saved_in = dup(STDIN_FILENO);
    }
    if (cmd->redir_out != NULL) {
        saved_out = dup(STDOUT_FILENO);
    }
    if (cmd->redir_err != NULL || cmd->err_to_out) {
        saved_err = dup(STDERR_FILENO);
    }

    int rc = 1;
    if (apply_redirections(cmd) == 0) {
        rc = shell_run_builtin(state, cmd);
    }
    fflush(stdout);
    fflush(stderr);

    if (saved_in >= 0) {
        dup2(saved_in, STDIN_FILENO);
        close(saved_in);
    }
    if (saved_out >= 0) {
        dup2(saved_out, STDOUT_FILENO);
        close(saved_out);
    }
    if (saved_err >= 0) {
        dup2(saved_err, STDERR_FILENO);
        close(saved_err);
    }
    return rc;
}

static int run_pipeline(ShellState *state, const Pipeline *pl) {
    if (!pl->background && pl->count == 1U && shell_is_builtin(pl->cmds[0].argv[0])) {
        return run_single_builtin_with_redir(state, &pl->cmds[0]);
    }

    pid_t *pids = (pid_t *)calloc(pl->count, sizeof(pid_t));
    if (pids == NULL) {
        return 1;
    }

    fflush(stdout);
    fflush(stderr);

    int prev_read = -1;
    size_t started = 0U;
    for (size_t i = 0; i < pl->count; i++) {
        int pipefd[2] = {-1, -1};
        if (i + 1U < pl->count) {
            if (pipe(pipefd) != 0) {
                perror("pipe");
                if (prev_read >= 0) {
                    close(prev_read);
                }
                for (size_t k = 0; k < started; k++) {
                    (void)waitpid(pids[k], NULL, 0);
                }
                free(pids);
                return 1;
            }
        }

        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            if (prev_read >= 0) {
                close(prev_read);
            }
            if (pipefd[0] >= 0) {
                close(pipefd[0]);
            }
            if (pipefd[1] >= 0) {
                close(pipefd[1]);
            }
            for (size_t k = 0; k < started; k++) {
                (void)waitpid(pids[k], NULL, 0);
            }
            free(pids);
            return 1;
        }
        if (pid == 0) {
            reset_child_signals();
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
            int err = errno;
            perror(pl->cmds[i].argv[0]);
            _exit((err == EACCES || err == EISDIR) ? 126 : 127);
        }

        pids[i] = pid;
        started++;
        if (prev_read >= 0) {
            close(prev_read);
        }
        if (pipefd[1] >= 0) {
            close(pipefd[1]);
        }
        prev_read = pipefd[0];
    }

    if (pl->background) {
        for (size_t i = 0; i < pl->count; i++) {
            register_job(state, pids[i], pl->cmds[i].argv[0]);
        }
        free(pids);
        return 0;
    }

    int last_code = 0;
    for (size_t i = 0; i < pl->count; i++) {
        int status = 0;
        if (waitpid_retry(pids[i], &status, 0) > 0 && i + 1U == pl->count) {
            last_code = decode_status(status);
        }
    }
    free(pids);
    return last_code;
}

static int expand_str_slot(char **slot, int last_status) {
    if (*slot == NULL) {
        return 0;
    }
    char *expanded = shell_expand_word(*slot, last_status);
    if (expanded == NULL) {
        return -1;
    }
    free(*slot);
    *slot = expanded;
    return 0;
}

static int expand_pipeline(Pipeline *pl, int last_status) {
    for (size_t c = 0U; c < pl->count; c++) {
        Command *cmd = &pl->cmds[c];
        for (size_t a = 0U; a < cmd->argc; a++) {
            if (expand_str_slot(&cmd->argv[a], last_status) != 0) {
                return -1;
            }
        }
        if (expand_str_slot(&cmd->redir_in, last_status) != 0
            || expand_str_slot(&cmd->redir_out, last_status) != 0
            || expand_str_slot(&cmd->redir_err, last_status) != 0) {
            return -1;
        }
    }
    return 0;
}

int shell_eval_line(ShellState *state, const char *line) {
    shell_reap_jobs(state);

    TokenList tokens;
    if (shell_tokenize_raw(line, &tokens) != 0) {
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
            if (expand_pipeline(&seq.pipelines[i], state->last_status) != 0) {
                state->last_status = 2;
            } else {
                state->last_status = run_pipeline(state, &seq.pipelines[i]);
            }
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
