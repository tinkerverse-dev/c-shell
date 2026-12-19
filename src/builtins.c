#define _POSIX_C_SOURCE 200809L

#include "shell.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int is_valid_ident(const char *s, size_t len) {
    if (s == NULL || len == 0U || (!isalpha((unsigned char)s[0]) && s[0] != '_')) {
        return 0;
    }
    for (size_t i = 1U; i < len; i++) {
        if (!isalnum((unsigned char)s[i]) && s[i] != '_') {
            return 0;
        }
    }
    return 1;
}

static int decode_wait_status(int status) {
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return 128 + WTERMSIG(status);
    }
    return 1;
}

static int is_executable_file(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0 || S_ISDIR(st.st_mode)) {
        return 0;
    }
    return access(path, X_OK) == 0;
}

static pid_t waitpid_retry(pid_t pid, int *status, int options) {
    pid_t r;
    do {
        r = waitpid(pid, status, options);
    } while (r < 0 && errno == EINTR);
    return r;
}

int shell_is_builtin(const char *name) {
    if (name == NULL) {
        return 0;
    }
    return strcmp(name, "cd") == 0 || strcmp(name, "pwd") == 0 || strcmp(name, "export") == 0
        || strcmp(name, "unset") == 0 || strcmp(name, "type") == 0 || strcmp(name, "which") == 0
        || strcmp(name, "jobs") == 0 || strcmp(name, "wait") == 0 || strcmp(name, "exit") == 0;
}

char *shell_find_in_path(const char *name) {
    if (name == NULL || name[0] == '\0') {
        return NULL;
    }
    if (strchr(name, '/') != NULL) {
        return is_executable_file(name) ? strdup(name) : NULL;
    }
    const char *path_env = getenv("PATH");
    if (path_env == NULL) {
        return NULL;
    }
    const char *cur = path_env;
    while (cur != NULL) {
        const char *colon = strchr(cur, ':');
        size_t dir_len = (colon != NULL) ? (size_t)(colon - cur) : strlen(cur);
        const char *dir = (dir_len == 0U) ? "." : cur;
        size_t actual_len = (dir_len == 0U) ? 1U : dir_len;
        size_t need = actual_len + strlen(name) + 2U;
        char *candidate = (char *)malloc(need);
        if (candidate == NULL) {
            break;
        }
        memcpy(candidate, dir, actual_len);
        candidate[actual_len] = '/';
        strcpy(candidate + actual_len + 1U, name);
        if (is_executable_file(candidate)) {
            return candidate;
        }
        free(candidate);
        cur = (colon != NULL) ? (colon + 1) : NULL;
    }
    return NULL;
}

static int builtin_wait(ShellState *state, const Command *cmd) {
    if (cmd->argc == 1U) {
        int last_rc = 0;
        for (size_t i = 0U; i < SHELL_MAX_JOBS; i++) {
            if (state->jobs[i].active) {
                if (state->jobs[i].done) {
                    last_rc = state->jobs[i].exit_status;
                } else {
                    int st = 0;
                    pid_t r = waitpid_retry(state->jobs[i].pid, &st, 0);
                    if (r > 0) {
                        last_rc = decode_wait_status(st);
                    }
                }
                state->jobs[i].active = 0;
                state->jobs[i].done = 0;
            }
        }
        return last_rc;
    }

    int last_rc = 0;
    for (size_t a = 1U; a < cmd->argc; a++) {
        const char *arg = cmd->argv[a];
        pid_t target_pid = -1;
        int matched_slot = -1;

        if (arg[0] == '%') {
            char *endp = NULL;
            long jid = strtol(arg + 1, &endp, 10);
            if (endp == arg + 1 || *endp != '\0' || jid <= 0) {
                return 127;
            }
            for (size_t i = 0U; i < SHELL_MAX_JOBS; i++) {
                if (state->jobs[i].active && state->jobs[i].id == (int)jid) {
                    target_pid = state->jobs[i].pid;
                    matched_slot = (int)i;
                    break;
                }
            }
            if (matched_slot < 0) {
                return 127;
            }
        } else {
            char *endp = NULL;
            long pidv = strtol(arg, &endp, 10);
            if (endp == arg || *endp != '\0' || pidv <= 0) {
                return 127;
            }
            target_pid = (pid_t)pidv;
            for (size_t i = 0U; i < SHELL_MAX_JOBS; i++) {
                if (state->jobs[i].active && state->jobs[i].pid == target_pid) {
                    matched_slot = (int)i;
                    break;
                }
            }
        }

        if (matched_slot >= 0 && state->jobs[matched_slot].done) {
            last_rc = state->jobs[matched_slot].exit_status;
            state->jobs[matched_slot].active = 0;
            state->jobs[matched_slot].done = 0;
            continue;
        }

        int st = 0;
        pid_t r = waitpid_retry(target_pid, &st, 0);
        if (matched_slot >= 0) {
            state->jobs[matched_slot].active = 0;
            state->jobs[matched_slot].done = 0;
        }
        if (r < 0) {
            last_rc = 127;
        } else {
            last_rc = decode_wait_status(st);
        }
    }
    return last_rc;
}

int shell_run_builtin(ShellState *state, const Command *cmd) {
    const char *name = cmd->argv[0];
    if (strcmp(name, "cd") == 0) {
        char old_cwd[4096];
        int has_old = (getcwd(old_cwd, sizeof(old_cwd)) != NULL);
        const char *target = NULL;
        int print_dir = 0;

        if (cmd->argc <= 1U) {
            target = getenv("HOME");
        } else if (strcmp(cmd->argv[1], "-") == 0) {
            target = getenv("OLDPWD");
            print_dir = 1;
        } else {
            target = cmd->argv[1];
        }
        if (target == NULL || chdir(target) != 0) {
            perror("cd");
            return 1;
        }
        if (has_old) {
            setenv("OLDPWD", old_cwd, 1);
        }
        char new_cwd[4096];
        if (getcwd(new_cwd, sizeof(new_cwd)) != NULL) {
            setenv("PWD", new_cwd, 1);
            if (print_dir) {
                printf("%s\n", new_cwd);
                fflush(stdout);
            }
        }
        return 0;
    }
    if (strcmp(name, "pwd") == 0) {
        char buf[4096];
        if (getcwd(buf, sizeof(buf)) == NULL) {
            perror("pwd");
            return 1;
        }
        printf("%s\n", buf);
        fflush(stdout);
        return 0;
    }
    if (strcmp(name, "export") == 0) {
        if (cmd->argc < 2U) {
            return 0;
        }
        int rc = 0;
        for (size_t i = 1U; i < cmd->argc; i++) {
            const char *eq = strchr(cmd->argv[i], '=');
            size_t klen = (eq != NULL) ? (size_t)(eq - cmd->argv[i]) : strlen(cmd->argv[i]);
            if (!is_valid_ident(cmd->argv[i], klen)) {
                fprintf(stderr, "export: invalid identifier '%s'\n", cmd->argv[i]);
                rc = 1;
                continue;
            }
            if (eq != NULL) {
                char *key = (char *)malloc(klen + 1U);
                if (key == NULL) {
                    return 1;
                }
                memcpy(key, cmd->argv[i], klen);
                key[klen] = '\0';
                setenv(key, eq + 1, 1);
                free(key);
            }
        }
        return rc;
    }
    if (strcmp(name, "unset") == 0) {
        int rc = 0;
        for (size_t i = 1U; i < cmd->argc; i++) {
            if (!is_valid_ident(cmd->argv[i], strlen(cmd->argv[i]))) {
                fprintf(stderr, "unset: invalid identifier '%s'\n", cmd->argv[i]);
                rc = 1;
                continue;
            }
            unsetenv(cmd->argv[i]);
        }
        return rc;
    }
    if (strcmp(name, "jobs") == 0) {
        shell_reap_jobs(state);
        for (size_t i = 0U; i < SHELL_MAX_JOBS; i++) {
            if (state->jobs[i].active) {
                printf("[%d] %ld %s %s\n",
                       state->jobs[i].id, (long)state->jobs[i].pid,
                       state->jobs[i].done ? "done" : "running", state->jobs[i].cmd);
            }
        }
        fflush(stdout);
        return 0;
    }
    if (strcmp(name, "wait") == 0) {
        return builtin_wait(state, cmd);
    }
    if (strcmp(name, "type") == 0) {
        if (cmd->argc < 2U) {
            return 1;
        }
        if (shell_is_builtin(cmd->argv[1])) {
            printf("%s is a shell builtin\n", cmd->argv[1]);
            fflush(stdout);
            return 0;
        }
        char *resolved = shell_find_in_path(cmd->argv[1]);
        if (resolved != NULL) {
            printf("%s is %s\n", cmd->argv[1], resolved);
            fflush(stdout);
            free(resolved);
            return 0;
        }
        return 1;
    }
    if (strcmp(name, "which") == 0) {
        if (cmd->argc < 2U) {
            return 1;
        }
        char *resolved = shell_find_in_path(cmd->argv[1]);
        if (resolved != NULL) {
            printf("%s\n", resolved);
            fflush(stdout);
            free(resolved);
            return 0;
        }
        return 1;
    }
    if (strcmp(name, "exit") == 0) {
        int code = state->last_status & 0xFF;
        if (cmd->argc > 1U) {
            errno = 0;
            char *endp = NULL;
            long val = strtol(cmd->argv[1], &endp, 10);
            if (errno != 0 || endp == cmd->argv[1] || *endp != '\0') {
                fprintf(stderr, "exit: numeric argument required: %s\n", cmd->argv[1]);
                return 2;
            }
            code = (int)(val & 0xFFL);
        }
        state->should_exit = 1;
        state->exit_code = code;
        return code;
    }
    return 127;
}
