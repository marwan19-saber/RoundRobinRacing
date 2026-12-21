#include "racing.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void race_state_init(RaceState *state, const RaceConfig *cfg) {
    memset(state, 0, sizeof(*state));
    pthread_mutex_init(&state->lock, NULL);
    pthread_cond_init(&state->turn_granted, NULL);
    pthread_cond_init(&state->turn_completed, NULL);
    pthread_cond_init(&state->race_ended, NULL);
    pthread_cond_init(&state->resumed, NULL);

    state->config = *cfg;
    state->current_turn = -1;
    state->turn_done = true;
    state->race_over = false;
    state->paused = false;
    state->cycle = 0;
    state->turn_number = 0;
    state->weather = WEATHER_CLEAR;
    state->has_winner = false;
    state->finish_count = 0;

    state->turn_log_cap = 128;
    state->turn_log = (int *)malloc(sizeof(int) * (size_t)state->turn_log_cap);
    state->turn_log_count = 0;
}

void race_state_destroy(RaceState *state) {
    free(state->turn_log);
    state->turn_log = NULL;
    state->turn_log_count = 0;
    state->turn_log_cap = 0;

    pthread_cond_destroy(&state->resumed);
    pthread_cond_destroy(&state->race_ended);
    pthread_cond_destroy(&state->turn_completed);
    pthread_cond_destroy(&state->turn_granted);
    pthread_mutex_destroy(&state->lock);
}

void race_state_add_listener(RaceState *state, RaceListenerFn fn, void *user_data) {
    pthread_mutex_lock(&state->lock);
    if (state->listener_count < MAX_LISTENERS) {
        state->listeners[state->listener_count].fn = fn;
        state->listeners[state->listener_count].user_data = user_data;
        state->listener_count++;
    }
    pthread_mutex_unlock(&state->lock);
}

/* Caller must hold state->lock. */
void race_state_log(RaceState *state, const char *fmt, ...) {
    char msg[128];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    char line[LOG_LINE_LEN];
    snprintf(line, sizeof(line), "[cycle %2d | turn %3d] %s",
             state->cycle, state->turn_number, msg);

    int idx;
    if (state->recent_log_count < LOG_KEEP) {
        idx = (state->recent_log_start + state->recent_log_count) % LOG_KEEP;
        state->recent_log_count++;
    } else {
        idx = state->recent_log_start;
        state->recent_log_start = (state->recent_log_start + 1) % LOG_KEEP;
    }
    snprintf(state->recent_log[idx], LOG_LINE_LEN, "%s", line);

    if (state->config.verbose) {
        puts(line);
        fflush(stdout);
    }
}

/* Caller must hold state->lock. */
void race_state_append_turn_log(RaceState *state, int car_id) {
    if (state->turn_log_count >= state->turn_log_cap) {
        int new_cap = state->turn_log_cap > 0 ? state->turn_log_cap * 2 : 128;
        int *new_buf = (int *)realloc(state->turn_log, sizeof(int) * (size_t)new_cap);
        if (!new_buf) return;
        state->turn_log = new_buf;
        state->turn_log_cap = new_cap;
    }
    state->turn_log[state->turn_log_count++] = car_id;
}

void race_state_snapshot(RaceState *state, RaceSnapshot *out) {
    pthread_mutex_lock(&state->lock);
    out->cycle = state->cycle;
    out->turn_number = state->turn_number;
    out->current_turn_id = state->current_turn;
    out->weather = state->weather;
    out->finish_line = state->config.finish_line;
    out->quantum_ms = state->config.quantum_ms;
    out->car_count = state->car_count;
    for (int i = 0; i < state->car_count; i++) {
        const Car *c = &state->cars[i];
        out->cars[i].id = c->id;
        snprintf(out->cars[i].name, MAX_NAME_LEN, "%s", c->name);
        out->cars[i].speed = c->speed;
        out->cars[i].position = c->position;
        out->cars[i].status = c->status;
        out->cars[i].turns_taken = c->turns_taken;
        out->cars[i].turn_factor = c->turn_factor;
    }
    out->finish_count = state->finish_count;
    for (int i = 0; i < state->finish_count; i++) {
        snprintf(out->finish_order[i], MAX_NAME_LEN, "%s", state->finish_order[i]);
    }
    out->has_winner = state->has_winner;
    snprintf(out->winner, MAX_NAME_LEN, "%s", state->winner);
    out->race_over = state->race_over;
    out->recent_log_count = state->recent_log_count;
    for (int i = 0; i < state->recent_log_count; i++) {
        int idx = (state->recent_log_start + i) % LOG_KEEP;
        snprintf(out->recent_log[i], LOG_LINE_LEN, "%s", state->recent_log[idx]);
    }
    out->paused = state->paused;
    pthread_mutex_unlock(&state->lock);
}

/* Must be called WITHOUT holding state->lock. */
void race_state_fire_update(RaceState *state) {
    RaceListenerEntry copy[MAX_LISTENERS];
    int count = 0;

    pthread_mutex_lock(&state->lock);
    count = state->listener_count;
    for (int i = 0; i < count; i++) copy[i] = state->listeners[i];
    pthread_mutex_unlock(&state->lock);

    if (count == 0) return;

    RaceSnapshot snap;
    race_state_snapshot(state, &snap);
    for (int i = 0; i < count; i++) {
        copy[i].fn(&snap, copy[i].user_data);
    }
}

/* Caller holds state->lock. Returns false if the race ended meanwhile. */
bool race_state_await_not_paused(RaceState *state) {
    while (state->paused && !state->race_over) {
        pthread_cond_wait(&state->resumed, &state->lock);
    }
    return !state->race_over;
}

int race_state_turn_log_copy(RaceState *state, int *out, int max_count) {
    pthread_mutex_lock(&state->lock);
    int n = state->turn_log_count < max_count ? state->turn_log_count : max_count;
    for (int i = 0; i < n; i++) out[i] = state->turn_log[i];
    pthread_mutex_unlock(&state->lock);
    return n;
}

int race_state_finish_order_copy(RaceState *state, char out[][MAX_NAME_LEN], int max_count) {
    pthread_mutex_lock(&state->lock);
    int n = state->finish_count < max_count ? state->finish_count : max_count;
    for (int i = 0; i < n; i++) snprintf(out[i], MAX_NAME_LEN, "%s", state->finish_order[i]);
    pthread_mutex_unlock(&state->lock);
    return n;
}

bool race_state_winner(RaceState *state, char *out, size_t out_size) {
    pthread_mutex_lock(&state->lock);
    bool has = state->has_winner;
    if (has && out && out_size > 0) snprintf(out, out_size, "%s", state->winner);
    pthread_mutex_unlock(&state->lock);
    return has;
}

bool race_state_is_paused(RaceState *state) {
    pthread_mutex_lock(&state->lock);
    bool p = state->paused;
    pthread_mutex_unlock(&state->lock);
    return p;
}

bool race_state_is_race_over(RaceState *state) {
    pthread_mutex_lock(&state->lock);
    bool over = state->race_over;
    pthread_mutex_unlock(&state->lock);
    return over;
}
