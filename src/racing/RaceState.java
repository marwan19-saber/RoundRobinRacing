package racing;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Deque;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.locks.Condition;
import java.util.concurrent.locks.ReentrantLock;

/**
 * All data shared between the scheduler (main thread), the car threads and the weather thread.
 *
 * <p>Every mutable field below is guarded by {@link #lock}. Two condition variables carry the
 * turn hand-off:
 * <ul>
 *   <li>{@link #turnGranted}: scheduler signals it after setting {@code currentTurn}; car threads
 *       wait on it until {@code currentTurn == myId && !turnDone} (or the race is over).</li>
 *   <li>{@link #turnCompleted}: the running car signals it after setting {@code turnDone = true};
 *       the scheduler waits on it.</li>
 * </ul>
 * No thread busy-waits: all waiting is done with {@link Condition#await()}.
 */
public class RaceState {

    public final ReentrantLock lock = new ReentrantLock(true);
    public final Condition turnGranted = lock.newCondition();
    public final Condition turnCompleted = lock.newCondition();
    /** Signalled when the race ends, so the weather thread wakes from its timed wait. */
    public final Condition raceEnded = lock.newCondition();
    /** Signalled when the race is resumed (or ends), waking threads that froze on a pause. */
    public final Condition resumed = lock.newCondition();

    public final RaceConfig config;
    public final List<Car> cars = new ArrayList<>();

    // ---- shared, guarded by lock ----
    int currentTurn = -1;          // id of the car allowed to move, -1 = nobody
    boolean turnDone = true;       // set by the running car when its quantum is used up
    boolean raceOver = false;
    boolean paused = false;        // user pause: no new turns, the running car freezes between steps
    int cycle = 0;
    int turnNumber = 0;
    Weather weather = Weather.CLEAR;
    String winner = null;
    final List<String> finishOrder = new ArrayList<>();
    /** Every turn grant in order (car ids). Used by the tests to verify the cyclic order. */
    final List<Integer> turnLog = new ArrayList<>();
    private final Deque<String> recentLog = new ArrayDeque<>();
    private static final int LOG_KEEP = 8;

    private final List<RaceListener> listeners = new CopyOnWriteArrayList<>();

    public RaceState(RaceConfig config) {
        this.config = config;
    }

    public void addListener(RaceListener l) {
        listeners.add(l);
    }

    /** Appends a log line and prints it. Caller must hold the lock (keeps output ordered). */
    void log(String msg) {
        String line = String.format("[cycle %2d | turn %3d] %s", cycle, turnNumber, msg);
        recentLog.addLast(line);
        while (recentLog.size() > LOG_KEEP) recentLog.removeFirst();
        if (config.verbose) System.out.println(line);
    }

    /** Builds an immutable copy of the shared state. Takes the lock itself. */
    public RaceSnapshot snapshot() {
        lock.lock();
        try {
            List<RaceSnapshot.CarView> views = new ArrayList<>(cars.size());
            for (Car c : cars) {
                views.add(new RaceSnapshot.CarView(c.id, c.name, c.speed, c.position,
                        c.status, c.turnsTaken, c.turnFactor));
            }
            return new RaceSnapshot(cycle, turnNumber, currentTurn, weather, config.finishLine,
                    config.quantumMs, Collections.unmodifiableList(views),
                    List.copyOf(finishOrder), winner, raceOver, List.copyOf(recentLog), paused);
        } finally {
            lock.unlock();
        }
    }

    /** Notifies listeners. Must be called WITHOUT holding the lock. */
    void fireUpdate() {
        if (listeners.isEmpty()) return;
        RaceSnapshot s = snapshot();
        for (RaceListener l : listeners) l.onRaceUpdate(s);
    }

    // ---- read-only accessors for tests and renderers (take the lock) ----

    public List<Integer> turnLog() {
        lock.lock();
        try { return List.copyOf(turnLog); } finally { lock.unlock(); }
    }

    public List<String> finishOrder() {
        lock.lock();
        try { return List.copyOf(finishOrder); } finally { lock.unlock(); }
    }

    public String winner() {
        lock.lock();
        try { return winner; } finally { lock.unlock(); }
    }

    public boolean isPaused() {
        lock.lock();
        try { return paused; } finally { lock.unlock(); }
    }

    /**
     * Blocks while the race is paused. Caller holds the lock. Returns false if the race ended
     * meanwhile. await() releases the lock, so the pause costs no CPU (no busy waiting).
     */
    boolean awaitNotPaused() throws InterruptedException {
        while (paused && !raceOver) resumed.await();
        return !raceOver;
    }

    public boolean isRaceOver() {
        lock.lock();
        try { return raceOver; } finally { lock.unlock(); }
    }
}
