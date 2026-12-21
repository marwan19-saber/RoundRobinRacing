#define _POSIX_C_SOURCE 200809L

#include "racing.h"

#include <errno.h>
#include <time.h>

/* 50% clear, 30% rain, 20% fog. */
static Weather pick_weather(Rng *rng) {
    double r = rng_next_double(rng);
    if (r < 0.5) return WEATHER_CLEAR;
    if (r < 0.8) return WEATHER_RAIN;
    return WEATHER_FOG;
}

static void add_ms_to_timespec(struct timespec *ts, int ms) {
    ts->tv_sec += ms / 1000;
    ts->tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts->tv_nsec >= 1000000000L) {
        ts->tv_sec += 1;
        ts->tv_nsec -= 1000000000L;
    }
}

void *weather_thread_main(void *arg) {
    WeatherArgs *wargs = (WeatherArgs *)arg;
    RaceState *st = wargs->state;
    Rng rng = wargs->rng;

    for (;;) {
        pthread_mutex_lock(&st->lock);

        struct timespec deadline;
        clock_gettime(CLOCK_REALTIME, &deadline);
        add_ms_to_timespec(&deadline, st->config.weather_period_ms);

        while (!st->race_over) {
            int rc = pthread_cond_timedwait(&st->race_ended, &st->lock, &deadline);
            if (rc == ETIMEDOUT) break;
        }
        if (!race_state_await_not_paused(st)) {
            pthread_mutex_unlock(&st->lock);
            return NULL;
        }
        Weather next = pick_weather(&rng);
        if (next != st->weather) {
            st->weather = next;
            race_state_log(st, "WEATHER changes to %s (speed x%.2f)",
                           weather_label(next), weather_factor(next));
        }

        pthread_mutex_unlock(&st->lock);
        race_state_fire_update(st);
    }
}
