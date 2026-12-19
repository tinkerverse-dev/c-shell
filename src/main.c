#define _POSIX_C_SOURCE 200809L

#include "shell.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    ShellState state;
    if (argc >= 3 && strcmp(argv[1], "-c") == 0) {
        shell_init(&state, 0);
        shell_setup_signals(0);
        return shell_eval_line(&state, argv[2]);
    }

    int interactive = isatty(STDIN_FILENO);
    shell_init(&state, interactive);
    shell_setup_signals(interactive);

    char line[4096];
    while (!state.should_exit) {
        if (interactive) {
            printf("csh> ");
            fflush(stdout);
        }
        if (fgets(line, sizeof(line), stdin) == NULL) {
            break;
        }
        shell_eval_line(&state, line);
    }
    return state.should_exit ? state.exit_code : state.last_status;
}
