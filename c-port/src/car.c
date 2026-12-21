#include "racing.h"

#include <stdio.h>

/* Track sections (as fractions of the finish line) that multiply movement by ZONE_FACTOR. */
static const double BOOST_ZONES[2][2] = {
    {0.40, 0.50},
    {0.70, 0.75}
};

void car_init(Car *car, int id, const char *name, double speed, RaceState *state) {
    car->id = id;
    snprintf(car->name, MAX_NAME_LEN, "%s", name);
    car->speed = speed;
    car->state = state;
    car->position = 0.0;
    car->status = CAR_WAITING;
    car->turns_taken = 0;
    car->turn_factor = 1.0;
    car->last_seen_weather = WEATHER_CLEAR;
}

/* Movement for one tick. Caller holds state->lock. */
static double car_step_locked(const Car *car) {
    const RaceState *st = car->state;
    double zone = 1.0;
    if (st->config.boost_zones) {
        double frac = car->position / st->config.finish_line;
        for (int i = 0; i < 2; i++) {
            if (frac >= BOOST_ZONES[i][0] && frac < BOOST_ZONES[i][1]) {
                zone = ZONE_FACTOR;
            }
        }
    }
    return car->speed * weather_factor(st->weather) * car->turn_factor * zone;
}

/* Moves the car by delta if it owns the active turn. Caller must hold state->lock. */
bool car_advance_locked(Car *car, double delta) {
    RaceState *st = car->state;
    if (st->current_turn != car->id || st->turn_done || car->status != CAR_RUNNING) {
        return false;
    }
    double next = car->position + delta;
    if (next > st->config.finish_line) next = st->config.finish_line;
    car->position = next;
    if (car->position >= st->config.finish_line) {
        car->status = CAR_FINISHED;
        if (st->finish_count < MAX_CARS) {
            snprintf(st->finish_order[st->finish_count], MAX_NAME_LEN, "%s", car->name);
            st->finish_count++;
        }
        race_state_log(st, "%-7s *** FINISHED in place %d ***", car->name, st->finish_count);
        return true;
    }
    return false;
}

/* Marks the turn as done and wakes the scheduler. Must NOT hold state->lock. */
static void car_end_turn(Car *car) {
    RaceState *st = car->state;
    pthread_mutex_lock(&st->lock);
    if (car->status == CAR_RUNNING) car->status = CAR_WAITING;
    race_state_log(st, "%-7s END   turn  (pos %5.1f)", car->name, car->position);
    st->turn_done = true;
    pthread_cond_signal(&st->turn_completed);
    pthread_mutex_unlock(&st->lock);
}

/* Uses up one quantum. */
static void car_drive(Car *car) {
    RaceState *st = car->state;
    int ticks = config_ticks_per_quantum(&st->config);
    for (int t = 0; t < ticks; t++) {
        sleep_ms(st->config.tick_ms); /* simulated driving time, lock NOT held */

        pthread_mutex_lock(&st->lock);
        race_state_await_not_paused(st);
        if (st->weather != car->last_seen_weather) {
            car->last_seen_weather = st->weather;
            race_state_log(st, "%-7s notices weather -> %s", car->name, weather_label(st->weather));
        }
        bool finished = car_advance_locked(car, car_step_locked(car));
        pthread_mutex_unlock(&st->lock);

        race_state_fire_update(st);
        if (finished) break;
    }
    car_end_turn(car);
}

void *car_thread_main(void *arg) {
    Car *car = (Car *)arg;
    RaceState *st = car->state;

    for (;;) {
        /* 1. Block until the scheduler grants this car a turn (no busy waiting). */
        pthread_mutex_lock(&st->lock);
        while ((st->current_turn != car->id || st->turn_done) && !st->race_over) {
            pthread_cond_wait(&st->turn_granted, &st->lock);
        }
        if (st->race_over) {
            pthread_mutex_unlock(&st->lock);
            return NULL;
        }
        car->status = CAR_RUNNING;
        car->turns_taken++;
        car->last_seen_weather = st->weather;
        race_state_log(st, "%-7s START turn  (pos %5.1f, x%.1f, %s)",
                       car->name, car->position, car->turn_factor, weather_label(st->weather));
        pthread_mutex_unlock(&st->lock);

        race_state_fire_update(st);

        /* 2. Drive for one quantum, then 3. yield. */
        car_drive(car);
        race_state_fire_update(st);
    }
}

/* Test hook: tries to move while possibly NOT holding the turn. */
bool car_try_advance_for_test(Car *car, double delta) {
    RaceState *st = car->state;
    pthread_mutex_lock(&st->lock);
    double before = car->position;
    car_advance_locked(car, delta);
    bool changed = (car->position != before);
    pthread_mutex_unlock(&st->lock);
    return changed;
}

double car_get_position(Car *car) {
    RaceState *st = car->state;
    pthread_mutex_lock(&st->lock);
    double p = car->position;
    pthread_mutex_unlock(&st->lock);
    return p;
}

CarStatus car_get_status(Car *car) {
    RaceState *st = car->state;
    pthread_mutex_lock(&st->lock);
    CarStatus s = car->status;
    pthread_mutex_unlock(&st->lock);
    return s;
}
