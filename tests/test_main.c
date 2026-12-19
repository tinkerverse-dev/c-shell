#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L

#include "shell.h"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void read_file_exact(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "r");
    assert(f != NULL);
    size_t n = fread(buf, 1U, cap - 1U, f);
    buf[n] = '\0';
    fclose(f);
}

static void test_lexer_quoting_escapes_and_expansion(void) {
    setenv("SHELL_TEST_VAR", "tinker", 1);
    unsetenv("SHELL_UNDEF_VAR");

    TokenList tl;
    assert(shell_tokenize("echo \"hi ${SHELL_TEST_VAR}_ok $?\" 'literal $SHELL_TEST_VAR' a\\ b $SHELL_UNDEF_VAR # trailing comment", 42, &tl) == 0);
    assert(tl.count == 5U);
    assert(strcmp(tl.items[0].text, "echo") == 0);
    assert(strcmp(tl.items[1].text, "hi tinker_ok 42") == 0);
    assert(strcmp(tl.items[2].text, "literal $SHELL_TEST_VAR") == 0);
    assert(strcmp(tl.items[3].text, "a b") == 0);
    assert(strcmp(tl.items[4].text, "") == 0);
    shell_free_tokens(&tl);

    /* POSIX 2.2.3 double-quote backslash rule: escape $, ", \, preserve \n literally */
    assert(shell_tokenize("\"a\\$b\" \"a\\\"b\" \"a\\\\b\" \"a\\nb\" foo#bar $", 7, &tl) == 0);
    assert(tl.count == 6U);
    assert(strcmp(tl.items[0].text, "a$b") == 0);
    assert(strcmp(tl.items[1].text, "a\"b") == 0);
    assert(strcmp(tl.items[2].text, "a\\b") == 0);
    assert(strcmp(tl.items[3].text, "a\\nb") == 0);
    assert(strcmp(tl.items[4].text, "foo#bar") == 0);
    assert(strcmp(tl.items[5].text, "$") == 0);
    shell_free_tokens(&tl);

    /* Redirection & background operators */
    assert(shell_tokenize("cmd 2> err.log 2>> err2.log 2>&1 &", 0, &tl) == 0);
    assert(tl.count == 7U);
    assert(tl.items[1].type == TOK_REDIR_ERR);
    assert(tl.items[3].type == TOK_REDIR_ERR_APPEND);
    assert(tl.items[5].type == TOK_REDIR_ERR_TO_OUT);
    assert(tl.items[6].type == TOK_BG);
    shell_free_tokens(&tl);

    /* Syntax errors: unclosed single/double quotes, unclosed brace, trailing backslash */
    assert(shell_tokenize("echo 'unterminated", 0, &tl) == -1);
    assert(shell_tokenize("echo \"unterminated", 0, &tl) == -1);
    assert(shell_tokenize("echo ${UNCLOSED", 0, &tl) == -1);
    assert(shell_tokenize("echo trail\\", 0, &tl) == -1);
}

static void test_parser_ast_and_syntax_errors(void) {
    TokenList tl;
    CommandSequence seq;

    assert(shell_tokenize("a | b > out.txt 2>&1 && c & d ;", 0, &tl) == 0);
    assert(shell_parse(&tl, &seq) == 0);
    assert(seq.count == 3U);
    assert(seq.pipelines[0].count == 2U && seq.pipelines[0].background == 0);
    assert(strcmp(seq.pipelines[0].cmds[1].redir_out, "out.txt") == 0);
    assert(seq.pipelines[0].cmds[1].err_to_out == 1);
    assert(seq.ops[0] == COND_AND);
    assert(seq.pipelines[1].background == 1 && seq.ops[1] == COND_BG);
    assert(seq.pipelines[2].count == 1U && seq.ops[2] == COND_SEMI);
    shell_free_sequence(&seq);
    shell_free_tokens(&tl);

    /* Malformed operator sequences must fail cleanly with 0 leaks */
    const char *bad_lines[] = {
        "| echo hi",
        "echo hi |",
        "echo hi &&",
        "echo hi ||",
        "echo hi >",
        "echo hi 2>",
        "< onlyredir.txt",
        "; echo hi"
    };
    for (size_t i = 0U; i < sizeof(bad_lines) / sizeof(bad_lines[0]); i++) {
        assert(shell_tokenize(bad_lines[i], 0, &tl) == 0);
        assert(shell_parse(&tl, &seq) == -1);
        shell_free_tokens(&tl);
    }
}

static void test_builtins_cd_export_unset_type_which_exit(void) {
    char tmpdir[] = "/tmp/c_shell_bi_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char orig_cwd[4096];
    assert(getcwd(orig_cwd, sizeof(orig_cwd)) != NULL);

    ShellState st;
    shell_init(&st, 0);

    char cmd[4096];
    snprintf(cmd, sizeof(cmd), "cd %s", tmpdir);
    assert(shell_eval_line(&st, cmd) == 0);

    /* cd - returns to orig_cwd */
    assert(shell_eval_line(&st, "cd - > /dev/null") == 0);
    char cur_cwd[4096];
    assert(getcwd(cur_cwd, sizeof(cur_cwd)) != NULL);
    assert(strcmp(cur_cwd, orig_cwd) == 0);

    /* export + unset + invalid identifier rejection */
    assert(shell_eval_line(&st, "export SHELL_EXPORT_KEY=hello_42") == 0);
    assert(strcmp(getenv("SHELL_EXPORT_KEY"), "hello_42") == 0);
    assert(shell_eval_line(&st, "unset SHELL_EXPORT_KEY") == 0);
    assert(getenv("SHELL_EXPORT_KEY") == NULL);
    assert(shell_eval_line(&st, "export 123BAD=x 2> /dev/null") == 1);
    assert(shell_eval_line(&st, "unset =bad 2> /dev/null") == 1);

    /* type and which */
    snprintf(cmd, sizeof(cmd), "type cd > %s/type.txt && which sh > %s/which.txt", tmpdir, tmpdir);
    assert(shell_eval_line(&st, cmd) == 0);
    char buf[256];
    snprintf(cmd, sizeof(cmd), "%s/type.txt", tmpdir);
    read_file_exact(cmd, buf, sizeof(buf));
    assert(strstr(buf, "shell builtin") != NULL);
    assert(shell_eval_line(&st, "type no_such_cmd_xyz") == 1);
    assert(shell_eval_line(&st, "which no_such_cmd_xyz") == 1);

    /* exit non-numeric rejected with 2; numeric masked modulo 256 */
    assert(shell_eval_line(&st, "exit notanumber 2> /dev/null") == 2);
    assert(st.should_exit == 0);
    assert(shell_eval_line(&st, "exit 261") == 5);
    assert(st.should_exit == 1 && st.exit_code == 5);

    snprintf(cmd, sizeof(cmd), "%s/type.txt", tmpdir);
    unlink(cmd);
    snprintf(cmd, sizeof(cmd), "%s/which.txt", tmpdir);
    unlink(cmd);
    rmdir(tmpdir);
}

static void test_pipelines_and_redirections(void) {
    char tmpdir[] = "/tmp/c_shell_pipe_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char orig_cwd[4096];
    assert(getcwd(orig_cwd, sizeof(orig_cwd)) != NULL);

    ShellState st;
    shell_init(&st, 0);
    char cmd[4096];
    snprintf(cmd, sizeof(cmd), "cd %s", tmpdir);
    assert(shell_eval_line(&st, cmd) == 0);

    assert(shell_eval_line(&st, "printf 'alpha\\nbeta\\nalpaca\\n' > data.txt") == 0);
    assert(shell_eval_line(&st, "printf 'alpine\\n' >> data.txt") == 0);
    assert(shell_eval_line(&st, "cat < data.txt | grep alp | wc -l > count.txt") == 0);

    char buf[256];
    read_file_exact("count.txt", buf, sizeof(buf));
    assert(atoi(buf) == 3);

    /* Stderr redirection 2> and 2>> and 2>&1 */
    assert(shell_eval_line(&st, "sh -c 'echo err1 >&2' 2> err.txt") == 0);
    assert(shell_eval_line(&st, "sh -c 'echo err2 >&2' 2>> err.txt") == 0);
    read_file_exact("err.txt", buf, sizeof(buf));
    assert(strstr(buf, "err1") != NULL && strstr(buf, "err2") != NULL);

    assert(shell_eval_line(&st, "sh -c 'echo out1; echo err3 >&2' > merged.txt 2>&1") == 0);
    read_file_exact("merged.txt", buf, sizeof(buf));
    assert(strstr(buf, "out1") != NULL && strstr(buf, "err3") != NULL);

    /* 2>&1 overrides an earlier 2> file on the same command */
    assert(shell_eval_line(&st, "sh -c 'echo err_over >&2' 2> err.txt 2>&1 > merged.txt") == 0);
    read_file_exact("merged.txt", buf, sizeof(buf));
    assert(strstr(buf, "err_over") != NULL);

    /* Missing input file fails cleanly with non-zero status */
    assert(shell_eval_line(&st, "cat < does_not_exist.txt 2> /dev/null") != 0);

    /* Pipeline exit status equals last stage status */
    assert(shell_eval_line(&st, "false | true") == 0);
    assert(shell_eval_line(&st, "true | false") == 1);

    assert(chdir(orig_cwd) == 0);
    const char *files[] = {"data.txt", "count.txt", "err.txt", "merged.txt"};
    for (size_t i = 0U; i < sizeof(files) / sizeof(files[0]); i++) {
        snprintf(cmd, sizeof(cmd), "%s/%s", tmpdir, files[i]);
        unlink(cmd);
    }
    rmdir(tmpdir);
}

static void test_conditionals_exit_codes_and_signals(void) {
    char tmpdir[] = "/tmp/c_shell_cond_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    ShellState st;
    shell_init(&st, 0);

    char cmd[4096];
    snprintf(cmd, sizeof(cmd), "false && printf skip > %s/short.txt || printf fallback > %s/short.txt", tmpdir, tmpdir);
    assert(shell_eval_line(&st, cmd) == 0);
    char buf[64];
    snprintf(cmd, sizeof(cmd), "%s/short.txt", tmpdir);
    read_file_exact(cmd, buf, sizeof(buf));
    assert(strcmp(buf, "fallback") == 0);

    /* Same-line deferred expansion for export/$VAR and $? across chained commands */
    snprintf(cmd, sizeof(cmd), "export CHAIN_V=live_ok; printf '%%s' \"$CHAIN_V\" > %s/status.txt", tmpdir);
    assert(shell_eval_line(&st, cmd) == 0);
    snprintf(cmd, sizeof(cmd), "%s/status.txt", tmpdir);
    read_file_exact(cmd, buf, sizeof(buf));
    assert(strcmp(buf, "live_ok") == 0);
    assert(shell_eval_line(&st, "unset CHAIN_V") == 0);

    snprintf(cmd, sizeof(cmd), "sh -c 'exit 19'; printf '%%s' \"$?\" > %s/status.txt", tmpdir);
    assert(shell_eval_line(&st, cmd) == 0);
    snprintf(cmd, sizeof(cmd), "%s/status.txt", tmpdir);
    read_file_exact(cmd, buf, sizeof(buf));
    assert(strcmp(buf, "19") == 0);

    /* Directories are not reported as executables by shell_find_in_path */
    assert(shell_find_in_path("/tmp") == NULL);

    /* 127 command not found, 126 non-executable file */
    assert(shell_eval_line(&st, "definitely_missing_bin_999 2> /dev/null") == 127);

    char noexec[256];
    snprintf(noexec, sizeof(noexec), "%s/noexec.sh", tmpdir);
    int fd = open(noexec, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    assert(fd >= 0);
    close(fd);
    snprintf(cmd, sizeof(cmd), "%s 2> /dev/null", noexec);
    assert(shell_eval_line(&st, cmd) == 126);

    /* Child terminated by SIGINT yields 128 + SIGINT (130), even when parent ignores SIGINT */
    shell_setup_signals(1);
    assert(shell_eval_line(&st, "sh -c 'kill -INT $$'") == 130);
    shell_setup_signals(0);

    unlink(noexec);
    snprintf(cmd, sizeof(cmd), "%s/short.txt", tmpdir);
    unlink(cmd);
    snprintf(cmd, sizeof(cmd), "%s/status.txt", tmpdir);
    unlink(cmd);
    rmdir(tmpdir);
}

static void test_background_jobs_and_wait(void) {
    char tmpdir[] = "/tmp/c_shell_bg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    ShellState st;
    shell_init(&st, 0);

    char cmd[4096];
    snprintf(cmd, sizeof(cmd), "sh -c 'sleep 0.1; printf bg_ok > %s/bg.txt; exit 7' &", tmpdir);
    assert(shell_eval_line(&st, cmd) == 0);

    /* Job should be registered in table before completion */
    snprintf(cmd, sizeof(cmd), "jobs > %s/jobs.txt", tmpdir);
    assert(shell_eval_line(&st, cmd) == 0);
    char jbuf[256];
    snprintf(cmd, sizeof(cmd), "%s/jobs.txt", tmpdir);
    read_file_exact(cmd, jbuf, sizeof(jbuf));
    assert(strstr(jbuf, "[1]") != NULL && strstr(jbuf, "running") != NULL);

    /* wait %1 waits for job 1 and returns its exit status (7) */
    assert(shell_eval_line(&st, "wait %1") == 7);

    char bgbuf[64];
    snprintf(cmd, sizeof(cmd), "%s/bg.txt", tmpdir);
    read_file_exact(cmd, bgbuf, sizeof(bgbuf));
    assert(strcmp(bgbuf, "bg_ok") == 0);

    /* Fast background job that completes BEFORE wait preserves its exit status across reap */
    assert(shell_eval_line(&st, "sh -c 'exit 9' &") == 0);
    assert(shell_eval_line(&st, "sleep 0.1") == 0);
    assert(shell_eval_line(&st, "wait %2") == 9);

    /* No active jobs left after wait */
    for (size_t i = 0U; i < SHELL_MAX_JOBS; i++) {
        assert(st.jobs[i].active == 0);
    }
    assert(shell_eval_line(&st, "wait %99") == 127);

    snprintf(cmd, sizeof(cmd), "%s/bg.txt", tmpdir);
    unlink(cmd);
    snprintf(cmd, sizeof(cmd), "%s/jobs.txt", tmpdir);
    unlink(cmd);
    rmdir(tmpdir);
}

int main(void) {
    test_lexer_quoting_escapes_and_expansion();
    test_parser_ast_and_syntax_errors();
    test_builtins_cd_export_unset_type_which_exit();
    test_pipelines_and_redirections();
    test_conditionals_exit_codes_and_signals();
    test_background_jobs_and_wait();
    printf("c-shell: 6/6 test suites passed\n");
    return 0;
}
