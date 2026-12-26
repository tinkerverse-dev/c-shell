# c-shell

[![CI](https://github.com/tinkerverse-dev/c-shell/actions/workflows/ci.yml/badge.svg)](https://github.com/tinkerverse-dev/c-shell/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

A POSIX shell implemented in C11 using `fork()`, `execvp()`, `pipe()`, `dup2()`, `open()`, `waitpid()`, and `sigaction()`. It tokenizes quoted and escaped input, expands `$VAR`, `${VAR}`, and `$?`, parses command sequences and multi-stage pipelines into an AST, applies input/output/stderr redirections, manages background jobs, and implements core shell builtins.

## Execution Pipeline

```text
  input line
      |
      v
  +------------------+     +-------------------+     +-----------------------+
  | src/lexer.c      | --> | src/parser.c      | --> | src/executor.c        |
  | quotes, escapes, |     | CommandSequence   |     | pipe / fork / dup2    |
  | $VAR, ${VAR}, $? |     | Pipeline / redirs |     | waitpid / job reaping |
  +------------------+     +-------------------+     +-----------+-----------+
                                                                 |
                                                                 v
                                                     +-----------------------+
                                                     | src/builtins.c        |
                                                     | cd, pwd, export,      |
                                                     | unset, jobs, wait,    |
                                                     | type, which, exit     |
                                                     +-----------------------+
```

## Supported Syntax and Builtins

| Category | Features |
| --- | --- |
| Quoting & Escapes | Single quotes `'...'`, double quotes `"..."` (POSIX 2.2.3 backslash rules for `$`, `` ` ``, `"`, `\`, newline), unquoted `\x` escapes, `#` comments |
| Expansion | `$VAR`, `${VAR}`, `$?`, `${?}` |
| Pipelines & Chaining | Multi-stage pipelines (`cmd1 \| cmd2 \| cmd3`), logical `&&` and `\|\|`, sequential `;`, background `&` |
| Redirections | `< file`, `> file`, `>> file`, `2> file`, `2>> file`, `2>&1` |
| Exit Status | Last pipeline command status, `127` for command not found (`ENOENT`), `126` for non-executable (`EACCES`/`EISDIR`), `128 + sig` for signaled children |
| Builtins | `cd` (including `cd -`, `PWD`/`OLDPWD`), `pwd`, `export`, `unset`, `type`, `which`, `jobs`, `wait` (`wait`, `wait <pid>`, `wait %<id>`), `exit` |

## Example Session

```sh
./build/c_shell -c "printf 'alpha\nbeta\nalpaca\n' | grep alp | wc -l"
# 2

./build/c_shell -c "export GREETING=hello && printf '%s %s\n' \"\${GREETING}\" world"
# hello world
```

## Build and Test

```sh
make all
make test
make sanitize
make clean
```

`make test` runs 6 test suites covering lexer quoting/expansion, parser AST and malformed operator rejection, builtins, multi-stage pipelines and stderr redirections, exit codes and `SIGINT` handling, and background jobs (`&`, `jobs`, `wait`). `make sanitize` compiles and runs all suites under AddressSanitizer and UndefinedBehaviorSanitizer.

## Design Trade-Offs and Scope

- Single-slot redirection fields per command: each command records one input path, one stdout path, and one stderr target (`2>`/`2>>`/`2>&1`) rather than an arbitrary file-descriptor redirect table.
- Lightweight background job table (`SHELL_MAX_JOBS = 32`): tracks background PIDs, supports `jobs` and `wait`, and reaps completed children with `WNOHANG`; interactive TTY process-group job control (`tcsetpgrp`, `SIGTSTP`, `fg`/`bg`) is intentionally omitted.
- No subshells `( ... )`, command substitution `$(...)`, heredocs `<<`, or pathname globbing (`*`, `?`).

## References

- Stephen Brennan, *Write a Shell in C*
- POSIX.1-2008 Shell Command Language (Section 2)

## License

MIT
