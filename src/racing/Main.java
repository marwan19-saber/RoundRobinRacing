package racing;

import java.util.Scanner;

/** Entry point. The main thread becomes the Round-Robin scheduler. */
public class    Main {

    public static void main(String[] args) throws InterruptedException {
        RaceConfig cfg;
        boolean gui = false;
        try {
            cfg = new RaceConfig().withDefaultCars(4);
            if (args.length == 0) {
                interactive(cfg);
            } else {
                gui = parseArgs(args, cfg);
            }
            cfg.validate();
        } catch (IllegalArgumentException e) {
            System.err.println("Error: " + e.getMessage());
            System.err.println("Run with --help for usage.");
            System.exit(1);
            return;
        }

        ConsoleRenderer console = new ConsoleRenderer();
        console.printConfig(cfg);

        RaceWindow window = null;
        for (int race = 1; ; race++) {
            // Every race gets fresh shared state and fresh threads: a finished Java thread cannot be restarted.
            RaceState state = new RaceState(cfg);
            Scheduler scheduler = new Scheduler(state, cfg.verbose ? console : null);
            if (gui) {
                if (window == null) {
                    window = RaceWindow.attach(scheduler);   // Swing view; the scheduler still runs on this thread
                    Thread.sleep(800);                       // let the window appear before the start
                } else {
                    window.bind(scheduler);
                }
            }

            long t0 = System.currentTimeMillis();
            scheduler.run();
            long ms = System.currentTimeMillis() - t0;

            console.printResults(state.snapshot());
            System.out.printf("Race %d: all %d threads joined. Race time %.1f s.%n",
                    race, scheduler.threads().size(), ms / 1000.0);

            // Console mode runs one race; the GUI waits for "New race" or for the window to close.
            if (!gui || !window.awaitNewRace()) break;
            cfg.seed = System.nanoTime();   // different random events, so another car can win
            System.out.println();
            console.printConfig(cfg);
        }
    }

    private static boolean parseArgs(String[] args, RaceConfig cfg) {
        boolean gui = false;
        String[] names = null;
        String[] speeds = null;
        int n = -1;
        for (int i = 0; i < args.length; i++) {
            String a = args[i];
            switch (a) {
                case "--help", "-h" -> { usage(); System.exit(0); }
                case "-i", "--interactive" -> interactive(cfg);
                case "--gui" -> gui = true;
                case "--cars" -> n = Integer.parseInt(need(args, ++i, a));
                case "--names" -> names = need(args, ++i, a).split(",");
                case "--speeds" -> speeds = need(args, ++i, a).split(",");
                case "--quantum" -> cfg.quantumMs = Integer.parseInt(need(args, ++i, a));
                case "--tick" -> cfg.tickMs = Integer.parseInt(need(args, ++i, a));
                case "--finish" -> cfg.finishLine = Double.parseDouble(need(args, ++i, a));
                case "--mode" -> cfg.endMode = RaceConfig.EndMode.valueOf(need(args, ++i, a).toUpperCase());
                case "--weather-period" -> cfg.weatherPeriodMs = Integer.parseInt(need(args, ++i, a));
                case "--seed" -> cfg.seed = Long.parseLong(need(args, ++i, a));
                case "--no-events" -> cfg.events = false;
                case "--no-weather" -> cfg.weather = false;
                case "--no-zones" -> cfg.boostZones = false;
                case "--classic" -> { cfg.events = false; cfg.weather = false; cfg.boostZones = false; }
                case "--quiet" -> cfg.verbose = false;
                default -> throw new IllegalArgumentException("Unknown option " + a);
            }
        }
        if (names != null) n = names.length;
        if (n > 0) cfg.withDefaultCars(n);
        for (int i = 0; names != null && i < names.length; i++)
            cfg.cars.set(i, new RaceConfig.CarSpec(names[i].trim(), cfg.cars.get(i).speed));
        if (speeds != null) {
            if (speeds.length != cfg.cars.size())
                throw new IllegalArgumentException("--speeds needs one value per car");
            for (int i = 0; i < speeds.length; i++)
                cfg.cars.set(i, new RaceConfig.CarSpec(cfg.cars.get(i).name, Double.parseDouble(speeds[i].trim())));
        }
        return gui;
    }

    private static String need(String[] args, int i, String opt) {
        if (i >= args.length) throw new IllegalArgumentException(opt + " needs a value");
        return args[i];
    }

    /** Asks for the main settings; Enter keeps the default. */
    private static void interactive(RaceConfig cfg) {
        Scanner in = new Scanner(System.in);
        System.out.println("Round-Robin Racing setup (press Enter to keep the default)");
        int n = askInt(in, "Number of cars (>= 3)", cfg.cars.size());
        cfg.withDefaultCars(n);
        cfg.quantumMs = askInt(in, "Time quantum in milliseconds", cfg.quantumMs);
        cfg.finishLine = askInt(in, "Finish line distance (units)", (int) cfg.finishLine);
        String mode = ask(in, "Let all cars finish? (y/n)", "y");
        cfg.endMode = mode.toLowerCase().startsWith("n") ? RaceConfig.EndMode.WINNER : RaceConfig.EndMode.FULL;
        String bonus = ask(in, "Enable weather, events and boost zones? (y/n)", "y");
        boolean on = !bonus.toLowerCase().startsWith("n");
        cfg.events = on; cfg.weather = on; cfg.boostZones = on;
    }

    private static int askInt(Scanner in, String q, int def) {
        while (true) {
            String s = ask(in, q, String.valueOf(def));
            try {
                return Integer.parseInt(s);
            } catch (NumberFormatException e) {
                System.out.println("  Please enter a whole number.");
            }
        }
    }

    private static String ask(Scanner in, String q, String def) {
        System.out.print("  " + q + " [" + def + "]: ");
        if (!in.hasNextLine()) return def;
        String s = in.nextLine().trim();
        return s.isEmpty() ? def : s;
    }

    private static void usage() {
        System.out.println("""
            Usage: java -cp out racing.Main [options]     (no options = interactive setup)
              --cars N            number of cars (default 4, minimum 3)
              --names A,B,C       car names (sets the number of cars)
              --speeds 5,4,6      base speed per car, units per tick
              --quantum MS        time quantum in milliseconds (default 300)
              --tick MS           movement tick in milliseconds (default 100)
              --finish U          finish-line distance in units (default 200)
              --mode full|winner  full = all cars finish; winner = stop at first finisher
              --no-events         disable obstacles / nitro / breakdowns
              --no-weather        disable the weather thread
              --no-zones          disable boost zones
              --classic           disable all bonus features
              --weather-period MS weather change period (default 1500)
              --seed S            random seed for reproducible races
              --gui               open the animated Swing window
              --quiet             no per-turn console output
              -i                  interactive setup
            """);
    }
}
