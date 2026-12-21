#define _POSIX_C_SOURCE 200809L

#include "racing.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

static const char *DEFAULT_NAMES[] = {
    "Falcon", "Viper", "Comet", "Blaze", "Storm",
    "Rocket", "Shadow", "Bolt", "Nova", "Titan"
};
static const int DEFAULT_NAMES_COUNT = (int)(sizeof(DEFAULT_NAMES) / sizeof(DEFAULT_NAMES[0]));

static const double DEFAULT_SPEEDS[] = {
    5.0, 4.0, 6.0, 4.5, 5.5, 3.5, 6.5, 3.0, 5.0, 4.0
};
static const int DEFAULT_SPEEDS_COUNT = (int)(sizeof(DEFAULT_SPEEDS) / sizeof(DEFAULT_SPEEDS[0]));

const char *car_status_name(CarStatus s) {
    switch (s) {
        case CAR_WAITING:  return "WAITING";
        case CAR_RUNNING:  return "RUNNING";
        case CAR_BLOCKED:  return "BLOCKED";
        case CAR_FINISHED: return "FINISHED";
        default:           return "UNKNOWN";
    }
}

const char *weather_label(Weather w) {
    switch (w) {
        case WEATHER_CLEAR: return "Clear";
        case WEATHER_RAIN:  return "Rain";
        case WEATHER_FOG:   return "Fog";
        default:            return "Unknown";
    }
}

double weather_factor(Weather w) {
    switch (w) {
        case WEATHER_CLEAR: return 1.00;
        case WEATHER_RAIN:  return 0.70;
        case WEATHER_FOG:   return 0.50;
        default:            return 1.00;
    }
}

/* SplitMix64 PRNG */
void rng_seed(Rng *rng, uint64_t seed) {
    rng->state = seed;
}

static uint64_t rng_next_u64(Rng *rng) {
    uint64_t z = (rng->state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

double rng_next_double(Rng *rng) {
    return (double)(rng_next_u64(rng) >> 11) * (1.0 / 9007199254740992.0);
}

void sleep_ms(int ms) {
    if (ms <= 0) return;
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
}

void config_init(RaceConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->finish_line = 200.0;
    cfg->quantum_ms = 300;
    cfg->tick_ms = 100;
    cfg->end_mode = END_FULL;
    cfg->events = true;
    cfg->weather = true;
    cfg->boost_zones = true;
    cfg->weather_period_ms = 1500;
    cfg->seed = (uint64_t)now_ms();
    cfg->verbose = true;
    config_with_default_cars(cfg, 4);
}

void config_with_default_cars(RaceConfig *cfg, int n) {
    if (n < 0) n = 0;
    if (n > MAX_CARS) n = MAX_CARS;
    cfg->car_count = n;
    for (int i = 0; i < n; i++) {
        if (i < DEFAULT_NAMES_COUNT) {
            snprintf(cfg->cars[i].name, MAX_NAME_LEN, "%s", DEFAULT_NAMES[i]);
        } else {
            snprintf(cfg->cars[i].name, MAX_NAME_LEN, "Car%d", i + 1);
        }
        cfg->cars[i].speed = DEFAULT_SPEEDS[i % DEFAULT_SPEEDS_COUNT];
    }
}

int config_ticks_per_quantum(const RaceConfig *cfg) {
    int ticks = cfg->quantum_ms / cfg->tick_ms;
    return ticks < 1 ? 1 : ticks;
}

bool config_validate(const RaceConfig *cfg, char *err_buf, size_t err_size) {
    if (cfg->car_count < 3) {
        snprintf(err_buf, err_size, "At least 3 cars are required");
        return false;
    }
    if (cfg->car_count > MAX_CARS) {
        snprintf(err_buf, err_size, "At most %d cars are supported", MAX_CARS);
        return false;
    }
    if (cfg->quantum_ms <= 0) {
        snprintf(err_buf, err_size, "Quantum must be > 0 ms");
        return false;
    }
    if (cfg->tick_ms <= 0) {
        snprintf(err_buf, err_size, "Tick must be > 0 ms");
        return false;
    }
    if (cfg->finish_line <= 0) {
        snprintf(err_buf, err_size, "Finish line must be > 0");
        return false;
    }
    if (cfg->weather_period_ms <= 0) {
        snprintf(err_buf, err_size, "Weather period must be > 0 ms");
        return false;
    }
    for (int i = 0; i < cfg->car_count; i++) {
        if (cfg->cars[i].speed <= 0) {
            snprintf(err_buf, err_size, "Speed of %s must be > 0", cfg->cars[i].name);
            return false;
        }
    }
    return true;
}
