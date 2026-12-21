# Round-Robin Racing Game (CSE233 – Operating Systems)

A race implemented in **C11 + POSIX Threads (`pthreads`)** where every car is a thread and the
**main thread is a Round-Robin scheduler** that hands out time quanta in cyclic order. Shared race
data is protected by a `pthread_mutex_t`, and the turn hand-off uses condition variables
(`pthread_cond_t`, no busy waiting). Console output always works; an animated **Win32 GDI** window
is available with `--gui`.

## Deliverables

| Document | What it contains |
|---|---|
| [Technical_Report.pdf](Technical_Report.pdf) | Full technical report: design, threads, scheduling, synchronization, testing |
| [REPORT.md](REPORT.md) | Design report: thread responsibilities, shared variables, synchronization (C11 + pthreads) |
| [docs/TEST_EVIDENCE.md](docs/TEST_EVIDENCE.md) | Evidence for all six required test cases, with logs and screenshots |
| [docs/screenshots/](docs/screenshots/) | Screenshots of the GUI and console showing the Round-Robin order |
| [docs/Presentation.pptx](docs/Presentation.pptx) | Project presentation slides |

## Team

| Member | ID | Responsibility |
|---|---|---|
| Marwan Saber | 24100451 | Round-Robin scheduler and main flow |
| Karim Shabaan | 24100428 | Car threads and movement rule |
| Haidy Hany | 24100463 | Shared state and synchronization |
| Ahmed EL-Gamasy | 24102447 | Weather thread, random events, GUI |
| Mahmoud Gomaa | 24100447 | Testing and documentation |

Supervised by Dr. Ahmed Younes.

## Requirements

- C11 compiler with pthreads support (e.g., MinGW-w64 `gcc` on Windows, or `gcc`/`clang` on Linux/macOS).
- Windows GDI (`-lgdi32 -luser32`, built into Windows/MinGW-w64) for the `--gui` animated window.
- Optional: `make` to use the provided `Makefile`.

## Project layout

```
c-port/
  Makefile             build rules for app and tests
  include/
    racing.h           shared types, enums, constants, and declarations
  src/
    main.c             entry point, argument parsing / interactive setup
    scheduler.c        Round-Robin scheduler (cyclic order, quanta, wait/join)
    car.c              one car = one pthread; waits for turn, moves one quantum
    race_state.c       shared state + pthread_mutex_t + pthread_cond_t + snapshots
    config.c           configuration, validation, SplitMix64 PRNG, time helpers
    weather.c          bonus: weather thread using pthread_cond_timedwait
    console.c          text track renderer, configuration and final results
    gui_win.c          bonus: double-buffered animated Win32 GDI GUI (--gui)
  test/
    race_tests.c       8 automated tests for all required test cases
```

## Compile and run (command line)

From inside `c-port/`:

```sh
gcc -std=c11 -Wall -Wextra -O2 -Iinclude -pthread src/config.c src/race_state.c src/car.c src/weather.c src/scheduler.c src/console.c src/gui_win.c src/main.c -o round_robin_racing.exe -lm -lgdi32 -luser32
./round_robin_racing.exe                      # interactive setup
./round_robin_racing.exe --cars 4 --quantum 300
./round_robin_racing.exe --gui                # animated Win32 GUI window
```

Build and run the automated tests:

```sh
gcc -std=c11 -Wall -Wextra -O2 -Iinclude -pthread src/config.c src/race_state.c src/car.c src/weather.c src/scheduler.c src/console.c test/race_tests.c -o race_tests.exe -lm
./race_tests.exe
```

Or simply with `make`:

```sh
make
./round_robin_racing.exe --gui
make test
```

## Input / options

With no arguments the program asks for: number of cars, time quantum (ms), finish line, whether all cars
should finish, and whether to enable the bonus features. Press Enter to keep each default.

| Option | Meaning | Default |
|---|---|---|
| `--cars N` | number of cars (min 3) | 4 |
| `--names A,B,C` | car names (sets the count) | Falcon, Viper, Comet, Blaze… |
| `--speeds 5,4,6` | base speed per car (units per tick) | 5, 4, 6, 4.5… |
| `--quantum MS` | **time quantum in milliseconds** | 300 |
| `--tick MS` | one movement step every MS ms | 100 |
| `--finish U` | finish-line distance in units | 200 |
| `--mode full\|winner` | `full`: everyone finishes; `winner`: stop right after the winner | full |
| `--no-events` / `--no-weather` / `--no-zones` | disable a bonus feature | all on |
| `--classic` | disable all bonus features (pure Round-Robin) | |
| `--weather-period MS` | weather change period | 1500 |
| `--seed S` | reproducible random events (`SplitMix64`) | current time |
| `--gui` | open the animated Win32 GDI window | |
| `--quiet` | no per-turn console output | |

**How the quantum is measured:** in milliseconds. A car moves one step every `tick` ms while it holds
the turn, so it gets `quantum / tick` steps per turn (default 300 / 100 = 3 steps). Each step moves
`speed × weather factor × event factor × zone factor` units.

**End condition:** by default all cars finish (`--mode full`); the winner is announced when it crosses
the line. With `--mode winner` the simulation stops immediately after the winner is identified.

## GUI controls

- **Pause / Resume** button or **Space**: freezes the race. No new turn is granted and the running car stops between two steps; Resume continues exactly where it stopped.
- **Stop (Esc)** button or **Esc**: ends the race after the running car finishes its current quantum.
- **New race (N)** button or **N** (shown when a race ends or is stopped): starts a fresh race in the same window with new pthreads and a new random seed.
- Closing the window stops the race; all threads are joined before exit.

## Example test commands

| Test case | Command |
|---|---|
| Normal race | `./round_robin_racing.exe --classic --cars 3` |
| Different quantum | `./round_robin_racing.exe --classic --quantum 100` then `--quantum 600` |
| Car finishes early | `./round_robin_racing.exe --classic --speeds 5,40,4,6` |
| Race termination | `./round_robin_racing.exe --classic --mode winner` |
| All automated | `./race_tests.exe` |

See [REPORT.md](REPORT.md) for the design, threads, shared variables and synchronization.
