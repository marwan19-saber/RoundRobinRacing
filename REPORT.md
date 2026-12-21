# Round-Robin Racing Game – Design Report (C11 + pthreads)

## 1. Overview

The race simulates CPU scheduling in **C11 with POSIX Threads (`pthreads`)**. Each car is a thread
(a "process"), the scheduler thread is the Round-Robin scheduler, and a turn on the track is a time
quantum on the CPU. Only one car may move at a time, in a fixed cyclic order, for at most one quantum.

## 2. Threads and their responsibilities

| Thread | Module | Responsibility |
|---|---|---|
| main (or worker in GUI mode) | `main.c` → `scheduler_run()` | Creates the car threads, keeps the cyclic order, grants turns, waits for each turn to end, detects the winner and the end of the race, joins all threads, prints results. |
| `car-<name>` (one per car) | `car.c` (`car_thread_main`) | Blocks until it is granted the turn, moves for one quantum, updates its own position and status, signals that its turn is complete. Exits when the race is over. |
| `weather` (bonus) | `weather.c` (`weather_thread_main`) | Every `weather_period_ms` changes the weather (Clear ×1.0, Rain ×0.7, Fog ×0.5) using `pthread_cond_timedwait`. Cars read it on every step and log when they notice a change. |
| Win32 UI thread (bonus GUI) | `gui_win.c` (`gui_run`) | Double-buffered Win32 GDI renderer that reads `RaceSnapshot` copies protected by a `CRITICAL_SECTION`; never touches shared simulation state directly. |

## 3. Scheduling algorithm

```
create one pthread per car (all start CAR_WAITING)
cycle = 0
repeat
    cycle++
    for car in cars (fixed order 0, 1, 2, …):
        if car.status == CAR_FINISHED: skip
        if car.status == CAR_BLOCKED (obstacle last cycle): set CAR_WAITING, continue to grant
        else maybe roll a random event (obstacle → CAR_BLOCKED, skip turn; nitro ×1.5; breakdown ×0.5)
        current_turn = car.id; turn_done = false; pthread_cond_broadcast(turn_granted)
        while not turn_done: pthread_cond_wait(turn_completed, lock)  // blocks, no spinning
        current_turn = -1
        if car just FINISHED and no winner yet: winner = car
            if end_mode == END_WINNER: race_over = true
until all cars finished or race_over
race_over = true; broadcast(turn_granted, race_ended, resumed)
pthread_join every car thread and the weather thread
```

**Time quantum:** measured in milliseconds. A car moves once every `tick_ms` (default 100 ms), so one
quantum gives it `quantum_ms / tick_ms` steps. A larger quantum means more distance per turn and fewer
context switches (fewer cycles); a smaller quantum means more frequent switching.

**Movement rule:** each step adds `speed × weather_factor × turn_factor × zone_factor` (`zone_factor = 1.5`
inside the boost zones at 40–50 % and 70–75 % of the track). Position is capped at the finish line.

## 4. Shared variables and how each is protected

All shared fields live in `RaceState` or `Car`, and **every read or write happens while holding
`state->lock`** (`pthread_mutex_t`). Renderers never read them directly; they copy a `RaceSnapshot`
under the lock.

| Variable | Written by | Read by | Protection |
|---|---|---|---|
| `current_turn` | scheduler | cars | mutex; cars wait on `turn_granted` |
| `turn_done` | running car (`true`), scheduler (`false`) | scheduler, cars | mutex; scheduler waits on `turn_completed` |
| `race_over` | scheduler, `scheduler_request_stop()` | all threads | mutex; change broadcasts `turn_granted` / `race_ended` / `resumed` |
| `cycle`, `turn_number`, `turn_log` | scheduler | renderers, tests | mutex |
| `winner`, `has_winner` | scheduler | renderers | mutex |
| `finish_order`, `finish_count` | the car that finishes | scheduler, renderers | mutex |
| `weather` | weather thread | cars, renderers | mutex |
| `Car.position` | **only that car, only during its turn** | renderers, tests | mutex + ownership check in `car_advance_locked()` |
| `Car.status` | that car (`RUNNING`/`WAITING`/`FINISHED`), scheduler (`BLOCKED`) | all | mutex |
| `Car.turn_factor` | scheduler, before granting | that car | mutex |
| `recent_log` | any thread logging | renderers | mutex |
| `paused` | `scheduler_toggle_pause()` | scheduler, cars, weather thread | mutex; resuming broadcasts `resumed` |

**Only the active car can move:** `car_advance_locked()` checks
`state->current_turn == car->id && !state->turn_done && car->status == CAR_RUNNING`.
The test suite tries to move a car that does not own the turn (`car_try_advance_for_test`) and checks
that its position does not change.

## 5. Synchronization (signalling turn start and end)

- `turn_granted` (`pthread_cond_t`): each car loops on
  `while ((st->current_turn != car->id || st->turn_done) && !st->race_over) pthread_cond_wait(&st->turn_granted, &st->lock);`
  The scheduler calls `pthread_cond_broadcast()` after choosing the next car; only the chosen car
  passes the guard, the others go back to sleep.
- `turn_completed` (`pthread_cond_t`): the running car sets `turn_done = true` and calls
  `pthread_cond_signal()`; the scheduler waits in `while (!st->turn_done) pthread_cond_wait(&st->turn_completed, &st->lock);`.
- `resumed` (`pthread_cond_t`): pause support. While `paused` is `true`, the scheduler waits before
  granting the next turn, the running car waits between two steps, and the weather thread waits before
  changing the weather. Resuming clears `paused` and broadcasts `resumed`. No thread spins.
- `race_ended` (`pthread_cond_t`): the weather thread waits using `pthread_cond_timedwait()`, so the
  end of the race wakes it immediately instead of waiting out the full period.
- All waits are inside `while` loops to guard against spurious wake-ups.
- A car **does not hold the mutex while sleeping** (`sleep_ms(tick_ms)`); it locks only to check pause
  state, read weather, and update its position.

## 6. Race completion and thread cleanup

When every car is `CAR_FINISHED` (`END_FULL`), the first car finishes (`END_WINNER`), or the user
presses Stop, the scheduler sets `race_over = true`, broadcasts `turn_granted`, `race_ended`, and
`resumed`, and calls `pthread_join()` on every car thread and the weather thread.
In GUI mode, pressing **New race (N)** cleanly joins the finished threads, destroys the old
`RaceState`, and starts a fresh race with a new seed and fresh pthreads.

## 7. Bonus features

- Random obstacles (car loses its next turn, status `CAR_BLOCKED`), nitro boost (×1.5 for one turn),
  breakdown (×0.5 for one turn). Thread-safe deterministic `SplitMix64` PRNG (`--seed`).
- Boost zones on the track (40–50 % and 70–75 %, ×1.5).
- Dynamic weather with a separate Weather Update Thread (`weather.c`).
- Animated **Win32 GDI GUI** (`gui_win.c`) showing the oval circuit, Round-Robin scheduler dial,
  timing tower, weather effects (rain/fog), event ticker, and Pause/Resume/Stop/New race controls.

## 8. Testing

`c-port/test/race_tests.c` (compiled as `race_tests.exe`) covers all 8 test cases:

| Test case | How it is checked |
|---|---|
| 1. Normal race | 3 cars, no random features. First cycle is `0,1,2`; cyclic order holds; all finish. |
| 2. Different time quantum | Quantum 10 ms vs 30 ms. Progress per turn is 3× larger with the 3× quantum. |
| 3. Car finishes early | Rocket (speed 40) finishes in its first turn and appears exactly once in the turn log. |
| 4. Simultaneous access | 10 cars, 1-step quanta, weather every 3 ms, listener + polling thread. Positions never decrease, at most one `CAR_RUNNING`, outsider cannot move, 10 unique finishers. |
| 5. Race termination | `END_WINNER` mode: winner declared, only one finisher, last turn belongs to the winner. |
| 6. Thread cleanup | All car threads + weather thread join cleanly both on normal finish and on `scheduler_request_stop()`. |
| 7. Bonus smoke test | 5 seeds with all bonus features on: no deadlock, all finish, order stays cyclic. |
| 8. Pause / resume | While paused for 250 ms no turn is granted, no car moves, weather does not change; stopping while paused still joins all threads. |

Result: **8 passed, 0 failed.**

## 9. Team members and responsibilities

| Member | ID | Responsibility |
|---|---|---|
| Marwan Saber | 24100451 | Round-Robin scheduler and main flow (`scheduler.c`, `main.c`) |
| Karim Shabaan | 24100428 | Car threads and movement rule (`car.c`, `config.c`) |
| Haidy Hany | 24100463 | Shared state and synchronization (`race_state.c`) |
| Ahmed EL-Gamasy | 24102447 | Bonus features: weather thread, random events, GUI (`weather.c`, `gui_win.c`) |
| Mahmoud Gomaa | 24100447 | Testing and documentation (`race_tests.c`, README, report) |
