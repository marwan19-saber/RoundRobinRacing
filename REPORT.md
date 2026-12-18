# Round-Robin Racing Game – Design Report

## 1. Overview

The race simulates CPU scheduling. Each car is a thread (a "process"), the main thread is the
Round-Robin scheduler, and a turn on the track is a time quantum on the CPU. Only one car may move at a
time, in a fixed cyclic order, for at most one quantum.

## 2. Threads and their responsibilities

| Thread | Class | Responsibility |
|---|---|---|
| main | `Main` → `Scheduler.run()` | Creates the car threads, keeps the cyclic order, grants turns, waits for each turn to end, detects the winner and the end of the race, joins all threads, prints results. |
| `car-<name>` (one per car) | `Car` | Blocks until it is granted the turn, moves for one quantum, updates its own position and status, signals that its turn is complete. Exits when the race is over. |
| `weather` (bonus) | `WeatherThread` | Every `weatherPeriodMs` changes the weather (Clear ×1.0, Rain ×0.7, Fog ×0.5). Cars read it on every step and log when they notice a change. |
| Swing EDT (bonus GUI) | `RaceWindow` | Draws immutable snapshots only; never touches shared data. |

## 3. Scheduling algorithm

```
create one thread per car (all start WAITING)
cycle = 0
repeat
    cycle++
    for car in cars (fixed order 0,1,2,…):
        if car is FINISHED: skip
        if car is BLOCKED (obstacle last cycle): set WAITING, continue to grant
        else maybe roll a random event (obstacle → BLOCKED, skip this turn; nitro ×1.5; breakdown ×0.5)
        currentTurn = car.id; turnDone = false; signalAll(turnGranted)
        while not turnDone: await(turnCompleted)          // blocks, no spinning
        currentTurn = -1
        if car just FINISHED and no winner yet: winner = car
            if mode == WINNER: raceOver = true
until all cars finished or raceOver
raceOver = true; signalAll(turnGranted); signal(raceEnded)
join every car thread and the weather thread
```

**Time quantum:** measured in milliseconds. A car moves once every `tickMs` (default 100 ms), so one
quantum gives it `quantumMs / tickMs` steps. A larger quantum means more distance per turn and fewer
context switches (fewer cycles); a smaller quantum means more frequent switching.

**Movement rule:** each step adds `speed × weather.factor × eventFactor × zoneFactor` (zone = 1.5 inside
the boost zones at 40–50 % and 70–75 % of the track). Position is capped at the finish line.

## 4. Shared variables and how each is protected

All are fields of `RaceState` or `Car`, and **every read or write happens while holding
`RaceState.lock`** (a fair `ReentrantLock`). Renderers never read them directly; they get an immutable
`RaceSnapshot` built under the lock.

| Variable | Written by | Read by | Protection |
|---|---|---|---|
| `currentTurn` | scheduler | cars | lock; cars wait on `turnGranted` |
| `turnDone` | running car (true), scheduler (false) | scheduler, cars | lock; scheduler waits on `turnCompleted` |
| `raceOver` | scheduler, `requestStop()` | all threads | lock; change signals `turnGranted` / `raceEnded` |
| `cycle`, `turnNumber`, `turnLog` | scheduler | renderers, tests | lock |
| `winner` | scheduler | renderers | lock |
| `finishOrder` | the car that finishes | scheduler, renderers | lock |
| `weather` | weather thread | cars, renderers | lock |
| `Car.position` | **only that car, only during its turn** | renderers, tests | lock + ownership check in `advance()` |
| `Car.status` | that car (RUNNING/WAITING/FINISHED), scheduler (BLOCKED) | all | lock |
| `Car.turnFactor` | scheduler, before granting | that car | lock |
| `recentLog` | any thread logging | renderers | lock |
| `paused` | `togglePause()` (GUI) | scheduler, cars, weather thread | lock; resuming signals `resumed` |

**Only the active car can move:** `Car.advance()` asserts that the caller holds the lock and returns
without moving unless `currentTurn == id && !turnDone && status == RUNNING`. The test suite tries to move
a car that does not own the turn and checks that its position does not change.

## 5. Synchronization (signalling turn start and end)

- `turnGranted` (Condition): each car loops on
  `while ((currentTurn != id || turnDone) && !raceOver) turnGranted.await();`
  The scheduler calls `signalAll()` after choosing the next car; only the chosen car passes the guard,
  the others go back to sleep. The `turnDone` part of the guard stops a car from starting a second turn
  before the scheduler has moved on.
- `turnCompleted` (Condition): the running car sets `turnDone = true` and calls `signal()`; the
  scheduler waits in `while (!turnDone) turnCompleted.await();`.
- `resumed` (Condition): pause support. While `paused` is true the scheduler waits on it before granting
  the next turn, the running car waits on it between two steps, and the weather thread waits on it before
  changing the weather. `togglePause()` clears `paused` and calls `resumed.signalAll()`. No thread spins.
- `raceEnded` (Condition): the weather thread waits on it with `awaitNanos(period)`, so the end of
  the race wakes it at once instead of after a full period.
- All waits are in `while` loops, so spurious wake-ups are safe. No thread spins.
- A car **does not hold the lock while it "drives"** (`Thread.sleep(tickMs)`); it takes the lock only
  to update its position, so renderers and the weather thread are never blocked for a whole quantum.

## 6. Race completion and thread cleanup

When every car is FINISHED (mode FULL), the first car finishes (mode WINNER), or the user presses Stop,
the scheduler sets `raceOver = true`, calls `turnGranted.signalAll()` and `raceEnded.signalAll()`, and
then `join()`s every car thread and the weather thread. Each waiting car wakes, sees `raceOver`, and
returns from `run()`. If Stop arrives during a turn, the running car finishes its quantum and yields
normally before exiting. The program prints the finishing order with each car's final position.

### New race

A finished Java thread can never be started again, so restarting means a new race: in GUI mode the main
thread loops. After `scheduler.run()` returns (every thread joined), it blocks on `RaceWindow.awaitNewRace()`
(a `LinkedBlockingQueue` filled by the New race button or by closing the window). On New race it builds a
fresh `RaceState`, `Scheduler` and car threads with a new random seed and binds the window to them.

## 7. Bonus features

- Random obstacles (car loses its next turn, status BLOCKED), nitro boost (×1.5 for one turn),
  breakdown (×0.5 for one turn). Seeded `Random` for reproducible runs (`--seed`).
- Boost zones on the track (×1.5).
- Dynamic weather with a separate Weather Update Thread.
- Animated Swing GUI showing the track, the Round-Robin queue with a pointer on the running car,
  cycle/turn counters, weather effects, live log and standings.

## 8. Testing

`RaceTests` (run with `java -cp out racing.RaceTests`) covers every required case:

| Test case | How it is checked |
|---|---|
| Normal race | 3 cars, no random features. First cycle is exactly `0,1,2`; until the first car can finish, turns are exactly `0,1,2,0,1,2,…`; no car runs twice in one cycle; all finish. |
| Different time quantum | Same race with quantum 10 ms and 30 ms. Progress per turn must be 3× larger with the 3× quantum. |
| Car finishes early | One car with speed 40 finishes in its first turn; it must appear exactly once in the turn log while the race continues. |
| Simultaneous access | 10 cars, 1-step quanta, weather thread changing every 3 ms, a third thread polling snapshots. Positions never decrease, never two RUNNING cars, an outsider cannot move, finish order has 10 unique names, every car ends exactly at the finish line. |
| Race termination | Mode WINNER: winner declared, only one finisher, the last granted turn belongs to the winner (no scheduling after the end condition). |
| Thread cleanup | After the race every car thread and the weather thread is not alive (weather thread was mid-wait). A race stopped with `requestStop()` also joins all threads. |
| Bonus smoke test | 5 seeds with all bonus features on: no deadlock, all finish, order stays cyclic. |
| Pause / resume | While paused for 250 ms no turn is granted, no car moves and the weather does not change; after resuming all cars finish in cyclic order. Stopping a paused race still joins every thread. |

A watchdog fails the run if any race takes more than 20 s (deadlock detection).

## 9. Team members and responsibilities

| Member | ID | Responsibility |
|---|---|---|
| Marwan Saber | 24100451 | Round-Robin scheduler and main flow (`Scheduler`, `Main`) |
| Karim Shabaan | 24100428 | Car threads and movement rule (`Car`, `RaceConfig`) |
| Haidy Hany | 24100463 | Shared state and synchronization (`RaceState`, `RaceSnapshot`) |
| Ahmed EL-Gamasy | 24102447 | Bonus features: weather thread, random events, GUI (`WeatherThread`, `RaceWindow`) |
| Mahmoud Gomaa | 24100447 | Testing and documentation (`RaceTests`, README, report, test evidence) |
