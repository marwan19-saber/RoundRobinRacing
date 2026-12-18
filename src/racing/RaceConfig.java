package racing;

import java.util.ArrayList;
import java.util.List;

/**
 * Race configuration. The time quantum is measured in MILLISECONDS of wall-clock time.
 * A car moves once every {@code tickMs} milliseconds while it holds the turn, so one
 * quantum gives a car {@code quantumMs / tickMs} movement steps.
 */
public class RaceConfig {

    /** Static description of one car before the race starts. */
    public static class CarSpec {
        public final String name;
        public final double speed; // base movement units per tick

        public CarSpec(String name, double speed) {
            this.name = name;
            this.speed = speed;
        }
    }

    /** What happens after the winner crosses the line. */
    public enum EndMode {
        FULL,    // keep scheduling until every car has finished (default)
        WINNER   // stop immediately after the first car finishes
    }

    public final List<CarSpec> cars = new ArrayList<>();
    public double finishLine = 200;   // ~20 s race at the default 300 ms quantum
    public int quantumMs = 300;
    public int tickMs = 100;
    public EndMode endMode = EndMode.FULL;

    // Bonus features
    public boolean events = true;        // random obstacles / boosts / breakdowns
    public boolean weather = true;       // weather thread
    public boolean boostZones = true;    // fixed boost zones on the track
    public int weatherPeriodMs = 1500;   // how often the weather thread re-rolls
    public long seed = System.currentTimeMillis();
    public boolean verbose = true;       // print per-turn log lines to the console

    public static final String[] DEFAULT_NAMES =
            {"Falcon", "Viper", "Comet", "Blaze", "Storm", "Rocket", "Shadow", "Bolt", "Nova", "Titan"};
    public static final double[] DEFAULT_SPEEDS = {5, 4, 6, 4.5, 5.5, 3.5, 6.5, 3, 5, 4};

    /** Adds {@code n} cars with default names and speeds. */
    public RaceConfig withDefaultCars(int n) {
        cars.clear();
        for (int i = 0; i < n; i++) {
            String name = i < DEFAULT_NAMES.length ? DEFAULT_NAMES[i] : "Car" + (i + 1);
            double speed = DEFAULT_SPEEDS[i % DEFAULT_SPEEDS.length];
            cars.add(new CarSpec(name, speed));
        }
        return this;
    }

    /** Ticks per quantum, never less than one. */
    public int ticksPerQuantum() {
        return Math.max(1, quantumMs / tickMs);
    }

    /** Throws if the configuration breaks a project requirement. */
    public void validate() {
        if (cars.size() < 3) throw new IllegalArgumentException("At least 3 cars are required");
        if (quantumMs <= 0) throw new IllegalArgumentException("Quantum must be > 0 ms");
        if (tickMs <= 0) throw new IllegalArgumentException("Tick must be > 0 ms");
        if (finishLine <= 0) throw new IllegalArgumentException("Finish line must be > 0");
        for (CarSpec c : cars) {
            if (c.speed <= 0) throw new IllegalArgumentException("Speed of " + c.name + " must be > 0");
        }
    }
}
