# Test Evidence (C11 + pthreads)

Evidence for the six required test cases plus the bonus features. Two kinds of evidence:

1. **Automated tests** (`c-port/test/race_tests.c`): assertion-based C test suite, built and run with `./race_tests.exe`.
2. **Console runs** of the real program, saved in [`docs/evidence/`](evidence/).

Console runs use `--classic` (no random events, weather or boost zones) so the Round-Robin order is
deterministic.

Environment: Windows 11, MinGW-w64 GCC 15.1.0 (`-std=c11 -Wall -Wextra -O2 -pthread`), Win32 GDI GUI (`-lgdi32 -luser32`).

## Automated test results

Result: **8 passed, 0 failed** (`./race_tests.exe`).

```
      turn order: [0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 1, 1]
PASS  1. Normal race - cyclic turn order            (964 ms)
      quantum 10 ms -> car0 moves 10.0 units per turn
      quantum 30 ms -> car0 moves 30.0 units per turn
PASS  2. Different time quantum                     (15626 ms)
      turn order: [0, 1, 2, 3, 0, 2, 3, 0, 2, 3, 0, 2, 3, 0, 2, 3, 0, 2, 3, 0, 3, 3]
PASS  3. Car finishes early - skipped later         (979 ms)
PASS  4. Simultaneous access - safe updates         (4306 ms)
      winner Comet after 23 turns; scheduling stopped
PASS  5. Race termination (winner mode)             (1052 ms)
      joined 6 threads cleanly
PASS  6. Thread cleanup                             (1747 ms)
PASS  7. Bonus features run without deadlock        (11687 ms)
      paused at turn 2: nothing moved for 250 ms
PASS  8. Pause / resume and stop while paused       (2013 ms)

8 passed, 0 failed
```

## 1. Normal race: turns follow the cyclic order

Command: `./round_robin_racing.exe --classic --cars 3 --finish 100 --tick 20 --quantum 60`

Automated test 1 checks the complete turn log: `[0, 1, 2, 0, 1, 2, …]`, no car twice in one cycle, all cars finish.

**Result: PASS.** Every cycle visits Falcon, Viper, Comet in the same order.

## 2. Different time quantum: progress per turn changes

| Quantum | Steps per turn | Car 0 progress per turn |
|---|---|---|
| 10 ms | 2 | 10.0 units |
| 30 ms | 6 | 30.0 units (3.0×) |

A 3× larger quantum gives 3× more progress per turn and fewer context switches.

**Result: PASS.**

## 3. Car finishes early: skipped in later cycles

Command: `./round_robin_racing.exe --classic --speeds 5,40,4,6 --finish 100 --tick 20 --quantum 60`

Rocket (speed 40) finishes in its first turn and never receives another turn. Automated test 3 asserts it appears **exactly once** in the turn log while the race continues for the remaining cars.

**Result: PASS.**

## 4. Simultaneous access: shared data updated safely

Automated test 4 runs 10 cars with 1-step quanta, the weather thread writing every 3 ms, listener callbacks, and a third polling thread taking snapshots in a tight loop. It asserts:

- positions never decrease;
- never more than one car is `CAR_RUNNING` at the same time;
- a car that does not own the turn cannot move (`car_try_advance_for_test` returns `false`, position unchanged);
- the finish order has 10 unique names and every car ends exactly at the finish line.

All shared fields are guarded by one `pthread_mutex_t`; see `REPORT.md`, section 4.

**Result: PASS.**

## 5. Race termination: scheduling stops at the ending condition

Command: `./round_robin_racing.exe --classic --mode winner --finish 100 --tick 20 --quantum 60`

Automated test 5 asserts a winner is declared, only one car finishes in `END_WINNER` mode, and the last granted turn belongs to the winner (no scheduling after the end condition).

**Result: PASS.**

## 6. Thread cleanup: all threads joined

Every console run ends with the join confirmation (cars, plus the weather thread when enabled):

```
All 4 threads joined. Race time 0.7 s.
```

Automated test 6 asserts all 6 threads (5 cars + weather thread mid-timed-wait) exit and join cleanly via `pthread_join()`, and repeats the check for a race stopped mid-way with `scheduler_request_stop()`.

**Result: PASS.**

## Bonus features

- Automated test 7 runs 5 seeds with all bonus features enabled (`events`, `weather`, `boost_zones`): no deadlock, all finish, order stays cyclic.
- Automated test 8 checks pause and resume: while paused for 250 ms no turn is granted, no car moves and the weather does not change; stopping a paused race still joins every thread.
- Win32 GDI GUI (`--gui`) smoke-tested: starts cleanly, renders oval circuit + scheduler dial + timing tower + event ticker, and exits with code 0 on close.

**Result: PASS.**
