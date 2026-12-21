# Round-Robin Racing Game (C Port)

C11 + POSIX Threads (`pthreads`) port of [RoundRobinRacing](https://github.com/marwan19-saber/RoundRobinRacing).

## Layout

- `include/racing.h` – types, enums, constants, and function declarations
- `src/config.c` – configuration defaults, validation, deterministic PRNG (`SplitMix64`), time helpers
- `src/race_state.c` – shared `RaceState`, mutex + 4 condition variables, log ring buffer, snapshots, listeners
- `src/car.c` – car thread function, movement ticks, boost zones, turn hand-off
- `src/weather.c` – weather thread using `pthread_cond_timedwait`
- `src/scheduler.c` – Round-Robin scheduler running on the main thread
- `src/console.c` – text track renderer, config header, final results table
- `src/gui_win.c` – animated Win32 GDI GUI (oval circuit, scheduler dial, timing tower, ticker, pause/stop/new race)
- `src/main.c` – CLI options (`--gui`, etc.) and interactive setup
- `test/race_tests.c` – all 8 automated tests ported from `RaceTests.java`

## Build & Run

```sh
gcc -std=c11 -Wall -Wextra -O2 -Iinclude -pthread src/config.c src/race_state.c src/car.c src/weather.c src/scheduler.c src/console.c src/gui_win.c src/main.c -o round_robin_racing.exe -lm -lgdi32 -luser32
./round_robin_racing.exe --gui
./round_robin_racing.exe --classic --cars 3 --tick 20 --quantum 60
```

Or with `make`:

```sh
make
./round_robin_racing --gui
make test
```

## Notes

- All core simulation logic, CLI options, synchronization semantics, bonus features (weather thread, random events, boost zones), animated GUI (`--gui`), and all 8 automated tests are ported faithfully.
- The GUI uses native **Win32 GDI** (double-buffered, zero external dependencies). Controls: **Space** (Pause/Resume), **Esc** (Stop race), **N** (New race after finish).
