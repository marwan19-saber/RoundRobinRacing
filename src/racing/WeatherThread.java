package racing;

import java.util.Random;
import java.util.concurrent.TimeUnit;

/**
 * Bonus: a separate thread that changes the weather every {@code weatherPeriodMs}.
 * It writes {@code state.weather} under the race lock; car threads read it on every tick and
 * log when they notice a change. It sleeps with a timed wait on {@code raceEnded}, so the end
 * of the race wakes it immediately instead of waiting out the period.
 */
public class WeatherThread extends Thread {

    private final RaceState state;
    private final Random rng;

    public WeatherThread(RaceState state, long seed) {
        super("weather");
        this.state = state;
        this.rng = new Random(seed);
    }

    @Override
    public void run() {
        long periodNs = TimeUnit.MILLISECONDS.toNanos(state.config.weatherPeriodMs);
        while (true) {
            state.lock.lock();
            try {
                long remaining = periodNs;
                while (!state.raceOver && remaining > 0) {
                    remaining = state.raceEnded.awaitNanos(remaining);
                }
                if (!state.awaitNotPaused()) return;   // no weather changes while paused
                Weather next = pick();
                if (next != state.weather) {
                    state.weather = next;
                    state.log("WEATHER changes to " + next.label
                            + " (speed x" + next.factor + ")");
                }
            } catch (InterruptedException e) {
                return;
            } finally {
                state.lock.unlock();
            }
            state.fireUpdate();
        }
    }

    /** 50% clear, 30% rain, 20% fog. */
    private Weather pick() {
        double r = rng.nextDouble();
        if (r < 0.5) return Weather.CLEAR;
        if (r < 0.8) return Weather.RAIN;
        return Weather.FOG;
    }
}
