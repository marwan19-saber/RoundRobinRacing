#include "racing.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(void) {
    puts("Usage: round_robin_racing [options]     (no options = interactive setup)\n"
         "  --cars N            number of cars (default 4, minimum 3)\n"
         "  --names A,B,C       car names (sets the number of cars)\n"
         "  --speeds 5,4,6      base speed per car, units per tick\n"
         "  --quantum MS        time quantum in milliseconds (default 300)\n"
         "  --tick MS           movement tick in milliseconds (default 100)\n"
         "  --finish U          finish-line distance in units (default 200)\n"
         "  --mode full|winner  full = all cars finish; winner = stop at first finisher\n"
         "  --no-events         disable obstacles / nitro / breakdowns\n"
         "  --no-weather        disable the weather thread\n"
         "  --no-zones          disable boost zones\n"
         "  --classic           disable all bonus features\n"
         "  --weather-period MS weather change period (default 1500)\n"
         "  --seed S            random seed for reproducible races\n"
         "  --gui               open the animated Win32 GUI window\n"
         "  --quiet             no per-turn console output\n"
         "  -i, --interactive   interactive setup\n"
         "  -h, --help          show this help");
}

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) s[--len] = '\0';
    return s;
}

static bool ask_line(const char *prompt, const char *def, char *buf, size_t size) {
    printf("  %s [%s]: ", prompt, def);
    fflush(stdout);
    if (!fgets(buf, (int)size, stdin)) {
        snprintf(buf, size, "%s", def);
        return false;
    }
    char *t = trim(buf);
    if (*t == '\0') {
        snprintf(buf, size, "%s", def);
    } else if (t != buf) {
        memmove(buf, t, strlen(t) + 1);
    }
    return true;
}

static int ask_int(const char *prompt, int def) {
    char def_str[32];
    char buf[64];
    snprintf(def_str, sizeof(def_str), "%d", def);
    for (;;) {
        ask_line(prompt, def_str, buf, sizeof(buf));
        char *end = NULL;
        errno = 0;
        long val = strtol(buf, &end, 10);
        if (errno == 0 && end != buf && *end == '\0') return (int)val;
        puts("  Please enter a whole number.");
    }
}

static void interactive(RaceConfig *cfg) {
    char buf[64];
    puts("Round-Robin Racing setup (press Enter to keep the default)");
    int n = ask_int("Number of cars (>= 3)", cfg->car_count);
    config_with_default_cars(cfg, n);
    cfg->quantum_ms = ask_int("Time quantum in milliseconds", cfg->quantum_ms);
    cfg->finish_line = (double)ask_int("Finish line distance (units)", (int)cfg->finish_line);
    ask_line("Let all cars finish? (y/n)", "y", buf, sizeof(buf));
    cfg->end_mode = (buf[0] == 'n' || buf[0] == 'N') ? END_WINNER : END_FULL;
    ask_line("Enable weather, events and boost zones? (y/n)", "y", buf, sizeof(buf));
    bool on = !(buf[0] == 'n' || buf[0] == 'N');
    cfg->events = on;
    cfg->weather = on;
    cfg->boost_zones = on;
}

static const char *need_val(int argc, char **argv, int *i, const char *opt) {
    if (*i + 1 >= argc) {
        fprintf(stderr, "Error: %s needs a value\n", opt);
        exit(1);
    }
    return argv[++(*i)];
}

static int split_csv(const char *src, char out[][MAX_NAME_LEN], int max_items) {
    int count = 0;
    const char *p = src;
    while (*p && count < max_items) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        if (len >= MAX_NAME_LEN) len = MAX_NAME_LEN - 1;
        memcpy(out[count], p, len);
        out[count][len] = '\0';
        char *t = trim(out[count]);
        if (t != out[count]) memmove(out[count], t, strlen(t) + 1);
        count++;
        if (!comma) break;
        p = comma + 1;
    }
    return count;
}

static bool parse_int_arg(const char *s, int *out) {
    char *end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0') return false;
    *out = (int)v;
    return true;
}

static bool parse_double_arg(const char *s, double *out) {
    char *end = NULL;
    errno = 0;
    double v = strtod(s, &end);
    if (errno != 0 || end == s || *end != '\0') return false;
    *out = v;
    return true;
}

static bool parse_u64_arg(const char *s, uint64_t *out) {
    char *end = NULL;
    errno = 0;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0') return false;
    *out = (uint64_t)v;
    return true;
}

static int str_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static bool parse_args(int argc, char **argv, RaceConfig *cfg) {
    char names[MAX_CARS][MAX_NAME_LEN];
    char speeds[MAX_CARS][MAX_NAME_LEN];
    int names_count = 0;
    int speeds_count = 0;
    int n_cars = -1;
    bool gui = false;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage();
            exit(0);
        } else if (strcmp(a, "-i") == 0 || strcmp(a, "--interactive") == 0) {
            interactive(cfg);
        } else if (strcmp(a, "--gui") == 0) {
            gui = true;
        } else if (strcmp(a, "--cars") == 0) {
            if (!parse_int_arg(need_val(argc, argv, &i, a), &n_cars)) {
                fprintf(stderr, "Error: invalid integer for --cars\n");
                exit(1);
            }
        } else if (strcmp(a, "--names") == 0) {
            names_count = split_csv(need_val(argc, argv, &i, a), names, MAX_CARS);
        } else if (strcmp(a, "--speeds") == 0) {
            speeds_count = split_csv(need_val(argc, argv, &i, a), speeds, MAX_CARS);
        } else if (strcmp(a, "--quantum") == 0) {
            if (!parse_int_arg(need_val(argc, argv, &i, a), &cfg->quantum_ms)) {
                fprintf(stderr, "Error: invalid integer for --quantum\n");
                exit(1);
            }
        } else if (strcmp(a, "--tick") == 0) {
            if (!parse_int_arg(need_val(argc, argv, &i, a), &cfg->tick_ms)) {
                fprintf(stderr, "Error: invalid integer for --tick\n");
                exit(1);
            }
        } else if (strcmp(a, "--finish") == 0) {
            if (!parse_double_arg(need_val(argc, argv, &i, a), &cfg->finish_line)) {
                fprintf(stderr, "Error: invalid number for --finish\n");
                exit(1);
            }
        } else if (strcmp(a, "--mode") == 0) {
            const char *m = need_val(argc, argv, &i, a);
            if (str_eq_ci(m, "full")) cfg->end_mode = END_FULL;
            else if (str_eq_ci(m, "winner")) cfg->end_mode = END_WINNER;
            else {
                fprintf(stderr, "Error: unknown mode '%s' (expected full or winner)\n", m);
                exit(1);
            }
        } else if (strcmp(a, "--weather-period") == 0) {
            if (!parse_int_arg(need_val(argc, argv, &i, a), &cfg->weather_period_ms)) {
                fprintf(stderr, "Error: invalid integer for --weather-period\n");
                exit(1);
            }
        } else if (strcmp(a, "--seed") == 0) {
            if (!parse_u64_arg(need_val(argc, argv, &i, a), &cfg->seed)) {
                fprintf(stderr, "Error: invalid seed for --seed\n");
                exit(1);
            }
        } else if (strcmp(a, "--no-events") == 0) {
            cfg->events = false;
        } else if (strcmp(a, "--no-weather") == 0) {
            cfg->weather = false;
        } else if (strcmp(a, "--no-zones") == 0) {
            cfg->boost_zones = false;
        } else if (strcmp(a, "--classic") == 0) {
            cfg->events = false;
            cfg->weather = false;
            cfg->boost_zones = false;
        } else if (strcmp(a, "--quiet") == 0) {
            cfg->verbose = false;
        } else {
            fprintf(stderr, "Error: Unknown option %s\nRun with --help for usage.\n", a);
            exit(1);
        }
    }

    if (names_count > 0) n_cars = names_count;
    if (n_cars > 0) config_with_default_cars(cfg, n_cars);

    for (int i = 0; i < names_count; i++) {
        snprintf(cfg->cars[i].name, MAX_NAME_LEN, "%.*s", MAX_NAME_LEN - 1, names[i]);
    }
    if (speeds_count > 0) {
        if (speeds_count != cfg->car_count) {
            fprintf(stderr, "Error: --speeds needs one value per car (%d expected, %d got)\n",
                    cfg->car_count, speeds_count);
            exit(1);
        }
        for (int i = 0; i < speeds_count; i++) {
            double sp = 0;
            if (!parse_double_arg(speeds[i], &sp)) {
                fprintf(stderr, "Error: invalid speed '%s'\n", speeds[i]);
                exit(1);
            }
            cfg->cars[i].speed = sp;
        }
    }
    return gui;
}

int main(int argc, char **argv) {
    RaceConfig cfg;
    config_init(&cfg);
    bool gui = false;

    if (argc == 1) {
        interactive(&cfg);
    } else {
        gui = parse_args(argc, argv, &cfg);
    }

    char err[128];
    if (!config_validate(&cfg, err, sizeof(err))) {
        fprintf(stderr, "Error: %s\nRun with --help for usage.\n", err);
        return 1;
    }

    if (gui) {
        return gui_run(&cfg);
    }

    console_print_config(&cfg);

    RaceState state;
    race_state_init(&state, &cfg);

    Scheduler sched;
    scheduler_init(&sched, &state, cfg.verbose);

    int64_t t0 = now_ms();
    scheduler_run(&sched);
    int64_t elapsed_ms = now_ms() - t0;

    RaceSnapshot snap;
    race_state_snapshot(&state, &snap);
    console_print_results(&snap);
    printf("All %d threads joined. Race time %.1f s.\n",
           sched.total_threads, (double)elapsed_ms / 1000.0);

    race_state_destroy(&state);
    return 0;
}
