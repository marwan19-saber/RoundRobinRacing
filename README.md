# Round-Robin Racing Game (CSE233 – Operating Systems)

A race where every car is a Java thread and the **main thread is a Round-Robin scheduler** that
hands out time quanta in cyclic order. Shared race data is protected by a `ReentrantLock`, and the
turn hand-off uses two `Condition` variables (no busy waiting). Console output always works; an
animated Swing window is available with `--gui`.

## Deliverables

| Document | What it contains |
|---|---|
| [Technical_Report.pdf](Technical_Report.pdf) | Full technical report: design, threads, scheduling, synchronization, testing |
| [REPORT.md](REPORT.md) | Short design report: thread responsibilities, shared variables, synchronization |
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

- JDK 17 or newer (uses records, switch expressions, text blocks). No external libraries.
- Any OS. IntelliJ IDEA works out of the box (see below).

## Project layout

```
src/racing/
  Main.java            entry point, argument parsing / interactive setup; main thread = scheduler
  Scheduler.java       Round-Robin scheduler (cyclic order, grants quanta, waits for yield, joins threads)
  Car.java             one car = one thread (Runnable); waits for its turn, moves for one quantum
  RaceState.java       all shared data + the lock + condition variables
  RaceConfig.java      configuration (cars, finish line, quantum, bonus switches)
  WeatherThread.java   bonus: separate thread that changes the weather periodically
  CarStatus.java       WAITING / RUNNING / BLOCKED / FINISHED
  Weather.java         CLEAR / RAIN / FOG speed factors
  RaceSnapshot.java    immutable copy of the state for renderers
  RaceListener.java    observer interface (GUI)
  ConsoleRenderer.java text track, configuration and results
  RaceWindow.java      bonus: animated Swing GUI
test/racing/
  RaceTests.java       automated tests for all required test cases (no JUnit needed)
```

## Compile and run (command line)

```
javac -d out src/racing/*.java
java -cp out racing.Main                      # interactive setup
java -cp out racing.Main --cars 4 --quantum 300
java -cp out racing.Main --gui                # animated window
```

Run the tests:

```
javac -d out src/racing/*.java test/racing/*.java
java -cp out racing.RaceTests
```

## Run in IntelliJ IDEA

1. File → Open → select this folder.
2. File → Project Structure → Project → SDK: pick or download a JDK 17+.
3. Right-click `src` → Mark Directory as → Sources Root. Right-click `test` → Mark Directory as → Test Sources Root.
4. Open `Main.java` → click the green ▶ next to `main`. For options: Run → Edit Configurations → Program arguments (e.g. `--gui`).
5. Tests: open `RaceTests.java` → ▶ next to `main`.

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
| `--seed S` | reproducible random events | time |
| `--gui` | open the animated window | |
| `--quiet` | no per-turn console output | |

**How the quantum is measured:** in milliseconds. A car moves one step every `tick` ms while it holds
the turn, so it gets `quantum / tick` steps per turn (default 300 / 100 = 3 steps). Each step moves
`speed × weather factor × event factor × zone factor` units.

**End condition:** by default all cars finish (`--mode full`); the winner is announced when it crosses
the line. With `--mode winner` the simulation stops immediately after the winner is identified.

## GUI controls

- **Pause / Resume** button or **Space**: freezes the race. No new turn is granted and the running car stops between two steps; Resume continues exactly where it stopped.
- **Stop race** button or **Esc**: ends the race after the running car finishes its current quantum.
- **New race** button or **N** (shown when a race ends or is stopped): starts a fresh race in the same window with new threads and new random events.
- **M**: toggles reduced motion.
- Closing the window stops the race; all threads are joined before exit.

## Example test commands

| Test case | Command |
|---|---|
| Normal race | `java -cp out racing.Main --classic --cars 3` |
| Different quantum | `java -cp out racing.Main --classic --quantum 100` then `--quantum 600` |
| Car finishes early | `java -cp out racing.Main --classic --speeds 5,40,4,6` |
| Race termination | `java -cp out racing.Main --classic --mode winner` |
| All automated | `java -cp out racing.RaceTests` |

See `REPORT.md` for the design, threads, shared variables and synchronization.
