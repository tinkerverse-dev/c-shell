#include "shell.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    ShellState state = {0, 0, 0};
    if (argc >= 3 && strcmp(argv[1], "-c") == 0) {
        return shell_eval_line(&state, argv[2]);
    }

    char line[4096];
    while (!state.should_exit) {
        printf("csh> ");
        fflush(stdout);
        if (fgets(line, sizeof(line), stdin) == NULL) {
            break;
        }
        shell_eval_line(&state, line);
    }
    return state.exit_code;
}
