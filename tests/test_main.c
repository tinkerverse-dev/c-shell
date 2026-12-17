#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L

#include "shell.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void test_quotes_and_var_expansion(void) {
    ShellState st = {42, 0, 0};
    setenv("SHELL_TEST_VAR", "tinker", 1);

    TokenList tl;
    assert(shell_tokenize("echo \"hi $SHELL_TEST_VAR $?\" 'literal $SHELL_TEST_VAR' a\\ b", st.last_status, &tl) == 0);
    assert(tl.count == 4U);
    assert(strcmp(tl.items[0].text, "echo") == 0);
    assert(strcmp(tl.items[1].text, "hi tinker 42") == 0);
    assert(strcmp(tl.items[2].text, "literal $SHELL_TEST_VAR") == 0);
    assert(strcmp(tl.items[3].text, "a b") == 0);
    shell_free_tokens(&tl);
}

static void test_pipelines_redirection_and_conditionals(void) {
    char tmpdir[] = "/tmp/c_shell_test_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    char orig_cwd[4096];
    assert(getcwd(orig_cwd, sizeof(orig_cwd)) != NULL);

    ShellState st = {0, 0, 0};
    char cmd_buf[4096];
    snprintf(cmd_buf, sizeof(cmd_buf), "cd %s && export WAVE_KEY=ok", tmpdir);
    assert(shell_eval_line(&st, cmd_buf) == 0);
    assert(strcmp(getenv("WAVE_KEY"), "ok") == 0);

    assert(shell_eval_line(&st, "printf 'alpha\\nbeta\\nalpaca\\n' > data.txt") == 0);
    assert(shell_eval_line(&st, "printf 'alpine\\n' >> data.txt") == 0);
    assert(shell_eval_line(&st, "cat < data.txt | grep alp | wc -l > count.txt") == 0);

    FILE *f = fopen("count.txt", "r");
    assert(f != NULL);
    int lines = 0;
    assert(fscanf(f, "%d", &lines) == 1);
    fclose(f);
    assert(lines == 3);

    assert(shell_eval_line(&st, "false && printf skip > short.txt || printf fallback > short.txt") == 0);
    FILE *fs = fopen("short.txt", "r");
    assert(fs != NULL);
    char sbuf[32] = {0};
    assert(fgets(sbuf, sizeof(sbuf), fs) != NULL);
    fclose(fs);
    assert(strcmp(sbuf, "fallback") == 0);

    assert(shell_eval_line(&st, "type cd > builtin.txt && which sh > path.txt") == 0);
    FILE *fb = fopen("builtin.txt", "r");
    assert(fb != NULL);
    char bbuf[128] = {0};
    assert(fgets(bbuf, sizeof(bbuf), fb) != NULL);
    fclose(fb);
    assert(strstr(bbuf, "shell builtin") != NULL);

    assert(chdir(orig_cwd) == 0);
    unlink("/tmp/c_shell_test_dummy");
    char rm_cmd[4096];
    snprintf(rm_cmd, sizeof(rm_cmd), "%s/data.txt", tmpdir);
    unlink(rm_cmd);
    snprintf(rm_cmd, sizeof(rm_cmd), "%s/count.txt", tmpdir);
    unlink(rm_cmd);
    snprintf(rm_cmd, sizeof(rm_cmd), "%s/short.txt", tmpdir);
    unlink(rm_cmd);
    snprintf(rm_cmd, sizeof(rm_cmd), "%s/builtin.txt", tmpdir);
    unlink(rm_cmd);
    snprintf(rm_cmd, sizeof(rm_cmd), "%s/path.txt", tmpdir);
    unlink(rm_cmd);
    rmdir(tmpdir);
}

int main(void) {
    test_quotes_and_var_expansion();
    test_pipelines_redirection_and_conditionals();
    printf("c-shell: 2/2 test suites passed\n");
    return 0;
}
