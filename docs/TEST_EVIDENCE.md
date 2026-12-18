# Test Evidence

Evidence for the six required test cases plus the bonus features. Two kinds of evidence:

1. **Automated tests** (`test/racing/RaceTests.java`): assertion-based, run with `java -cp out racing.RaceTests`.
2. **Console runs** of the real program, saved unedited in [`docs/evidence/`](evidence/).

Console runs use `--classic` (no random events, weather or boost zones) so the Round-Robin order is
deterministic, a 100-unit track and a 20 ms tick so each run takes about 2 seconds. With `--quantum 60`
each turn is still 3 movement steps, exactly like the default 300 ms quantum with 100 ms ticks.

Environment: Windows 11, OpenJDK 21 (JetBrains Runtime bundled with IntelliJ IDEA Community 2025.2), compiled with `--release 17`.

## Automated test results

![Automated tests](screenshots/08_console_tests.png)

Full output: [`evidence/0_automated_tests.txt`](evidence/0_automated_tests.txt). Result: **8 passed, 0 failed.**

## 1. Normal race: turns follow the cyclic order

Command: `java racing.Main --classic --cars 3 --finish 100 --tick 20 --quantum 60`
Log: [`evidence/1_normal_race.txt`](evidence/1_normal_race.txt)

```
[cycle  1 | turn   1] Falcon  START turn
[cycle  1 | turn   2] Viper   START turn
[cycle  1 | turn   3] Comet   START turn
[cycle  2 | turn   4] Falcon  START turn
[cycle  2 | turn   5] Viper   START turn
[cycle  2 | turn   6] Comet   START turn
[cycle  3 | turn   7] Falcon  START turn
[cycle  3 | turn   8] Viper   START turn
[cycle  3 | turn   9] Comet   START turn
```

Automated test 1 checks the complete turn log: `[0, 1, 2, 0, 1, 2, …]`, no car twice in one cycle, all cars finish.

![Console track after each turn](screenshots/07_console_round_robin.png)

**Result: PASS.** Every cycle visits Falcon, Viper, Comet in the same order.

## 2. Different time quantum: progress per turn changes

| Run | Quantum | Steps per turn | Falcon after 1 turn | Viper | Comet | Cycles | Turns |
|---|---|---|---|---|---|---|---|
| [`2a_quantum_20ms.txt`](evidence/2a_quantum_20ms.txt) | 20 ms | 1 | 5.0 | 4.0 | 6.0 | 25 | 62 |
| [`2b_quantum_120ms.txt`](evidence/2b_quantum_120ms.txt) | 120 ms | 6 | 30.0 | 24.0 | 36.0 | 5 | 12 |

A 6× larger quantum gives 6× more progress per turn and about 5× fewer turns (fewer context switches).
Automated test 2 asserts the ratio exactly: quantum 10 ms → 10.0 units per turn, 30 ms → 30.0 units (3×).

**Result: PASS.**

## 3. Car finishes early: skipped in later cycles

Command: `java racing.Main --classic --speeds 5,40,4,6 --finish 100 --tick 20 --quantum 60`
Log: [`evidence/3_car_finishes_early.txt`](evidence/3_car_finishes_early.txt)

```
[cycle  1 | turn   1] Falcon  START turn
[cycle  1 | turn   2] Viper   START turn
[cycle  1 | turn   2] Viper   *** FINISHED in place 1 ***
[cycle  1 | turn   3] Comet   START turn
[cycle  1 | turn   4] Blaze   START turn
[cycle  2 | turn   5] Falcon  START turn      <- Viper skipped
[cycle  2 | turn   6] Comet   START turn
[cycle  2 | turn   7] Blaze   START turn
```

Viper (speed 40) finishes in its first turn and never receives another turn. Automated test 3 asserts it appears exactly once in the turn log.

![The scheduler dial skips a finished car](screenshots/03_gui_finished_car_skipped.png)

**Result: PASS.**

## 4. Simultaneous access: shared data updated safely

Automated test 4 runs 10 cars with 1-step quanta, the weather thread writing every 3 ms, listener threads, and a third thread polling snapshots in a tight loop. It asserts:

- positions never decrease;
- never more than one car is `RUNNING` at the same time;
- a car that does not own the turn cannot move (`tryAdvanceForTest` returns false, position unchanged);
- the finish order has 10 unique names and every car ends exactly at the finish line.

All shared fields are guarded by one fair `ReentrantLock`; see `REPORT.md`, section 4.

**Result: PASS.**

## 5. Race termination: scheduling stops at the ending condition

Command: `java racing.Main --classic --mode winner --finish 100 --tick 20 --quantum 60`
Log: [`evidence/5_race_termination.txt`](evidence/5_race_termination.txt)

```
[cycle  6 | turn  23] WINNER: Comet!
[cycle  6 | turn  23] End mode WINNER: simulation stops now.
[cycle  6 | turn  23] RACE OVER

 Place  Car      Final position  Turns  Status
   1    Comet       100.0          6    FINISHED
  --    Falcon       90.0          6    WAITING (did not finish)
  --    Viper        72.0          6    WAITING (did not finish)
  --    Blaze        67.5          5    WAITING (did not finish)
```

No turn is granted after turn 23. Automated test 5 asserts the last granted turn belongs to the winner.
In the default mode (`--mode full`) the race continues until every car has finished.

**Result: PASS.**

## 6. Thread cleanup: all threads joined

Every console run ends with the join confirmation (cars, plus the weather thread when enabled):

```
Race 1: all 3 threads joined. Race time 1.6 s.      (1_normal_race)
Race 1: all 4 threads joined. Race time 1.9 s.      (3_car_finishes_early)
Race 1: all 4 threads joined. Race time 1.9 s.      (5_race_termination)
Race 1: all 5 threads joined. Race time 2.9 s.      (7_bonus_features: 4 cars + weather thread)
```

Automated test 6 asserts `isAlive() == false` for every car thread and the weather thread (which was in the middle of a 10 s timed wait), and repeats the check for a race stopped mid-way with `requestStop()`.

**Result: PASS.**

## Bonus features

Log with events and weather: [`evidence/7_bonus_features.txt`](evidence/7_bonus_features.txt).
Automated test 7 runs 5 seeds with every bonus feature on (no deadlock, all finish, cyclic order).
Automated test 8 checks pause and resume: while paused for 250 ms no turn is granted, no car moves and the weather does not change; stopping a paused race still joins every thread.

| | |
|---|---|
| ![Racing](screenshots/01_gui_racing.png) | ![Rain](screenshots/02_gui_rain.png) |
| Clear weather. The dial's amber hand points at the running car (Falcon), the arc shows the quantum used, and a pulse links the dial to the car. | Rain: speed ×0.7, track darkened, streaks and reflections. |
| ![Paused](screenshots/04_gui_paused.png) | ![Fog](screenshots/05_gui_fog.png) |
| Pause: no new turns, the running car freezes, the quantum arc stops. | Fog: speed ×0.5, visibility only around each car. |
| ![Podium](screenshots/06_gui_podium.png) | |
| End of race: finishing order and final positions, New race button. | |
