package racing;

/**
 * Observer for race updates. Called from scheduler, car and weather threads, never while
 * the race lock is held. Implementations must be thread-safe (the GUI hands off to the
 * Swing event thread with SwingUtilities.invokeLater).
 */
public interface RaceListener {
    void onRaceUpdate(RaceSnapshot snapshot);
}
