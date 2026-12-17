#define _POSIX_C_SOURCE 200809L

#include "shell.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int shell_is_builtin(const char *name) {
    if (name == NULL) {
        return 0;
    }
    return strcmp(name, "cd") == 0 || strcmp(name, "pwd") == 0 || strcmp(name, "export") == 0
        || strcmp(name, "type") == 0 || strcmp(name, "which") == 0 || strcmp(name, "exit") == 0;
}

char *shell_find_in_path(const char *name) {
    if (name == NULL || name[0] == '\0') {
        return NULL;
    }
    if (strchr(name, '/') != NULL) {
        return (access(name, X_OK) == 0) ? strdup(name) : NULL;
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
        if (access(candidate, X_OK) == 0) {
            return candidate;
        }
        free(candidate);
        cur = (colon != NULL) ? (colon + 1) : NULL;
    }
    return NULL;
}

int shell_run_builtin(ShellState *state, const Command *cmd) {
    const char *name = cmd->argv[0];
    if (strcmp(name, "cd") == 0) {
        const char *target = (cmd->argc > 1U) ? cmd->argv[1] : getenv("HOME");
        if (target == NULL || chdir(target) != 0) {
            perror("cd");
            return 1;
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
        for (size_t i = 1; i < cmd->argc; i++) {
            const char *eq = strchr(cmd->argv[i], '=');
            if (eq != NULL) {
                size_t klen = (size_t)(eq - cmd->argv[i]);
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
        return 0;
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
        state->should_exit = 1;
        state->exit_code = (cmd->argc > 1U) ? atoi(cmd->argv[1]) : state->last_status;
        return state->exit_code;
    }
    return 127;
}
