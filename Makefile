CC       ?= cc
TARGET   := ipp
TEST_BIN := test_ipp

CORE_SRCS := src/term.c src/theme.c src/syntax.c src/buffer.c src/cursor.c src/layout.c src/finder.c src/modal.c src/render.c
APP_SRCS  := src/main.c $(CORE_SRCS)
TEST_SRCS := tests/test_ipp.c $(CORE_SRCS)
HDRS      := src/term.h src/theme.h src/syntax.h src/buffer.h src/cursor.h src/layout.h src/finder.h src/modal.h src/render.h

BASE_CFLAGS := -std=c11 -O2 -ffunction-sections -fdata-sections -Wall -Wextra -Werror
LDFLAGS     := -Wl,--gc-sections

ifeq ($(OS),Windows_NT)
  EXE_EXT  := .exe
  TARGET   := ipp.exe
  TEST_BIN := test_ipp.exe
  CFLAGS   := $(BASE_CFLAGS) -flto
else
  ARCH := $(shell uname -m)
  ifeq ($(ARCH),x86_64)
    CFLAGS := $(BASE_CFLAGS) -march=x86-64 -mtune=generic -flto
  else ifeq ($(ARCH),aarch64)
    CFLAGS := $(BASE_CFLAGS) -flto
  else
    CFLAGS := $(BASE_CFLAGS) -flto
  endif
  ifneq (,$(findstring mingw,$(CC)))
    TARGET   := ipp.exe
    TEST_BIN := test_ipp.exe
  endif
endif

# Omit -ldl everywhere (zero dynamic plugin loading required).
LDLIBS :=

.PHONY: all strip test clean

all: $(TARGET)

$(TARGET): $(APP_SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(APP_SRCS) -o $(TARGET) $(LDFLAGS) $(LDLIBS)

strip: $(TARGET)
	strip $(TARGET)

test: $(TEST_SRCS) $(HDRS)
	$(CC) -std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
		-Wall -Wextra -Werror $(TEST_SRCS) -o $(TEST_BIN) $(LDLIBS)
	./$(TEST_BIN)

clean:
	rm -f $(TARGET) $(TEST_BIN) ipp ipp.exe test_ipp test_ipp.exe
