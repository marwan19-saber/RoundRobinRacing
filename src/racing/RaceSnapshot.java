package racing;

import java.util.List;

/**
 * Immutable copy of the shared race state, taken while holding the race lock.
 * Renderers (console, GUI) read snapshots only, so they never touch shared data directly.
 */
public record RaceSnapshot(
        int cycle,                 // current Round-Robin cycle (1-based, 0 before start)
        int turnNumber,            // total turns granted so far
        int currentTurnId,         // id of the car holding the turn, -1 if none
        Weather weather,
        double finishLine,
        int quantumMs,
        List<CarView> cars,        // in Round-Robin order
        List<String> finishOrder,  // car names in finishing order
        String winner,             // null until someone finishes
        boolean raceOver,
        List<String> recentLog,    // last few log lines, newest last
        boolean paused             // user pause is active
) {
    /**
     * Read-only view of one car. turnFactor is this turn's random event:
     * 1.5 nitro boost, 0.5 breakdown, 1.0 normal.
     */
    public record CarView(int id, String name, double speed, double position,
                          CarStatus status, int turnsTaken, double turnFactor) { }
}
