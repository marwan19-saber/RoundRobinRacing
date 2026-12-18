package racing;

/**
 * One racing car = one thread.
 *
 * <p>Movement rule: while the car holds the turn it moves once every {@code tickMs}
 * milliseconds, {@code quantumMs / tickMs} times per turn. Each step is
 * {@code speed * weather.factor * turnFactor * zoneFactor} units, where turnFactor comes from a
 * random event (boost 1.5, breakdown 0.5, normal 1.0) and zoneFactor is 1.5 inside a boost zone.
 *
 * <p>All fields except the final ones are shared with the scheduler and renderers and are
 * guarded by {@code state.lock}.
 */
public class Car implements Runnable {

    /** Track sections (as fractions of the finish line) that multiply movement by 1.5. */
    public static final double[][] BOOST_ZONES = {{0.40, 0.50}, {0.70, 0.75}};
    public static final double ZONE_FACTOR = 1.5;

    public final int id;
    public final String name;
    public final double speed;
    private final RaceState state;

    // ---- guarded by state.lock ----
    double position = 0;
    CarStatus status = CarStatus.WAITING;
    int turnsTaken = 0;
    double turnFactor = 1.0;   // set by the scheduler before granting a turn
    private Weather lastSeenWeather;

    public Car(int id, String name, double speed, RaceState state) {
        this.id = id;
        this.name = name;
        this.speed = speed;
        this.state = state;
    }

    @Override
    public void run() {
        while (true) {
            // 1. Block until the scheduler grants this car a turn (no busy waiting).
            state.lock.lock();
            try {
                while ((state.currentTurn != id || state.turnDone) && !state.raceOver) {
                    state.turnGranted.await();
                }
                if (state.raceOver) return;          // safe exit for the join in Scheduler
                status = CarStatus.RUNNING;
                turnsTaken++;
                lastSeenWeather = state.weather;
                state.log(String.format("%-7s START turn  (pos %5.1f, x%.1f, %s)",
                        name, position, turnFactor, state.weather.label));
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                return;
            } finally {
                state.lock.unlock();
            }
            state.fireUpdate();

            // 2. Drive for one quantum, then 3. yield.
            if (!drive()) return;
            state.fireUpdate();
        }
    }

    /** Uses up one quantum. Returns false if the thread was interrupted. */
    private boolean drive() {
        int ticks = state.config.ticksPerQuantum();
        for (int t = 0; t < ticks; t++) {
            try {
                Thread.sleep(state.config.tickMs);    // simulated driving time, lock NOT held
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                endTurn();
                return false;
            }
            boolean finished;
            state.lock.lock();
            try {
                try {
                    state.awaitNotPaused();          // pause freezes the car mid-quantum, without spinning
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    endTurn();                       // ReentrantLock: safe to re-lock inside endTurn()
                    return false;
                }
                if (state.weather != lastSeenWeather) {   // weather thread changed it mid-turn
                    lastSeenWeather = state.weather;
                    state.log(String.format("%-7s notices weather -> %s", name, state.weather.label));
                }
                finished = advance(step());
            } finally {
                state.lock.unlock();
            }
            state.fireUpdate();
            if (finished) break;
        }
        endTurn();
        return true;
    }

    /** Movement for one tick. Caller holds the lock. */
    private double step() {
        double zone = 1.0;
        if (state.config.boostZones) {
            double frac = position / state.config.finishLine;
            for (double[] z : BOOST_ZONES) {
                if (frac >= z[0] && frac < z[1]) zone = ZONE_FACTOR;
            }
        }
        return speed * state.weather.factor * turnFactor * zone;
    }

    /**
     * Moves the car by {@code delta}. Only succeeds when this car owns the active turn, which
     * enforces "only the car whose turn is active can update its position".
     * Caller must hold the lock. Returns true if the car just finished.
     */
    boolean advance(double delta) {
        if (!state.lock.isHeldByCurrentThread())
            throw new IllegalStateException("advance() called without holding the race lock");
        if (state.currentTurn != id || state.turnDone || status != CarStatus.RUNNING) return false;
        position = Math.min(state.config.finishLine, position + delta);
        if (position >= state.config.finishLine) {
            status = CarStatus.FINISHED;
            state.finishOrder.add(name);
            state.log(String.format("%-7s *** FINISHED in place %d ***", name, state.finishOrder.size()));
            return true;
        }
        return false;
    }

    /** Test hook: tries to move while possibly NOT holding the turn. Takes the lock. */
    public boolean tryAdvanceForTest(double delta) {
        state.lock.lock();
        try {
            double before = position;
            advance(delta);
            return position != before;
        } finally {
            state.lock.unlock();
        }
    }

    /** Marks the turn as done and wakes the scheduler. */
    private void endTurn() {
        state.lock.lock();
        try {
            if (status == CarStatus.RUNNING) status = CarStatus.WAITING;
            state.log(String.format("%-7s END   turn  (pos %5.1f)", name, position));
            state.turnDone = true;
            state.turnCompleted.signal();
        } finally {
            state.lock.unlock();
        }
    }

    // ---- lock-taking getters for tests ----
    public double position() {
        state.lock.lock();
        try { return position; } finally { state.lock.unlock(); }
    }

    public CarStatus status() {
        state.lock.lock();
        try { return status; } finally { state.lock.unlock(); }
    }
}
