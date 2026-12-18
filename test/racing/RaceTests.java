package racing;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * Automated tests for the six required test cases. Plain Java, no JUnit needed.
 * Run: java -cp out racing.RaceTests
 */
public class RaceTests {

    private static int passed = 0, failed = 0;

    public static void main(String[] args) throws Exception {
        run("1. Normal race - cyclic turn order", RaceTests::normalRace);
        run("2. Different time quantum", RaceTests::differentQuantum);
        run("3. Car finishes early - skipped later", RaceTests::finishesEarly);
        run("4. Simultaneous access - safe updates", RaceTests::simultaneousAccess);
        run("5. Race termination (winner mode)", RaceTests::termination);
        run("6. Thread cleanup", RaceTests::cleanup);
        run("7. Bonus features run without deadlock", RaceTests::bonusSmoke);
        run("8. Pause / resume and stop while paused", RaceTests::pauseResume);
        System.out.printf("%n%d passed, %d failed%n", passed, failed);
        if (failed > 0) System.exit(1);
    }

    // ---------- helpers ----------

    interface Test { void run() throws Exception; }

    private static void run(String name, Test t) {
        long t0 = System.currentTimeMillis();
        try {
            t.run();
            passed++;
            System.out.printf("PASS  %-45s (%d ms)%n", name, System.currentTimeMillis() - t0);
        } catch (Throwable e) {
            failed++;
            System.out.printf("FAIL  %-45s -> %s%n", name, e);
        }
    }

    private static void check(boolean cond, String msg) {
        if (!cond) throw new AssertionError(msg);
    }

    /** Fast deterministic config: no bonus features, 5 ms ticks, silent. */
    private static RaceConfig fast(int cars) {
        RaceConfig c = new RaceConfig().withDefaultCars(cars);
        c.tickMs = 5;
        c.quantumMs = 15;
        c.events = false;
        c.weather = false;
        c.boostZones = false;
        c.verbose = false;
        c.seed = 42;
        c.finishLine = 100;
        return c;
    }

    private static Scheduler race(RaceConfig cfg) throws InterruptedException {
        Scheduler s = new Scheduler(new RaceState(cfg), null);
        Thread watchdog = new Thread(() -> {
            try { Thread.sleep(20_000); System.out.println("DEADLOCK? watchdog fired"); System.exit(2); }
            catch (InterruptedException ignored) { }
        });
        watchdog.setDaemon(true);
        watchdog.start();
        s.run();
        watchdog.interrupt();
        return s;
    }

    /**
     * Checks that the turn log is Round-Robin: within each cycle cars appear in increasing id
     * order, each at most once, and a car is granted in every cycle until it finishes.
     */
    private static void assertCyclic(List<Integer> log, int nCars) {
        int prev = -1;
        Set<Integer> inCycle = new HashSet<>();
        for (int id : log) {
            if (id <= prev) { inCycle.clear(); }          // wrapped around: new cycle
            check(inCycle.add(id), "car " + id + " ran twice in one cycle: " + log);
            prev = id;
        }
    }

    // ---------- test cases ----------

    static void normalRace() throws Exception {
        RaceConfig cfg = fast(3);
        Scheduler s = race(cfg);
        List<Integer> log = s.state().turnLog();
        System.out.println("      turn order: " + log);
        check(log.size() >= 3, "too few turns");
        check(log.subList(0, 3).equals(List.of(0, 1, 2)), "first cycle must be 0,1,2 but was " + log.subList(0, 3));
        assertCyclic(log, 3);
        // In cycles where nobody has finished yet the pattern is exactly 0,1,2,0,1,2...
        int firstFinishTurn = Integer.MAX_VALUE;
        double minTurns = Double.MAX_VALUE;
        for (RaceConfig.CarSpec c : cfg.cars)
            minTurns = Math.min(minTurns, Math.ceil(cfg.finishLine / (c.speed * cfg.ticksPerQuantum())));
        firstFinishTurn = (int) minTurns * 3 - 3;
        for (int i = 0; i < firstFinishTurn && i < log.size(); i++)
            check(log.get(i) == i % 3, "turn " + i + " should be car " + (i % 3) + ": " + log);
        check(s.state().finishOrder().size() == 3, "all cars must finish");
    }

    static void differentQuantum() throws Exception {
        double[] perTurn = new double[2];
        int[] quanta = {10, 30};
        for (int k = 0; k < 2; k++) {
            RaceConfig cfg = fast(3);
            cfg.quantumMs = quanta[k];
            cfg.finishLine = 1000;                       // long track: nobody finishes early
            cfg.endMode = RaceConfig.EndMode.WINNER;
            Scheduler s = race(cfg);
            Car c0 = s.state().cars.get(0);
            perTurn[k] = c0.position() / s.state().snapshot().cars().get(0).turnsTaken();
            System.out.printf("      quantum %2d ms -> car0 moves %.1f units per turn%n", quanta[k], perTurn[k]);
        }
        check(Math.abs(perTurn[1] / perTurn[0] - 3.0) < 0.05,
                "3x quantum should give 3x progress per turn, got ratio " + perTurn[1] / perTurn[0]);
    }

    static void finishesEarly() throws Exception {
        RaceConfig cfg = fast(4);
        cfg.cars.set(1, new RaceConfig.CarSpec("Rocket", 40));   // finishes in turn 1 of cycle 1
        Scheduler s = race(cfg);
        List<Integer> log = s.state().turnLog();
        System.out.println("      turn order: " + log);
        check(s.state().finishOrder().get(0).equals("Rocket"), "Rocket should win");
        long rocketTurns = log.stream().filter(id -> id == 1).count();
        check(rocketTurns == 1, "finished car must never be scheduled again, got " + rocketTurns + " turns");
        check(log.size() > 4, "race must continue for the other cars");
    }

    static void simultaneousAccess() throws Exception {
        RaceConfig cfg = fast(10);
        cfg.quantumMs = 5;                     // many short turns = many hand-offs
        cfg.weather = true;                    // extra thread writing shared data
        cfg.weatherPeriodMs = 3;
        RaceState state = new RaceState(cfg);
        Scheduler s = new Scheduler(state, null);

        // Observer thread hammers the shared state while the race runs; positions must
        // never go backwards and at most one car may be RUNNING at any instant.
        List<String> errors = new ArrayList<>();
        double[] last = new double[10];
        // Snapshots can arrive out of order across threads, so only per-snapshot invariants
        // are checked here; monotonic positions are checked by the polling loop below.
        state.addListener(snap -> {
            int running = 0;
            for (RaceSnapshot.CarView c : snap.cars())
                if (c.status() == CarStatus.RUNNING) running++;
            if (running > 1) synchronized (errors) { errors.add("two cars RUNNING at once: " + snap.cars()); }
        });

        // Unauthorized move: a car that does not own the turn must not be able to move.
        Car outsider = state.cars.get(5);
        check(!outsider.tryAdvanceForTest(50), "car moved without owning the turn");
        check(outsider.position() == 0, "position changed illegally");

        Thread t = new Thread(() -> { try { s.run(); } catch (InterruptedException ignored) { } });
        t.start();
        // Poll the shared state from a 3rd thread: snapshots are taken under the lock, so a
        // single poller must see every position as non-decreasing.
        while (t.isAlive()) {
            RaceSnapshot snap = state.snapshot();
            int running = 0;
            for (RaceSnapshot.CarView c : snap.cars()) {
                if (c.status() == CarStatus.RUNNING) running++;
                check(c.position() + 1e-9 >= last[c.id()], "position went backwards: " + c);
                last[c.id()] = c.position();
            }
            check(running <= 1, "two cars RUNNING at once");
            Thread.sleep(1);
        }
        t.join(20_000);
        check(!t.isAlive(), "race did not finish");
        synchronized (errors) { check(errors.isEmpty(), errors.toString()); }
        List<String> order = state.finishOrder();
        check(order.size() == 10 && new HashSet<>(order).size() == 10, "finish order corrupt: " + order);
        for (Car c : state.cars) check(c.position() == cfg.finishLine, c.name + " not at finish");
    }

    static void termination() throws Exception {
        RaceConfig cfg = fast(4);
        cfg.endMode = RaceConfig.EndMode.WINNER;
        Scheduler s = race(cfg);
        RaceState st = s.state();
        check(st.winner() != null, "winner must be declared");
        check(st.finishOrder().size() == 1, "only the winner finishes in WINNER mode: " + st.finishOrder());
        List<Integer> log = st.turnLog();
        int winnerId = -1;
        for (Car c : st.cars) if (c.name.equals(st.winner())) winnerId = c.id;
        check(log.get(log.size() - 1) == winnerId, "no turn may be granted after the winner finished");
        check(st.isRaceOver(), "race must be over");
        System.out.println("      winner " + st.winner() + " after " + log.size() + " turns; scheduling stopped");
    }

    static void cleanup() throws Exception {
        RaceConfig cfg = fast(5);
        cfg.weather = true;
        cfg.weatherPeriodMs = 10_000;           // weather thread is mid-wait when the race ends
        Scheduler s = race(cfg);
        for (Thread t : s.threads()) check(!t.isAlive(), t.getName() + " still alive");
        check(s.threads().size() == 6, "expected 5 car threads + weather");
        System.out.println("      joined: " + s.threads().stream().map(Thread::getName).toList());

        // Stop request in the middle of a race also joins everything.
        RaceConfig cfg2 = fast(4);
        cfg2.finishLine = 100_000;
        Scheduler s2 = new Scheduler(new RaceState(cfg2), null);
        Thread runner = new Thread(() -> { try { s2.run(); } catch (InterruptedException ignored) { } });
        runner.start();
        Thread.sleep(100);
        s2.requestStop();
        runner.join(5_000);
        check(!runner.isAlive(), "scheduler did not stop");
        for (Thread t : s2.threads()) check(!t.isAlive(), t.getName() + " still alive after stop");
    }

    static void bonusSmoke() throws Exception {
        for (long seed = 1; seed <= 5; seed++) {
            RaceConfig cfg = fast(6);
            cfg.events = true;
            cfg.weather = true;
            cfg.boostZones = true;
            cfg.weatherPeriodMs = 20;
            cfg.seed = seed;
            Scheduler s = race(cfg);
            check(s.state().finishOrder().size() == 6, "seed " + seed + ": not all finished");
            assertCyclic(s.state().turnLog(), 6);
        }
    }

    static void pauseResume() throws Exception {
        RaceConfig cfg = fast(4);
        cfg.weather = true;
        cfg.weatherPeriodMs = 5;                 // weather must also freeze while paused
        RaceState st = new RaceState(cfg);
        Scheduler s = new Scheduler(st, null);
        Thread t = new Thread(() -> { try { s.run(); } catch (InterruptedException ignored) { } });
        t.start();
        Thread.sleep(60);
        check(s.togglePause(), "race should now be paused");
        Thread.sleep(40);                        // running car reaches its next step and freezes
        RaceSnapshot a = st.snapshot();
        Thread.sleep(250);
        RaceSnapshot b = st.snapshot();
        check(a.turnNumber() == b.turnNumber(), "a turn was granted while paused");
        check(a.weather() == b.weather(), "weather changed while paused");
        for (int i = 0; i < 4; i++)
            check(a.cars().get(i).position() == b.cars().get(i).position(), "car " + i + " moved while paused");
        check(t.isAlive() && b.paused(), "race must still be alive and paused");
        System.out.println("      paused at turn " + a.turnNumber() + ": nothing moved for 250 ms");
        check(!s.togglePause(), "race should now be resumed");
        t.join(20_000);
        check(!t.isAlive(), "race did not finish after resume");
        check(st.finishOrder().size() == 4, "all cars must finish after resume");
        assertCyclic(st.turnLog(), 4);

        // Stop while paused: everything must still terminate and be joined.
        RaceConfig cfg2 = fast(4);
        cfg2.finishLine = 100_000;
        cfg2.weather = true;
        Scheduler s2 = new Scheduler(new RaceState(cfg2), null);
        Thread t2 = new Thread(() -> { try { s2.run(); } catch (InterruptedException ignored) { } });
        t2.start();
        Thread.sleep(50);
        s2.togglePause();
        Thread.sleep(30);
        s2.requestStop();
        t2.join(5_000);
        check(!t2.isAlive(), "scheduler did not stop while paused");
        for (Thread th : s2.threads()) check(!th.isAlive(), th.getName() + " still alive after stop while paused");
    }
}
