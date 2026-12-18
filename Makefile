# 学生成绩管理系统 —— Makefile（Linux / macOS / Windows MinGW）
#   make          编译生成 sms（Windows 下为 sms.exe）
#   make test     编译并运行单元测试
#   make clean    清理

CC      ?= gcc
CFLAGS  ?= -std=c99 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wformat=2
LDLIBS  = -lm

SRC_LIB = src/util.c src/student.c src/storage.c src/stats.c src/analysis.c \
          src/json.c src/config.c src/ai_client.c src/report.c src/ui.c \
          src/web.c src/web_page.c
SRC_APP = src/main.c

ifeq ($(OS),Windows_NT)
  EXE = .exe
  LDLIBS += -lws2_32 -ladvapi32
else
  EXE =
  # POSIX 函数（fdopen 等）需要的特性宏
  CFLAGS += -D_POSIX_C_SOURCE=200809L
endif

TARGET = sms$(EXE)
TEST   = tests/test_all$(EXE)

all: $(TARGET)

$(TARGET): $(SRC_LIB) $(SRC_APP) src/*.h
	$(CC) $(CFLAGS) -o $@ $(SRC_LIB) $(SRC_APP) $(LDLIBS)

$(TEST): $(SRC_LIB) tests/test_all.c src/*.h
	$(CC) $(CFLAGS) -Isrc -o $@ $(SRC_LIB) tests/test_all.c $(LDLIBS)

test: $(TEST)
	./$(TEST)

clean:
	rm -f $(TARGET) $(TEST) report.html ranking.csv

.PHONY: all test clean
