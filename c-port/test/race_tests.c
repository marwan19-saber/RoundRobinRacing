#include "racing.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_passed = 0;
static int g_failed = 0;
static const char *g_fail_msg = NULL;

#define CHECK(cond, msg) do { \
    if (!(cond)) { g_fail_msg = (msg); return; } \
} while (0)

typedef void (*TestFn)(void);

static void run_test(const char *name, TestFn fn) {
    g_fail_msg = NULL;
    int64_t t0 = now_ms();
    fn();
    int64_t dt = now_ms() - t0;
    if (g_fail_msg == NULL) {
        g_passed++;
        printf("PASS  %-45s (%lld ms)\n", name, (long long)dt);
    } else {
        g_failed++;
        printf("FAIL  %-45s -> %s\n", name, g_fail_msg);
    }
    fflush(stdout);
}

static RaceConfig fast_config(int cars) {
    RaceConfig c;
    config_init(&c);
    config_with_default_cars(&c, cars);
    c.tick_ms = 5;
    c.quantum_ms = 15;
    c.events = false;
    c.weather = false;
    c.boost_zones = false;
    c.verbose = false;
    c.seed = 42;
    c.finish_line = 100.0;
    return c;
}

static void assert_cyclic(const int *log, int count, int n_cars) {
    int prev = -1;
    bool seen[MAX_CARS] = {false};
    for (int i = 0; i < count; i++) {
        int id = log[i];
        if (id < 0 || id >= n_cars) {
            g_fail_msg = "invalid car id in turn log";
            return;
        }
        if (id <= prev) {
            memset(seen, 0, sizeof(seen));
        }
        if (seen[id]) {
            g_fail_msg = "car ran twice in one cycle";
            return;
        }
        seen[id] = true;
        prev = id;
    }
}

static void print_turn_log(const int *log, int count) {
    printf("      turn order: [");
    for (int i = 0; i < count; i++) {
        printf("%s%d", i == 0 ? "" : ", ", log[i]);
    }
    printf("]\n");
}

/* ---------- thread wrappers for async tests ---------- */

static void *scheduler_thread_fn(void *arg) {
    scheduler_run((Scheduler *)arg);
    return NULL;
}

typedef struct {
    pthread_mutex_t mu;
    int error_count;
} ObserverCtx;

static void observer_listener(const RaceSnapshot *snap, void *user_data) {
    ObserverCtx *ctx = (ObserverCtx *)user_data;
    int running = 0;
    for (int i = 0; i < snap->car_count; i++) {
        if (snap->cars[i].status == CAR_RUNNING) running++;
    }
    if (running > 1) {
        pthread_mutex_lock(&ctx->mu);
        ctx->error_count++;
        pthread_mutex_unlock(&ctx->mu);
    }
}

/* ---------- test cases ---------- */

static void test_normal_race(void) {
    RaceConfig cfg = fast_config(3);
    RaceState st;
    race_state_init(&st, &cfg);
    Scheduler s;
    scheduler_init(&s, &st, false);
    scheduler_run(&s);

    int log[1024];
    int count = race_state_turn_log_copy(&st, log, 1024);
    print_turn_log(log, count);
    CHECK(count >= 3, "too few turns");
    CHECK(log[0] == 0 && log[1] == 1 && log[2] == 2, "first cycle must be 0,1,2");
    assert_cyclic(log, count, 3);
    if (g_fail_msg) { race_state_destroy(&st); return; }

    double min_turns = 1e9;
    for (int i = 0; i < cfg.car_count; i++) {
        double t = ceil(cfg.finish_line / (cfg.cars[i].speed * config_ticks_per_quantum(&cfg)));
        if (t < min_turns) min_turns = t;
    }
    int first_finish_turn = (int)min_turns * 3 - 3;
    for (int i = 0; i < first_finish_turn && i < count; i++) {
        if (log[i] != i % 3) {
            g_fail_msg = "turn order violated before first finish";
            race_state_destroy(&st);
            return;
        }
    }

    char order[MAX_CARS][MAX_NAME_LEN];
    int fc = race_state_finish_order_copy(&st, order, MAX_CARS);
    CHECK(fc == 3, "all cars must finish");

    race_state_destroy(&st);
}

static void test_different_quantum(void) {
    double per_turn[2] = {0.0, 0.0};
    int quanta[2] = {10, 30};
    for (int k = 0; k < 2; k++) {
        RaceConfig cfg = fast_config(3);
        cfg.quantum_ms = quanta[k];
        cfg.finish_line = 1000.0;
        cfg.end_mode = END_WINNER;

        RaceState st;
        race_state_init(&st, &cfg);
        Scheduler s;
        scheduler_init(&s, &st, false);
        scheduler_run(&s);

        RaceSnapshot snap;
        race_state_snapshot(&st, &snap);
        per_turn[k] = snap.cars[0].position / snap.cars[0].turns_taken;
        printf("      quantum %2d ms -> car0 moves %.1f units per turn\n", quanta[k], per_turn[k]);
        race_state_destroy(&st);
    }
    CHECK(fabs(per_turn[1] / per_turn[0] - 3.0) < 0.05,
          "3x quantum should give 3x progress per turn");
}

static void test_finishes_early(void) {
    RaceConfig cfg = fast_config(4);
    snprintf(cfg.cars[1].name, MAX_NAME_LEN, "%s", "Rocket");
    cfg.cars[1].speed = 40.0;

    RaceState st;
    race_state_init(&st, &cfg);
    Scheduler s;
    scheduler_init(&s, &st, false);
    scheduler_run(&s);

    int log[1024];
    int count = race_state_turn_log_copy(&st, log, 1024);
    print_turn_log(log, count);

    char order[MAX_CARS][MAX_NAME_LEN];
    int fc = race_state_finish_order_copy(&st, order, MAX_CARS);
    CHECK(fc == 4, "all 4 cars should finish");
    CHECK(strcmp(order[0], "Rocket") == 0, "Rocket should win");

    int rocket_turns = 0;
    for (int i = 0; i < count; i++) {
        if (log[i] == 1) rocket_turns++;
    }
    CHECK(rocket_turns == 1, "finished car must never be scheduled again");
    CHECK(count > 4, "race must continue for the other cars");

    race_state_destroy(&st);
}

static void test_simultaneous_access(void) {
    RaceConfig cfg = fast_config(10);
    cfg.quantum_ms = 5;
    cfg.weather = true;
    cfg.weather_period_ms = 3;

    RaceState st;
    race_state_init(&st, &cfg);
    Scheduler s;
    scheduler_init(&s, &st, false);

    ObserverCtx obs;
    pthread_mutex_init(&obs.mu, NULL);
    obs.error_count = 0;
    race_state_add_listener(&st, observer_listener, &obs);

    /* Unauthorized move: a car not holding the turn must not move. */
    Car *outsider = &st.cars[5];
    CHECK(!car_try_advance_for_test(outsider, 50.0), "car moved without owning the turn");
    CHECK(car_get_position(outsider) == 0.0, "position changed illegally");

    pthread_t t;
    pthread_create(&t, NULL, scheduler_thread_fn, &s);

    double last[10] = {0};
    while (!race_state_is_race_over(&st)) {
        RaceSnapshot snap;
        race_state_snapshot(&st, &snap);
        int running = 0;
        for (int i = 0; i < snap.car_count; i++) {
            if (snap.cars[i].status == CAR_RUNNING) running++;
            CHECK(snap.cars[i].position + 1e-9 >= last[i], "position went backwards");
            last[i] = snap.cars[i].position;
        }
        CHECK(running <= 1, "two cars RUNNING at once");
        sleep_ms(1);
    }

    pthread_join(t, NULL);

    pthread_mutex_lock(&obs.mu);
    int errs = obs.error_count;
    pthread_mutex_unlock(&obs.mu);
    pthread_mutex_destroy(&obs.mu);
    CHECK(errs == 0, "observer saw two cars RUNNING at once");

    char order[MAX_CARS][MAX_NAME_LEN];
    int fc = race_state_finish_order_copy(&st, order, MAX_CARS);
    CHECK(fc == 10, "expected 10 finishers");
    for (int i = 0; i < 10; i++) {
        for (int j = i + 1; j < 10; j++) {
            CHECK(strcmp(order[i], order[j]) != 0, "duplicate car in finish order");
        }
        CHECK(car_get_position(&st.cars[i]) == cfg.finish_line, "car not at finish line");
    }

    race_state_destroy(&st);
}

static void test_termination(void) {
    RaceConfig cfg = fast_config(4);
    cfg.end_mode = END_WINNER;

    RaceState st;
    race_state_init(&st, &cfg);
    Scheduler s;
    scheduler_init(&s, &st, false);
    scheduler_run(&s);

    char winner[MAX_NAME_LEN] = {0};
    CHECK(race_state_winner(&st, winner, sizeof(winner)), "winner must be declared");

    char order[MAX_CARS][MAX_NAME_LEN];
    int fc = race_state_finish_order_copy(&st, order, MAX_CARS);
    CHECK(fc == 1, "only the winner finishes in WINNER mode");

    int log[1024];
    int count = race_state_turn_log_copy(&st, log, 1024);
    int winner_id = -1;
    for (int i = 0; i < st.car_count; i++) {
        if (strcmp(st.cars[i].name, winner) == 0) winner_id = st.cars[i].id;
    }
    CHECK(count > 0 && log[count - 1] == winner_id, "no turn may be granted after the winner finished");
    CHECK(race_state_is_race_over(&st), "race must be over");
    printf("      winner %s after %d turns; scheduling stopped\n", winner, count);

    race_state_destroy(&st);
}

static void test_cleanup(void) {
    RaceConfig cfg = fast_config(5);
    cfg.weather = true;
    cfg.weather_period_ms = 10000; /* mid-wait when race ends */

    RaceState st;
    race_state_init(&st, &cfg);
    Scheduler s;
    scheduler_init(&s, &st, false);
    scheduler_run(&s);
    CHECK(s.total_threads == 6, "expected 5 car threads + weather");
    CHECK(race_state_is_race_over(&st), "race must be over");
    printf("      joined %d threads cleanly\n", s.total_threads);
    race_state_destroy(&st);

    /* Stop request in the middle of a race also joins everything. */
    RaceConfig cfg2 = fast_config(4);
    cfg2.finish_line = 100000.0;
    RaceState st2;
    race_state_init(&st2, &cfg2);
    Scheduler s2;
    scheduler_init(&s2, &st2, false);
    pthread_t runner;
    pthread_create(&runner, NULL, scheduler_thread_fn, &s2);
    sleep_ms(100);
    scheduler_request_stop(&s2);
    pthread_join(runner, NULL);
    CHECK(race_state_is_race_over(&st2), "race must be over after stop");
    race_state_destroy(&st2);
}

static void test_bonus_smoke(void) {
    for (uint64_t seed = 1; seed <= 5; seed++) {
        RaceConfig cfg = fast_config(6);
        cfg.events = true;
        cfg.weather = true;
        cfg.boost_zones = true;
        cfg.weather_period_ms = 20;
        cfg.seed = seed;

        RaceState st;
        race_state_init(&st, &cfg);
        Scheduler s;
        scheduler_init(&s, &st, false);
        scheduler_run(&s);

        char order[MAX_CARS][MAX_NAME_LEN];
        int fc = race_state_finish_order_copy(&st, order, MAX_CARS);
        CHECK(fc == 6, "not all cars finished with bonus features enabled");

        int log[4096];
        int count = race_state_turn_log_copy(&st, log, 4096);
        assert_cyclic(log, count, 6);
        race_state_destroy(&st);
        if (g_fail_msg) return;
    }
}

static void test_pause_resume(void) {
    RaceConfig cfg = fast_config(4);
    cfg.weather = true;
    cfg.weather_period_ms = 5;

    RaceState st;
    race_state_init(&st, &cfg);
    Scheduler s;
    scheduler_init(&s, &st, false);

    pthread_t t;
    pthread_create(&t, NULL, scheduler_thread_fn, &s);
    sleep_ms(60);
    CHECK(scheduler_toggle_pause(&s), "race should now be paused");
    sleep_ms(40);

    RaceSnapshot a, b;
    race_state_snapshot(&st, &a);
    sleep_ms(250);
    race_state_snapshot(&st, &b);

    CHECK(a.turn_number == b.turn_number, "a turn was granted while paused");
    CHECK(a.weather == b.weather, "weather changed while paused");
    for (int i = 0; i < 4; i++) {
        CHECK(a.cars[i].position == b.cars[i].position, "car moved while paused");
    }
    CHECK(b.paused && !b.race_over, "race must still be alive and paused");
    printf("      paused at turn %d: nothing moved for 250 ms\n", a.turn_number);

    CHECK(!scheduler_toggle_pause(&s), "race should now be resumed");
    pthread_join(t, NULL);

    char order[MAX_CARS][MAX_NAME_LEN];
    int fc = race_state_finish_order_copy(&st, order, MAX_CARS);
    CHECK(fc == 4, "all cars must finish after resume");
    int log[2048];
    int count = race_state_turn_log_copy(&st, log, 2048);
    assert_cyclic(log, count, 4);
    race_state_destroy(&st);

    /* Stop while paused: everything must still terminate and be joined. */
    RaceConfig cfg2 = fast_config(4);
    cfg2.finish_line = 100000.0;
    cfg2.weather = true;
    RaceState st2;
    race_state_init(&st2, &cfg2);
    Scheduler s2;
    scheduler_init(&s2, &st2, false);
    pthread_t t2;
    pthread_create(&t2, NULL, scheduler_thread_fn, &s2);
    sleep_ms(50);
    scheduler_toggle_pause(&s2);
    sleep_ms(30);
    scheduler_request_stop(&s2);
    pthread_join(t2, NULL);
    CHECK(race_state_is_race_over(&st2), "race must be over after stop while paused");
    race_state_destroy(&st2);
}

int main(void) {
    run_test("1. Normal race - cyclic turn order", test_normal_race);
    run_test("2. Different time quantum", test_different_quantum);
    run_test("3. Car finishes early - skipped later", test_finishes_early);
    run_test("4. Simultaneous access - safe updates", test_simultaneous_access);
    run_test("5. Race termination (winner mode)", test_termination);
    run_test("6. Thread cleanup", test_cleanup);
    run_test("7. Bonus features run without deadlock", test_bonus_smoke);
    run_test("8. Pause / resume and stop while paused", test_pause_resume);

    printf("\n%d passed, %d failed\n", g_passed, g_failed);
    return g_failed > 0 ? 1 : 0;
}
