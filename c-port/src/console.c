#include "racing.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

void console_print_config(const RaceConfig *cfg) {
    puts("==================================================================");
    puts("            ROUND-ROBIN RACING GAME (C)  -  CSE233");
    puts("==================================================================");
    printf("Finish line      : %.0f units\n", cfg->finish_line);
    printf("Time quantum     : %d ms per turn (= %d movement ticks of %d ms)\n",
           cfg->quantum_ms, config_ticks_per_quantum(cfg), cfg->tick_ms);
    printf("End condition    : %s\n", cfg->end_mode == END_FULL
           ? "all cars finish the race"
           : "simulation stops immediately after the winner is identified");
    printf("Random events    : %s\n", cfg->events ? "on (obstacle / nitro / breakdown)" : "off");
    if (cfg->weather) {
        printf("Weather thread   : on (every %d ms)\n", cfg->weather_period_ms);
    } else {
        puts("Weather thread   : off");
    }
    printf("Boost zones      : %s\n", cfg->boost_zones ? "on (40-50%, 70-75% of track, x1.5)" : "off");
    printf("Seed             : %" PRIu64 "\n", cfg->seed);
    puts("------------------------------------------------------------------");
    puts(" ID  Car      Speed/tick  Start pos  Max per quantum");
    for (int i = 0; i < cfg->car_count; i++) {
        printf(" %2d  %-8s %6.1f      %6.1f     %6.1f\n",
               i, cfg->cars[i].name, cfg->cars[i].speed, 0.0,
               cfg->cars[i].speed * config_ticks_per_quantum(cfg));
    }
    puts("==================================================================");
    fflush(stdout);
}

void console_render(const RaceSnapshot *s) {
    printf("\n--- Cycle %d | Turn %d | Weather: %s ---\n",
           s->cycle, s->turn_number, weather_label(s->weather));
    for (int i = 0; i < s->car_count; i++) {
        const CarView *c = &s->cars[i];
        int filled = (int)llround(c->position / s->finish_line * TRACK_WIDTH);
        if (filled < 0) filled = 0;
        if (filled > TRACK_WIDTH) filled = TRACK_WIDTH;

        char bar[TRACK_WIDTH + 1];
        for (int j = 0; j < TRACK_WIDTH; j++) {
            if (filled > 0 && j == filled - 1) bar[j] = '>';
            else if (j < filled) bar[j] = '=';
            else bar[j] = ' ';
        }
        bar[TRACK_WIDTH] = '\0';

        printf(" %-7s |%s| %5.1f  %s\n",
               c->name, bar, c->position, car_status_name(c->status));
    }
    fflush(stdout);
}

static const CarView *find_car(const RaceSnapshot *s, const char *name) {
    for (int i = 0; i < s->car_count; i++) {
        if (strcmp(s->cars[i].name, name) == 0) return &s->cars[i];
    }
    return NULL;
}

static bool in_finish_order(const RaceSnapshot *s, const char *name) {
    for (int i = 0; i < s->finish_count; i++) {
        if (strcmp(s->finish_order[i], name) == 0) return true;
    }
    return false;
}

void console_print_results(const RaceSnapshot *s) {
    puts("");
    puts("==================================================================");
    puts("                         FINAL RESULTS");
    puts("==================================================================");
    printf("Winner: %s\n", s->has_winner ? s->winner : "none (race stopped)");
    printf("Total cycles: %d, total turns: %d\n", s->cycle, s->turn_number);
    puts("");
    puts(" Place  Car      Final position  Turns  Status");
    for (int i = 0; i < s->finish_count; i++) {
        const CarView *c = find_car(s, s->finish_order[i]);
        if (c) {
            printf("  %2d    %-8s %8.1f        %3d    %s\n",
                   i + 1, c->name, c->position, c->turns_taken, car_status_name(c->status));
        }
    }
    for (int i = 0; i < s->car_count; i++) {
        const CarView *c = &s->cars[i];
        if (!in_finish_order(s, c->name)) {
            printf("  --    %-8s %8.1f        %3d    %s (did not finish)\n",
                   c->name, c->position, c->turns_taken, car_status_name(c->status));
        }
    }
    puts("==================================================================");
    fflush(stdout);
}
