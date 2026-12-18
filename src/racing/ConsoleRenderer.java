package racing;

/** Text output: initial configuration, the track after every turn, and the final results. */
public class ConsoleRenderer {

    private static final int TRACK_WIDTH = 50;

    public void printConfig(RaceConfig cfg) {
        System.out.println("==================================================================");
        System.out.println("              ROUND-ROBIN RACING GAME  -  CSE233");
        System.out.println("==================================================================");
        System.out.printf("Finish line      : %.0f units%n", cfg.finishLine);
        System.out.printf("Time quantum     : %d ms per turn (= %d movement ticks of %d ms)%n",
                cfg.quantumMs, cfg.ticksPerQuantum(), cfg.tickMs);
        System.out.printf("End condition    : %s%n", cfg.endMode == RaceConfig.EndMode.FULL
                ? "all cars finish the race"
                : "simulation stops immediately after the winner is identified");
        System.out.printf("Random events    : %s%n", cfg.events ? "on (obstacle / nitro / breakdown)" : "off");
        System.out.printf("Weather thread   : %s%n", cfg.weather ? "on (every " + cfg.weatherPeriodMs + " ms)" : "off");
        System.out.printf("Boost zones      : %s%n", cfg.boostZones ? "on (40-50%, 70-75% of track, x1.5)" : "off");
        System.out.printf("Seed             : %d%n", cfg.seed);
        System.out.println("------------------------------------------------------------------");
        System.out.println(" ID  Car      Speed/tick  Start pos  Max per quantum");
        for (int i = 0; i < cfg.cars.size(); i++) {
            RaceConfig.CarSpec c = cfg.cars.get(i);
            System.out.printf(" %2d  %-8s %6.1f      %6.1f     %6.1f%n",
                    i, c.name, c.speed, 0.0, c.speed * cfg.ticksPerQuantum());
        }
        System.out.println("==================================================================");
    }

    /** Draws the track. */
    public void render(RaceSnapshot s) {
        StringBuilder sb = new StringBuilder();
        sb.append(String.format("%n--- Cycle %d | Turn %d | Weather: %s ---%n",
                s.cycle(), s.turnNumber(), s.weather().label));
        for (RaceSnapshot.CarView c : s.cars()) {
            int filled = (int) Math.round(c.position() / s.finishLine() * TRACK_WIDTH);
            sb.append(String.format(" %-7s |%s%s%s| %5.1f  %s%n",
                    c.name(),
                    "=".repeat(Math.max(0, filled - 1)),
                    filled > 0 ? ">" : "",
                    " ".repeat(TRACK_WIDTH - filled),
                    c.position(),
                    c.status()));
        }
        System.out.print(sb);
    }

    public void printResults(RaceSnapshot s) {
        System.out.println();
        System.out.println("==================================================================");
        System.out.println("                         FINAL RESULTS");
        System.out.println("==================================================================");
        System.out.println("Winner: " + (s.winner() == null ? "none (race stopped)" : s.winner()));
        System.out.println("Total cycles: " + s.cycle() + ", total turns: " + s.turnNumber());
        System.out.println();
        System.out.println(" Place  Car      Final position  Turns  Status");
        int place = 1;
        for (String name : s.finishOrder()) {
            RaceSnapshot.CarView c = find(s, name);
            System.out.printf("  %2d    %-8s %8.1f        %3d    %s%n",
                    place++, name, c.position(), c.turnsTaken(), c.status());
        }
        for (RaceSnapshot.CarView c : s.cars()) {
            if (!s.finishOrder().contains(c.name())) {
                System.out.printf("  --    %-8s %8.1f        %3d    %s (did not finish)%n",
                        c.name(), c.position(), c.turnsTaken(), c.status());
            }
        }
        System.out.println("==================================================================");
    }

    private static RaceSnapshot.CarView find(RaceSnapshot s, String name) {
        for (RaceSnapshot.CarView c : s.cars()) if (c.name().equals(name)) return c;
        throw new IllegalStateException(name);
    }
}
