#include "racing.h"

#include <stdio.h>
#include <stdlib.h>

void scheduler_init(Scheduler *sched, RaceState *state, bool use_console) {
    sched->state = state;
    sched->use_console = use_console;
    rng_seed(&sched->rng, state->config.seed);
    sched->car_thread_count = 0;
    sched->weather_started = false;
    sched->total_threads = 0;

    state->car_count = state->config.car_count;
    for (int i = 0; i < state->config.car_count; i++) {
        car_init(&state->cars[i], i, state->config.cars[i].name,
                 state->config.cars[i].speed, state);
    }
}

/* Random per-turn event (bonus). Returns true if the car hits an obstacle and loses this turn. */
static bool roll_event_locked(Scheduler *sched, Car *car) {
    RaceState *st = sched->state;
    double r = rng_next_double(&sched->rng);
    if (r < 0.07) {
        car->status = CAR_BLOCKED;
        race_state_log(st, "%-7s hits an OBSTACLE and loses this turn", car->name);
        return true;
    } else if (r < 0.17) {
        car->turn_factor = 1.5;
        race_state_log(st, "%-7s gets a NITRO BOOST (x1.5 this turn)", car->name);
    } else if (r < 0.22) {
        car->turn_factor = 0.5;
        race_state_log(st, "%-7s has a BREAKDOWN (x0.5 this turn)", car->name);
    } else {
        car->turn_factor = 1.0;
    }
    return false;
}

static bool all_finished_locked(const RaceState *st) {
    for (int i = 0; i < st->car_count; i++) {
        if (st->cars[i].status != CAR_FINISHED) return false;
    }
    return true;
}

/* Grants one quantum to car if eligible. Returns false if scheduling must stop. */
static bool grant_turn(Scheduler *sched, Car *car) {
    RaceState *st = sched->state;
    pthread_mutex_lock(&st->lock);

    if (st->race_over) {
        pthread_mutex_unlock(&st->lock);
        return false;
    }
    if (car->status == CAR_FINISHED) {
        pthread_mutex_unlock(&st->lock);
        return true; /* finished cars are skipped */
    }

    if (car->status == CAR_BLOCKED) {
        car->status = CAR_WAITING; /* penalty already served */
    } else if (st->config.events && roll_event_locked(sched, car)) {
        pthread_mutex_unlock(&st->lock);
        return true; /* obstacle: car loses this turn */
    }

    /* A pause holds the scheduler here: no context switch until resumed. */
    if (!race_state_await_not_paused(st)) {
        pthread_mutex_unlock(&st->lock);
        return false;
    }

    /* Select this car and signal it. */
    st->turn_number++;
    race_state_append_turn_log(st, car->id);
    st->current_turn = car->id;
    st->turn_done = false;
    pthread_cond_broadcast(&st->turn_granted);

    /* Wait (blocked, not spinning) until the car yields. */
    while (!st->turn_done) {
        pthread_cond_wait(&st->turn_completed, &st->lock);
    }
    st->current_turn = -1;
    car->turn_factor = 1.0;

    if (car->status == CAR_FINISHED && !st->has_winner) {
        st->has_winner = true;
        snprintf(st->winner, MAX_NAME_LEN, "%s", car->name);
        race_state_log(st, "WINNER: %s!", car->name);
        if (st->config.end_mode == END_WINNER) {
            race_state_log(st, "End mode WINNER: simulation stops now.");
            st->race_over = true;
        }
    }

    bool keep_going = !st->race_over;
    pthread_mutex_unlock(&st->lock);

    race_state_fire_update(st);
    return keep_going;
}

void scheduler_run(Scheduler *sched) {
    RaceState *st = sched->state;
    WeatherArgs wargs;

    /* Create one thread per car (plus the optional weather thread). */
    for (int i = 0; i < st->car_count; i++) {
        if (pthread_create(&sched->car_threads[i], NULL, car_thread_main, &st->cars[i]) != 0) {
            perror("pthread_create (car)");
            exit(1);
        }
        sched->car_thread_count++;
    }
    if (st->config.weather) {
        wargs.state = st;
        rng_seed(&wargs.rng, st->config.seed + 1);
        if (pthread_create(&sched->weather_thread, NULL, weather_thread_main, &wargs) != 0) {
            perror("pthread_create (weather)");
            exit(1);
        }
        sched->weather_started = true;
    }
    sched->total_threads = sched->car_thread_count + (sched->weather_started ? 1 : 0);
    race_state_fire_update(st);

    bool done = false;
    while (!done) {
        pthread_mutex_lock(&st->lock);
        if (st->race_over) {
            pthread_mutex_unlock(&st->lock);
            break;
        }
        st->cycle++;
        race_state_log(st, "===== CYCLE %d =====", st->cycle);
        pthread_mutex_unlock(&st->lock);

        for (int i = 0; i < st->car_count; i++) {
            if (!grant_turn(sched, &st->cars[i])) {
                done = true;
                break;
            }
            if (sched->use_console) {
                RaceSnapshot snap;
                race_state_snapshot(st, &snap);
                console_render(&snap);
            }
        }

        pthread_mutex_lock(&st->lock);
        if (all_finished_locked(st) || st->race_over) done = true;
        pthread_mutex_unlock(&st->lock);
    }

    /* End the race, wake every waiting thread, and join them. */
    pthread_mutex_lock(&st->lock);
    st->race_over = true;
    st->current_turn = -1;
    race_state_log(st, "RACE OVER");
    pthread_cond_broadcast(&st->turn_granted);
    pthread_cond_broadcast(&st->race_ended);
    pthread_cond_broadcast(&st->resumed);
    pthread_mutex_unlock(&st->lock);

    for (int i = 0; i < sched->car_thread_count; i++) {
        pthread_join(sched->car_threads[i], NULL);
    }
    if (sched->weather_started) {
        pthread_join(sched->weather_thread, NULL);
    }
    race_state_fire_update(st);
}

bool scheduler_toggle_pause(Scheduler *sched) {
    RaceState *st = sched->state;
    pthread_mutex_lock(&st->lock);
    if (st->race_over) {
        bool p = st->paused;
        pthread_mutex_unlock(&st->lock);
        return p;
    }
    st->paused = !st->paused;
    race_state_log(st, st->paused ? "Race PAUSED" : "Race RESUMED");
    if (!st->paused) pthread_cond_broadcast(&st->resumed);
    bool now = st->paused;
    pthread_mutex_unlock(&st->lock);

    race_state_fire_update(st);
    return now;
}

void scheduler_request_stop(Scheduler *sched) {
    RaceState *st = sched->state;
    pthread_mutex_lock(&st->lock);
    if (!st->race_over) {
        st->race_over = true;
        race_state_log(st, "Race STOPPED by user");
        pthread_cond_broadcast(&st->race_ended);
        pthread_cond_broadcast(&st->resumed);
    }
    pthread_mutex_unlock(&st->lock);
}
