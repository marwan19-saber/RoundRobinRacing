#ifndef RACING_H
#define RACING_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_CARS        64
#define MAX_NAME_LEN    32
#define LOG_KEEP        8
#define LOG_LINE_LEN    160
#define TRACK_WIDTH     50
#define MAX_LISTENERS   8
#define ZONE_FACTOR     1.5

/* ---------- Enums ---------- */

typedef enum {
    CAR_WAITING = 0,   /* ready, blocked on turn_granted until scheduler picks it */
    CAR_RUNNING,       /* currently holds the CPU turn (its quantum) */
    CAR_BLOCKED,       /* temporarily blocked: hit an obstacle and loses next turn */
    CAR_FINISHED       /* crossed the finish line; never scheduled again */
} CarStatus;

typedef enum {
    WEATHER_CLEAR = 0,
    WEATHER_RAIN,
    WEATHER_FOG
} Weather;

typedef enum {
    END_FULL = 0,      /* keep scheduling until every car has finished (default) */
    END_WINNER         /* stop immediately after the first car finishes */
} EndMode;

const char *car_status_name(CarStatus s);
const char *weather_label(Weather w);
double weather_factor(Weather w);

/* ---------- Thread-safe deterministic PRNG ---------- */

typedef struct {
    uint64_t state;
} Rng;

void rng_seed(Rng *rng, uint64_t seed);
double rng_next_double(Rng *rng); /* [0.0, 1.0) */

/* ---------- Time helpers ---------- */

void sleep_ms(int ms);
int64_t now_ms(void);

/* ---------- Configuration ---------- */

typedef struct {
    char name[MAX_NAME_LEN];
    double speed; /* base movement units per tick */
} CarSpec;

typedef struct {
    CarSpec cars[MAX_CARS];
    int car_count;
    double finish_line;
    int quantum_ms;
    int tick_ms;
    EndMode end_mode;

    /* Bonus features */
    bool events;
    bool weather;
    bool boost_zones;
    int weather_period_ms;
    uint64_t seed;
    bool verbose;
} RaceConfig;

void config_init(RaceConfig *cfg);
void config_with_default_cars(RaceConfig *cfg, int n);
int config_ticks_per_quantum(const RaceConfig *cfg);
bool config_validate(const RaceConfig *cfg, char *err_buf, size_t err_size);

/* ---------- Snapshot & Listener ---------- */

typedef struct {
    int id;
    char name[MAX_NAME_LEN];
    double speed;
    double position;
    CarStatus status;
    int turns_taken;
    double turn_factor;
} CarView;

typedef struct {
    int cycle;
    int turn_number;
    int current_turn_id;
    Weather weather;
    double finish_line;
    int quantum_ms;
    CarView cars[MAX_CARS];
    int car_count;
    char finish_order[MAX_CARS][MAX_NAME_LEN];
    int finish_count;
    char winner[MAX_NAME_LEN];
    bool has_winner;
    bool race_over;
    char recent_log[LOG_KEEP][LOG_LINE_LEN];
    int recent_log_count;
    bool paused;
} RaceSnapshot;

typedef void (*RaceListenerFn)(const RaceSnapshot *snapshot, void *user_data);

typedef struct {
    RaceListenerFn fn;
    void *user_data;
} RaceListenerEntry;

/* ---------- Car & Shared RaceState ---------- */

struct RaceState;

typedef struct {
    int id;
    char name[MAX_NAME_LEN];
    double speed;
    struct RaceState *state;

    /* guarded by state->lock */
    double position;
    CarStatus status;
    int turns_taken;
    double turn_factor;
    Weather last_seen_weather;
} Car;

typedef struct RaceState {
    pthread_mutex_t lock;
    pthread_cond_t turn_granted;
    pthread_cond_t turn_completed;
    pthread_cond_t race_ended;
    pthread_cond_t resumed;

    RaceConfig config;
    Car cars[MAX_CARS];
    int car_count;

    /* guarded by lock */
    int current_turn;
    bool turn_done;
    bool race_over;
    bool paused;
    int cycle;
    int turn_number;
    Weather weather;
    char winner[MAX_NAME_LEN];
    bool has_winner;

    char finish_order[MAX_CARS][MAX_NAME_LEN];
    int finish_count;

    int *turn_log;
    int turn_log_count;
    int turn_log_cap;

    char recent_log[LOG_KEEP][LOG_LINE_LEN];
    int recent_log_start;
    int recent_log_count;

    RaceListenerEntry listeners[MAX_LISTENERS];
    int listener_count;
} RaceState;

void race_state_init(RaceState *state, const RaceConfig *cfg);
void race_state_destroy(RaceState *state);
void race_state_add_listener(RaceState *state, RaceListenerFn fn, void *user_data);
void race_state_log(RaceState *state, const char *fmt, ...); /* caller holds lock */
void race_state_snapshot(RaceState *state, RaceSnapshot *out);
void race_state_fire_update(RaceState *state);
bool race_state_await_not_paused(RaceState *state); /* caller holds lock */
void race_state_append_turn_log(RaceState *state, int car_id); /* caller holds lock */

/* Read-only lock-taking accessors */
int race_state_turn_log_copy(RaceState *state, int *out, int max_count);
int race_state_finish_order_copy(RaceState *state, char out[][MAX_NAME_LEN], int max_count);
bool race_state_winner(RaceState *state, char *out, size_t out_size);
bool race_state_is_paused(RaceState *state);
bool race_state_is_race_over(RaceState *state);

/* ---------- Car ---------- */

void car_init(Car *car, int id, const char *name, double speed, RaceState *state);
void *car_thread_main(void *arg);
bool car_advance_locked(Car *car, double delta); /* caller holds state->lock */
bool car_try_advance_for_test(Car *car, double delta);
double car_get_position(Car *car);
CarStatus car_get_status(Car *car);

/* ---------- Weather Thread ---------- */

typedef struct {
    RaceState *state;
    Rng rng;
} WeatherArgs;

void *weather_thread_main(void *arg);

/* ---------- Console Renderer ---------- */

void console_print_config(const RaceConfig *cfg);
void console_render(const RaceSnapshot *s);
void console_print_results(const RaceSnapshot *s);

/* ---------- Scheduler ---------- */

typedef struct {
    RaceState *state;
    bool use_console;
    Rng rng;
    pthread_t car_threads[MAX_CARS];
    int car_thread_count;
    pthread_t weather_thread;
    bool weather_started;
    int total_threads;
} Scheduler;

void scheduler_init(Scheduler *sched, RaceState *state, bool use_console);
void scheduler_run(Scheduler *sched);
bool scheduler_toggle_pause(Scheduler *sched);
void scheduler_request_stop(Scheduler *sched);

/* ---------- Win32 GUI ---------- */

/* Runs the animated GUI window for the configured race(s). Returns 0 on normal exit. */
int gui_run(RaceConfig *cfg);

#endif /* RACING_H */
