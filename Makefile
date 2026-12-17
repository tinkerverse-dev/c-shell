CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O2 -Iinclude
SAN_CFLAGS ?= -std=c11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -Iinclude

CORE_SRCS = src/lexer.c src/parser.c src/executor.c src/builtins.c
BIN_SRCS = $(CORE_SRCS) src/main.c
TEST_SRCS = $(CORE_SRCS) tests/test_main.c

.PHONY: all test sanitize clean

all: build/c_shell

build/c_shell: $(BIN_SRCS) include/shell.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(BIN_SRCS) -o build/c_shell

test: $(TEST_SRCS) include/shell.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(TEST_SRCS) -o build/test_shell
	./build/test_shell

sanitize: $(TEST_SRCS) include/shell.h
	@mkdir -p build
	$(CC) $(SAN_CFLAGS) $(TEST_SRCS) -o build/test_shell_san
	./build/test_shell_san

clean:
	rm -rf build *.o *.dSYM
