CC      = gcc
CFLAGS  = -std=c11 -Wall -Wextra -O2 -Iinclude -pthread
LDFLAGS = -pthread -lm -lgdi32 -luser32

CORE_SRC = src/config.c src/race_state.c src/car.c src/weather.c src/scheduler.c src/console.c
APP_SRC  = $(CORE_SRC) src/gui_win.c src/main.c
APP_BIN  = round_robin_racing
TEST_BIN = race_tests

.PHONY: all test clean

all: $(APP_BIN) $(TEST_BIN)

$(APP_BIN): $(APP_SRC) include/racing.h
	$(CC) $(CFLAGS) $(APP_SRC) -o $(APP_BIN) $(LDFLAGS)

$(TEST_BIN): $(CORE_SRC) test/race_tests.c include/racing.h
	$(CC) $(CFLAGS) $(CORE_SRC) test/race_tests.c -o $(TEST_BIN) $(LDFLAGS)

test: $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -f $(APP_BIN) $(APP_BIN).exe $(TEST_BIN) $(TEST_BIN).exe
