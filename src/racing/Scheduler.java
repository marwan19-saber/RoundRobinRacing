package racing;

import java.util.ArrayList;
import java.util.List;
import java.util.Random;

/**
 * The Round-Robin scheduler. Runs on the main thread (call {@link #run()} directly).
 *
 * <p>Algorithm, per cycle: walk the cars in fixed cyclic order (id 0, 1, 2, ...). Skip finished
 * cars. For each eligible car: set {@code currentTurn = id}, {@code turnDone = false}, signal
 * {@code turnGranted}, then wait on {@code turnCompleted} until the car reports its quantum is
 * used up. Repeat cycles until every car finished (FULL) or the first car finished (WINNER), or
 * {@link #requestStop()} was called.
 */
public class Scheduler {

    private final RaceState state;
    private final List<Thread> carThreads = new ArrayList<>();
    private WeatherThread weatherThread;
    private final Random rng;
    private final ConsoleRenderer console;

    public Scheduler(RaceState state, ConsoleRenderer console) {
        this.state = state;
        this.console = console;
        this.rng = new Random(state.config.seed);
        RaceConfig cfg = state.config;
        for (int i = 0; i < cfg.cars.size(); i++) {
            RaceConfig.CarSpec spec = cfg.cars.get(i);
            state.cars.add(new Car(i, spec.name, spec.speed, state));
        }
    }

    public RaceState state() {
        return state;
    }

    /** Threads created by this scheduler (cars + weather). Used by the cleanup test. */
    public List<Thread> threads() {
        List<Thread> all = new ArrayList<>(carThreads);
        if (weatherThread != null) all.add(weatherThread);
        return all;
    }

    /** Runs the whole race on the calling thread and returns when every thread is joined. */
    public void run() throws InterruptedException {
        // Step 1-2: create one thread per car (plus the optional weather thread).
        for (Car c : state.cars) {
            Thread t = new Thread(c, "car-" + c.name);
            carThreads.add(t);
            t.start();
        }
        if (state.config.weather) {
            weatherThread = new WeatherThread(state, state.config.seed + 1);
            weatherThread.start();
        }
        state.fireUpdate();

        boolean done = false;
        while (!done) {
            state.lock.lock();
            try {
                if (state.raceOver) break;
                state.cycle++;
                state.log("===== CYCLE " + state.cycle + " =====");
            } finally {
                state.lock.unlock();
            }

            for (Car car : state.cars) {
                if (!grantTurn(car)) { done = true; break; }
                if (console != null) console.render(state.snapshot());
            }

            state.lock.lock();
            try {
                if (allFinished() || state.raceOver) done = true;
            } finally {
                state.lock.unlock();
            }
        }

        // Step 7-8: end the race, wake every waiting thread and join them.
        state.lock.lock();
        try {
            state.raceOver = true;
            state.currentTurn = -1;
            state.log("RACE OVER");
            state.turnGranted.signalAll();
            state.raceEnded.signalAll();
            state.resumed.signalAll();
        } finally {
            state.lock.unlock();
        }
        for (Thread t : carThreads) t.join();
        if (weatherThread != null) weatherThread.join();
        state.fireUpdate();
    }

    /**
     * Grants one quantum to {@code car} if it is eligible. Returns false if scheduling must stop.
     */
    private boolean grantTurn(Car car) throws InterruptedException {
        state.lock.lock();
        try {
            if (state.raceOver) return false;
            if (car.status == CarStatus.FINISHED) return true;   // finished cars are skipped

            if (car.status == CarStatus.BLOCKED) {
                car.status = CarStatus.WAITING;                   // penalty already served
            } else if (state.config.events && rollEvent(car)) {
                return true;                                      // obstacle: car loses this turn
            }

            // A pause holds the scheduler here: no context switch until resumed.
            if (!state.awaitNotPaused()) return false;

            // Step 3-4: select this car and signal it.
            state.turnNumber++;
            state.turnLog.add(car.id);
            state.currentTurn = car.id;
            state.turnDone = false;
            state.turnGranted.signalAll();

            // Step 6: wait (blocked, not spinning) until the car yields.
            while (!state.turnDone) {
                state.turnCompleted.await();
            }
            state.currentTurn = -1;
            car.turnFactor = 1.0;

            if (car.status == CarStatus.FINISHED && state.winner == null) {
                state.winner = car.name;
                state.log("WINNER: " + car.name + "!");
                if (state.config.endMode == RaceConfig.EndMode.WINNER) {
                    state.log("End mode WINNER: simulation stops now.");
                    state.raceOver = true;
                }
            }
        } finally {
            state.lock.unlock();
        }
        state.fireUpdate();
        return !state.isRaceOver();
    }

    /**
     * Random per-turn event (bonus). Sets car.turnFactor. Returns true if the car hits an
     * obstacle and must skip this turn. Caller holds the lock.
     */
    private boolean rollEvent(Car car) {
        double r = rng.nextDouble();
        if (r < 0.07) {
            car.status = CarStatus.BLOCKED;
            state.log(String.format("%-7s hits an OBSTACLE and loses this turn", car.name));
            return true;
        } else if (r < 0.17) {
            car.turnFactor = 1.5;
            state.log(String.format("%-7s gets a NITRO BOOST (x1.5 this turn)", car.name));
        } else if (r < 0.22) {
            car.turnFactor = 0.5;
            state.log(String.format("%-7s has a BREAKDOWN (x0.5 this turn)", car.name));
        } else {
            car.turnFactor = 1.0;
        }
        return false;
    }

    private boolean allFinished() {
        for (Car c : state.cars) if (c.status != CarStatus.FINISHED) return false;
        return true;
    }

    /** Pauses or resumes the race from another thread (e.g. GUI). Returns the new paused state. */
    public boolean togglePause() {
        boolean now;
        state.lock.lock();
        try {
            if (state.raceOver) return state.paused;
            state.paused = !state.paused;
            state.log(state.paused ? "Race PAUSED" : "Race RESUMED");
            if (!state.paused) state.resumed.signalAll();
            now = state.paused;
        } finally {
            state.lock.unlock();
        }
        state.fireUpdate();
        return now;
    }

    /** Stops the race from another thread (e.g. GUI Stop button). The running car ends its turn first. */
    public void requestStop() {
        state.lock.lock();
        try {
            if (!state.raceOver) {
                state.raceOver = true;
                state.log("Race STOPPED by user");
                state.raceEnded.signalAll();
                state.resumed.signalAll();   // a paused race can be stopped too
            }
        } finally {
            state.lock.unlock();
        }
    }
}
