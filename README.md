# c-shell

A POSIX shell implemented in C11 using `fork()`, `execvp()`, `pipe()`, `dup2()`, `open()`, and `waitpid()`. It tokenizes quoted and escaped arguments, expands `$ENV` and `$?`, builds AST sequences for pipelines and conditional operators (`&&`, `||`, `;`), redirects standard input and output streams (`<`, `>`, `>>`), and provides core shell builtins.

## Features

- Lexer with single-quote, double-quote, backslash escape, and `$VAR` / `$?` expansion
- Multi-stage command pipelines (`cmd1 | cmd2 | cmd3`)
- Redirections (`< file`, `> file`, `>> file`)
- Conditional chaining (`&&`, `||`, `;`)
- Builtin commands: `cd`, `pwd`, `export`, `type`, `which`, `exit`

## Build and Test

```sh
make all
make test
make sanitize
make clean
```

## License

MIT
