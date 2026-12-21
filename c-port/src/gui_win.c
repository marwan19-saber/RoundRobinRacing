#define _POSIX_C_SOURCE 200809L

#include "racing.h"

#ifdef _WIN32

#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---------- Palette ("The Scheduler's Clock") ---------- */

#define COL_BG      RGB(35, 38, 43)
#define COL_HDR     RGB(28, 31, 36)
#define COL_CARD    RGB(46, 50, 56)
#define COL_BORDER  RGB(62, 68, 76)
#define COL_TURF    RGB(47, 74, 58)
#define COL_TRACK   RGB(56, 61, 69)
#define COL_LANE    RGB(86, 93, 104)
#define COL_KERB    RGB(211, 64, 47)
#define COL_CREAM   RGB(236, 235, 230)
#define COL_STEEL   RGB(141, 162, 181)
#define COL_AMBER   RGB(242, 169, 59)
#define COL_HAZ     RGB(228, 72, 62)
#define COL_GREEN   RGB(46, 204, 113)
#define COL_CYAN    RGB(115, 210, 255)
#define COL_FOG     RGB(180, 192, 204)

static const COLORREF LIVERY[] = {
    RGB(46, 134, 222),
    RGB(232, 74, 95),
    RGB(245, 183, 0),
    RGB(31, 171, 137),
    RGB(155, 93, 229),
    RGB(255, 127, 17),
    RGB(0, 184, 217),
    RGB(195, 211, 80)
};
static const int LIVERY_COUNT = (int)(sizeof(LIVERY) / sizeof(LIVERY[0]));

/* ---------- Control IDs ---------- */

#define ID_TIMER_ANIM  1
#define ID_BTN_PAUSE   101
#define ID_BTN_STOP    102
#define ID_BTN_NEW     103

/* ---------- GUI State ---------- */

typedef struct {
    RaceConfig *cfg;
    RaceState state;
    Scheduler sched;
    pthread_t sched_thread;
    bool sched_running;
    bool race_active;
    bool stop_requested;
    int race_number;
    int64_t race_start_ms;
    int64_t race_end_ms;

    CRITICAL_SECTION snap_cs;
    RaceSnapshot latest;
    bool has_snap;

    double eased_pos[MAX_CARS];
    int anim_tick;

    HWND hwnd;
    HFONT f_title;
    HFONT f_bold;
    HFONT f_reg;
    HFONT f_small;
    HFONT f_mono;

    RECT rc_pause;
    RECT rc_stop;
    RECT rc_new;
    int hover_btn; /* 0=none, 1=pause, 2=stop, 3=new */
} GuiApp;

static GuiApp *g_app = NULL;

/* ---------- Helpers ---------- */

static void draw_round_rect(HDC hdc, int x, int y, int w, int h, int r,
                            COLORREF fill, COLORREF border, int border_w) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = border_w > 0
        ? CreatePen(PS_SOLID, border_w, border)
        : (HPEN)GetStockObject(NULL_PEN);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, br);
    HPEN old_pen = (HPEN)SelectObject(hdc, pen);
    RoundRect(hdc, x, y, x + w, y + h, r, r);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(br);
    if (border_w > 0) DeleteObject(pen);
}

static void draw_text(HDC hdc, HFONT font, COLORREF color, int x, int y,
                      const char *text, UINT align) {
    SelectObject(hdc, font);
    SetTextColor(hdc, color);
    SetBkMode(hdc, TRANSPARENT);
    SetTextAlign(hdc, align);
    TextOutA(hdc, x, y, text, (int)strlen(text));
}

static void draw_text_rect(HDC hdc, HFONT font, COLORREF color, RECT *rc,
                           const char *text, UINT flags) {
    SelectObject(hdc, font);
    SetTextColor(hdc, color);
    SetBkMode(hdc, TRANSPARENT);
    DrawTextA(hdc, text, -1, rc, flags);
}

static void oval_point(double cx, double cy, double rx, double ry,
                       double frac, double *ox, double *oy) {
    /* Start at top (-PI/2) and go clockwise */
    double ang = -M_PI / 2.0 + frac * 2.0 * M_PI;
    *ox = cx + cos(ang) * rx;
    *oy = cy + sin(ang) * ry;
}

/* ---------- Race Listener & Scheduler Thread ---------- */

static void gui_on_update(const RaceSnapshot *snap, void *user_data) {
    GuiApp *app = (GuiApp *)user_data;
    EnterCriticalSection(&app->snap_cs);
    app->latest = *snap;
    app->has_snap = true;
    LeaveCriticalSection(&app->snap_cs);
}

static void *gui_scheduler_thread(void *arg) {
    GuiApp *app = (GuiApp *)arg;
    scheduler_run(&app->sched);
    app->race_end_ms = now_ms();
    return NULL;
}

static void start_race(GuiApp *app, bool reseed) {
    if (app->sched_running) {
        scheduler_request_stop(&app->sched);
        pthread_join(app->sched_thread, NULL);
        race_state_destroy(&app->state);
        app->sched_running = false;
    }

    if (reseed) {
        app->cfg->seed = (uint64_t)now_ms() ^ ((uint64_t)app->race_number * 2654435761ULL);
    }
    app->race_number++;
    app->stop_requested = false;
    app->race_start_ms = now_ms();
    app->race_end_ms = 0;
    memset(app->eased_pos, 0, sizeof(app->eased_pos));

    console_print_config(app->cfg);
    race_state_init(&app->state, app->cfg);
    scheduler_init(&app->sched, &app->state, app->cfg->verbose);
    race_state_add_listener(&app->state, gui_on_update, app);

    RaceSnapshot init;
    race_state_snapshot(&app->state, &init);
    EnterCriticalSection(&app->snap_cs);
    app->latest = init;
    app->has_snap = true;
    LeaveCriticalSection(&app->snap_cs);

    if (pthread_create(&app->sched_thread, NULL, gui_scheduler_thread, app) == 0) {
        app->sched_running = true;
        app->race_active = true;
    }
}

static void stop_race(GuiApp *app) {
    if (app->sched_running && !app->stop_requested) {
        app->stop_requested = true;
        scheduler_request_stop(&app->sched);
    }
}

static void toggle_pause(GuiApp *app) {
    if (app->sched_running) {
        scheduler_toggle_pause(&app->sched);
    }
}

/* ---------- Painting ---------- */

static void draw_button(HDC hdc, GuiApp *app, RECT rc, const char *label,
                        COLORREF bg, COLORREF fg, bool enabled, bool hovered) {
    COLORREF fill = bg;
    if (!enabled) {
        fill = COL_CARD;
    } else if (hovered) {
        int r = GetRValue(bg) + 22; if (r > 255) r = 255;
        int g = GetGValue(bg) + 22; if (g > 255) g = 255;
        int b = GetBValue(bg) + 22; if (b > 255) b = 255;
        fill = RGB(r, g, b);
    }
    draw_round_rect(hdc, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
                    10, fill, enabled ? fill : COL_BORDER, 1);
    draw_text_rect(hdc, app->f_bold, enabled ? fg : COL_STEEL, &rc, label,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void paint_header(HDC hdc, GuiApp *app, int W, const RaceSnapshot *s) {
    int hdr_h = 56;
    RECT bg = {0, 0, W, hdr_h};
    HBRUSH hbr = CreateSolidBrush(COL_HDR);
    FillRect(hdc, &bg, hbr);
    DeleteObject(hbr);

    HPEN sep = CreatePen(PS_SOLID, 1, COL_BORDER);
    HPEN old_p = (HPEN)SelectObject(hdc, sep);
    MoveToEx(hdc, 0, hdr_h - 1, NULL);
    LineTo(hdc, W, hdr_h - 1);
    SelectObject(hdc, old_p);
    DeleteObject(sep);

    draw_text(hdc, app->f_title, COL_CREAM, 18, 16, "Round-Robin Grand Prix", TA_LEFT | TA_TOP);

    char buf[64];
    int chip_x = 265;
    snprintf(buf, sizeof(buf), "Cycle %d", s->cycle);
    draw_round_rect(hdc, chip_x, 14, 86, 28, 8, COL_CARD, COL_BORDER, 1);
    RECT r1 = {chip_x, 14, chip_x + 86, 42};
    draw_text_rect(hdc, app->f_bold, COL_CREAM, &r1, buf, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    chip_x += 96;
    snprintf(buf, sizeof(buf), "Turn %d", s->turn_number);
    draw_round_rect(hdc, chip_x, 14, 86, 28, 8, COL_CARD, COL_BORDER, 1);
    RECT r2 = {chip_x, 14, chip_x + 86, 42};
    draw_text_rect(hdc, app->f_bold, COL_STEEL, &r2, buf, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    chip_x += 96;
    snprintf(buf, sizeof(buf), "%d ms", s->quantum_ms);
    draw_round_rect(hdc, chip_x, 14, 78, 28, 8, COL_CARD, COL_BORDER, 1);
    RECT r3 = {chip_x, 14, chip_x + 78, 42};
    draw_text_rect(hdc, app->f_bold, COL_STEEL, &r3, buf, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    chip_x += 88;
    COLORREF wcol = s->weather == WEATHER_CLEAR ? COL_AMBER
                  : (s->weather == WEATHER_RAIN ? COL_CYAN : COL_FOG);
    snprintf(buf, sizeof(buf), "%s (x%.1f)", weather_label(s->weather), weather_factor(s->weather));
    draw_round_rect(hdc, chip_x, 14, 118, 28, 8, COL_CARD, wcol, 1);
    RECT r4 = {chip_x, 14, chip_x + 118, 42};
    draw_text_rect(hdc, app->f_bold, wcol, &r4, buf, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* Buttons on right */
    int bx = W - 18;
    if (s->race_over) {
        app->rc_new.right = bx;
        app->rc_new.left = bx - 110;
        app->rc_new.top = 12;
        app->rc_new.bottom = 44;
        draw_button(hdc, app, app->rc_new, "New race (N)", COL_GREEN, RGB(18, 24, 20),
                    true, app->hover_btn == 3);
        bx = app->rc_new.left - 10;
        SetRectEmpty(&app->rc_pause);
    } else {
        SetRectEmpty(&app->rc_new);
    }

    app->rc_stop.right = bx;
    app->rc_stop.left = bx - 112;
    app->rc_stop.top = 12;
    app->rc_stop.bottom = 44;
    draw_button(hdc, app, app->rc_stop,
                s->race_over ? "Ended" : "Stop (Esc)",
                COL_HAZ, COL_CREAM, !s->race_over, app->hover_btn == 2);
    bx = app->rc_stop.left - 10;

    if (!s->race_over) {
        app->rc_pause.right = bx;
        app->rc_pause.left = bx - 120;
        app->rc_pause.top = 12;
        app->rc_pause.bottom = 44;
        draw_button(hdc, app, app->rc_pause,
                    s->paused ? "Resume (Space)" : "Pause (Space)",
                    s->paused ? COL_GREEN : COL_AMBER,
                    RGB(20, 22, 26), true, app->hover_btn == 1);
    }
}

static void paint_track(HDC hdc, GuiApp *app, int x, int y, int w, int h,
                        const RaceSnapshot *s) {
    draw_round_rect(hdc, x, y, w, h, 14, COL_CARD, COL_BORDER, 1);

    double cx = x + w / 2.0;
    double cy = y + h / 2.0;
    double outer_rx = (w - 86) / 2.0;
    double outer_ry = (h - 90) / 2.0;
    if (outer_rx < 80) outer_rx = 80;
    if (outer_ry < 70) outer_ry = 70;
    double road_w = 56.0 + (s->car_count > 4 ? (s->car_count - 4) * 5.0 : 0.0);
    if (road_w > 96.0) road_w = 96.0;
    double mid_rx = outer_rx - road_w / 2.0;
    double mid_ry = outer_ry - road_w / 2.0;
    double inner_rx = outer_rx - road_w;
    double inner_ry = outer_ry - road_w;

    /* Outer turf rim */
    HBRUSH kerb_br = CreateSolidBrush(COL_KERB);
    HPEN null_pen = (HPEN)GetStockObject(NULL_PEN);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, kerb_br);
    HPEN old_pen = (HPEN)SelectObject(hdc, null_pen);
    Ellipse(hdc, (int)(cx - outer_rx - 6), (int)(cy - outer_ry - 6),
                 (int)(cx + outer_rx + 6), (int)(cy + outer_ry + 6));
    DeleteObject(kerb_br);

    /* Asphalt track */
    HBRUSH trk_br = CreateSolidBrush(COL_TRACK);
    SelectObject(hdc, trk_br);
    Ellipse(hdc, (int)(cx - outer_rx), (int)(cy - outer_ry),
                 (int)(cx + outer_rx), (int)(cy + outer_ry));
    DeleteObject(trk_br);

    /* Boost zones (40-50%, 70-75%) */
    if (app->cfg->boost_zones) {
        static const double BZ[2][2] = {{0.40, 0.50}, {0.70, 0.75}};
        HPEN bz_pen = CreatePen(PS_SOLID, (int)(road_w - 8), RGB(50, 108, 128));
        SelectObject(hdc, bz_pen);
        for (int z = 0; z < 2; z++) {
            double p0x, p0y;
            oval_point(cx, cy, mid_rx, mid_ry, BZ[z][0], &p0x, &p0y);
            MoveToEx(hdc, (int)p0x, (int)p0y, NULL);
            for (int step = 1; step <= 18; step++) {
                double f = BZ[z][0] + (BZ[z][1] - BZ[z][0]) * ((double)step / 18.0);
                double px, py;
                oval_point(cx, cy, mid_rx, mid_ry, f, &px, &py);
                LineTo(hdc, (int)px, (int)py);
            }
        }
        DeleteObject(bz_pen);
        SelectObject(hdc, null_pen);
    }

    /* Inner turf */
    HBRUSH turf_br = CreateSolidBrush(COL_TURF);
    SelectObject(hdc, turf_br);
    Ellipse(hdc, (int)(cx - inner_rx), (int)(cy - inner_ry),
                 (int)(cx + inner_rx), (int)(cy + inner_ry));
    DeleteObject(turf_br);

    /* Center dashed racing line */
    HPEN lane_pen = CreatePen(PS_DASH, 1, COL_LANE);
    SelectObject(hdc, lane_pen);
    SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Ellipse(hdc, (int)(cx - mid_rx), (int)(cy - mid_ry),
                 (int)(cx + mid_rx), (int)(cy + mid_ry));
    DeleteObject(lane_pen);

    /* Start / Finish checkered line at top (frac = 0) */
    int fx = (int)cx;
    int fy0 = (int)(cy - outer_ry);
    int sq = 6;
    int rows = (int)(road_w / sq);
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < 2; c++) {
            COLORREF col = ((r + c) % 2 == 0) ? COL_CREAM : RGB(24, 24, 28);
            RECT sr = {fx - sq + c * sq, fy0 + r * sq, fx + c * sq, fy0 + (r + 1) * sq};
            HBRUSH sb = CreateSolidBrush(col);
            FillRect(hdc, &sr, sb);
            DeleteObject(sb);
        }
    }

    /* Center infield telemetry */
    const char *status_str = s->race_over ? "RACE OVER"
                           : (s->paused ? "PAUSED" : "RACING");
    COLORREF status_col = s->race_over ? COL_AMBER
                        : (s->paused ? COL_HAZ : COL_GREEN);
    draw_text(hdc, app->f_bold, status_col, (int)cx, (int)cy - 44, status_str, TA_CENTER | TA_TOP);

    if (s->has_winner) {
        char wbuf[64];
        snprintf(wbuf, sizeof(wbuf), "WINNER: %s", s->winner);
        draw_text(hdc, app->f_title, COL_AMBER, (int)cx, (int)cy - 20, wbuf, TA_CENTER | TA_TOP);
    } else if (s->current_turn_id >= 0 && s->current_turn_id < s->car_count) {
        char abuf[64];
        snprintf(abuf, sizeof(abuf), "ACTIVE: %s", s->cars[s->current_turn_id].name);
        draw_text(hdc, app->f_title, COL_CREAM, (int)cx, (int)cy - 20, abuf, TA_CENTER | TA_TOP);
    } else {
        draw_text(hdc, app->f_title, COL_STEEL, (int)cx, (int)cy - 20, "WAITING...", TA_CENTER | TA_TOP);
    }

    char info[96];
    snprintf(info, sizeof(info), "Finish: %.0f units  |  %d cars  |  %d ms quantum",
             s->finish_line, s->car_count, s->quantum_ms);
    draw_text(hdc, app->f_small, COL_CREAM, (int)cx, (int)cy + 16, info, TA_CENTER | TA_TOP);

    if (app->cfg->boost_zones) {
        draw_text(hdc, app->f_small, COL_CYAN, (int)cx, (int)cy + 36,
                  "Cyan zones = Boost x1.5 (40-50%, 70-75%)", TA_CENTER | TA_TOP);
    }

    /* Draw cars along lanes */
    for (int i = 0; i < s->car_count; i++) {
        const CarView *cv = &s->cars[i];
        double target = s->finish_line > 0 ? (cv->position / s->finish_line) : 0.0;
        if (target > 1.0) target = 1.0;
        if (target < 0.0) target = 0.0;
        app->eased_pos[i] += (target - app->eased_pos[i]) * 0.25;
        if (fabs(target - app->eased_pos[i]) < 0.001) app->eased_pos[i] = target;

        double lane_t = (s->car_count > 1)
            ? ((double)i / (double)(s->car_count - 1) - 0.5) * (road_w - 22.0)
            : 0.0;
        double car_x, car_y;
        oval_point(cx, cy, mid_rx + lane_t, mid_ry + lane_t, app->eased_pos[i], &car_x, &car_y);

        COLORREF lcol = LIVERY[i % LIVERY_COUNT];
        bool is_running = (cv->status == CAR_RUNNING);
        bool is_blocked = (cv->status == CAR_BLOCKED);

        /* Active turn glow */
        if (is_running) {
            HPEN gp = CreatePen(PS_SOLID, 3, COL_AMBER);
            SelectObject(hdc, gp);
            SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Ellipse(hdc, (int)car_x - 16, (int)car_y - 16, (int)car_x + 16, (int)car_y + 16);
            DeleteObject(gp);
        }

        /* Car body */
        int rad = is_running ? 12 : 10;
        HBRUSH cb = CreateSolidBrush(is_blocked ? COL_HAZ : lcol);
        HPEN cp = CreatePen(PS_SOLID, 2, is_running ? COL_CREAM : RGB(22, 24, 28));
        SelectObject(hdc, cb);
        SelectObject(hdc, cp);
        Ellipse(hdc, (int)car_x - rad, (int)car_y - rad, (int)car_x + rad, (int)car_y + rad);
        DeleteObject(cb);
        DeleteObject(cp);

        /* Car id number */
        char num[8];
        snprintf(num, sizeof(num), "%d", cv->id);
        draw_text(hdc, app->f_small, RGB(15, 18, 22), (int)car_x, (int)car_y - 7, num, TA_CENTER | TA_TOP);
    }

    /* Weather overlay */
    if (s->weather == WEATHER_RAIN) {
        HPEN rp = CreatePen(PS_SOLID, 1, RGB(115, 185, 235));
        SelectObject(hdc, rp);
        int off = (app->anim_tick * 9) % 40;
        for (int i = 0; i < 48; i++) {
            int rx = x + 16 + ((i * 53 + off) % (w - 32));
            int ry = y + 16 + ((i * 37 + app->anim_tick * 11) % (h - 32));
            MoveToEx(hdc, rx, ry, NULL);
            LineTo(hdc, rx - 6, ry + 14);
        }
        DeleteObject(rp);
    } else if (s->weather == WEATHER_FOG) {
        HPEN fp = CreatePen(PS_SOLID, 2, RGB(120, 132, 145));
        SelectObject(hdc, fp);
        for (int i = 0; i < 6; i++) {
            int fy = y + 40 + i * (h / 7);
            int shift = (app->anim_tick + i * 19) % 60 - 30;
            MoveToEx(hdc, x + 40 + shift, fy, NULL);
            LineTo(hdc, x + w - 80 + shift, fy);
        }
        DeleteObject(fp);
    }

    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
}

static void paint_dial(HDC hdc, GuiApp *app, int x, int y, int w, int h,
                       const RaceSnapshot *s) {
    draw_round_rect(hdc, x, y, w, h, 14, COL_CARD, COL_BORDER, 1);
    draw_text(hdc, app->f_bold, COL_CREAM, x + 16, y + 12,
              "Round-Robin Scheduler Dial", TA_LEFT | TA_TOP);

    int cx = x + w / 2;
    int cy = y + h / 2 + 12;
    int rad = (h < w ? h : w) / 2 - 42;
    if (rad < 42) rad = 42;

    HPEN ring_p = CreatePen(PS_SOLID, 2, COL_BORDER);
    HPEN old_p = (HPEN)SelectObject(hdc, ring_p);
    HBRUSH old_b = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Ellipse(hdc, cx - rad, cy - rad, cx + rad, cy + rad);
    DeleteObject(ring_p);

    for (int i = 0; i < s->car_count; i++) {
        const CarView *cv = &s->cars[i];
        double ang = -M_PI / 2.0 + ((double)i / (double)s->car_count) * 2.0 * M_PI;
        int nx = cx + (int)(cos(ang) * rad);
        int ny = cy + (int)(sin(ang) * rad);

        COLORREF col = LIVERY[i % LIVERY_COUNT];
        bool active = (s->current_turn_id == cv->id && !s->race_over);
        if (active) {
            HPEN hand = CreatePen(PS_SOLID, 4, COL_AMBER);
            SelectObject(hdc, hand);
            MoveToEx(hdc, cx, cy, NULL);
            LineTo(hdc, nx, ny);
            DeleteObject(hand);
        }

        int nr = active ? 16 : 12;
        COLORREF fill = cv->status == CAR_FINISHED ? RGB(70, 78, 86)
                      : (cv->status == CAR_BLOCKED ? COL_HAZ : col);
        HBRUSH nb = CreateSolidBrush(fill);
        HPEN np = CreatePen(PS_SOLID, 2, active ? COL_CREAM : COL_HDR);
        SelectObject(hdc, nb);
        SelectObject(hdc, np);
        Ellipse(hdc, nx - nr, ny - nr, nx + nr, ny + nr);
        DeleteObject(nb);
        DeleteObject(np);

        char idbuf[8];
        snprintf(idbuf, sizeof(idbuf), "%d", cv->id);
        draw_text(hdc, app->f_small,
                  cv->status == CAR_FINISHED ? COL_STEEL : RGB(15, 18, 22),
                  nx, ny - 7, idbuf, TA_CENTER | TA_TOP);
    }

    /* Center hub */
    HBRUSH hb = CreateSolidBrush(COL_HDR);
    HPEN hp = CreatePen(PS_SOLID, 2, COL_AMBER);
    SelectObject(hdc, hb);
    SelectObject(hdc, hp);
    Ellipse(hdc, cx - 22, cy - 22, cx + 22, cy + 22);
    DeleteObject(hb);
    DeleteObject(hp);

    char tbuf[16];
    snprintf(tbuf, sizeof(tbuf), "T%d", s->turn_number);
    draw_text(hdc, app->f_bold, COL_CREAM, cx, cy - 9, tbuf, TA_CENTER | TA_TOP);

    SelectObject(hdc, old_p);
    SelectObject(hdc, old_b);
}

static void paint_tower(HDC hdc, GuiApp *app, int x, int y, int w, int h,
                        const RaceSnapshot *s) {
    draw_round_rect(hdc, x, y, w, h, 14, COL_CARD, COL_BORDER, 1);
    draw_text(hdc, app->f_bold, COL_CREAM, x + 16, y + 12,
              "Timing Tower", TA_LEFT | TA_TOP);

    /* Sort indices by finish order, then descending position */
    int order[MAX_CARS];
    for (int i = 0; i < s->car_count; i++) order[i] = i;
    for (int i = 0; i < s->car_count; i++) {
        for (int j = i + 1; j < s->car_count; j++) {
            double pi = s->cars[order[i]].position;
            double pj = s->cars[order[j]].position;
            if (pj > pi) {
                int tmp = order[i];
                order[i] = order[j];
                order[j] = tmp;
            }
        }
    }

    int row_y = y + 38;
    int row_h = 26;
    int max_rows = (h - 46) / row_h;
    if (max_rows > s->car_count) max_rows = s->car_count;

    for (int k = 0; k < max_rows; k++) {
        const CarView *cv = &s->cars[order[k]];
        COLORREF lcol = LIVERY[cv->id % LIVERY_COUNT];

        if (cv->status == CAR_RUNNING) {
            draw_round_rect(hdc, x + 10, row_y, w - 20, row_h - 3, 6,
                            RGB(60, 56, 44), COL_AMBER, 1);
        }

        char rank[32];
        snprintf(rank, sizeof(rank), "%d. %-8s", k + 1, cv->name);
        draw_text(hdc, app->f_mono, cv->status == CAR_RUNNING ? COL_CREAM : lcol,
                  x + 16, row_y + 4, rank, TA_LEFT | TA_TOP);

        /* Progress bar */
        int bar_x = x + 128;
        int bar_w = w - 250;
        if (bar_w > 30) {
            draw_round_rect(hdc, bar_x, row_y + 8, bar_w, 8, 4, COL_HDR, COL_BORDER, 0);
            double frac = s->finish_line > 0 ? cv->position / s->finish_line : 0.0;
            if (frac > 1.0) frac = 1.0;
            int fw = (int)(frac * bar_w);
            if (fw > 2) {
                draw_round_rect(hdc, bar_x, row_y + 8, fw, 8, 4, lcol, lcol, 0);
            }
        }

        const char *st_short = cv->status == CAR_RUNNING ? "RUN"
                             : (cv->status == CAR_FINISHED ? "FIN"
                             : (cv->status == CAR_BLOCKED ? "BLK" : "WAIT"));
        COLORREF st_col = cv->status == CAR_RUNNING ? COL_AMBER
                        : (cv->status == CAR_FINISHED ? COL_GREEN
                        : (cv->status == CAR_BLOCKED ? COL_HAZ : COL_STEEL));

        char meta[48];
        snprintf(meta, sizeof(meta), "%5.1f  T%-2d %s", cv->position, cv->turns_taken, st_short);
        draw_text(hdc, app->f_small, st_col, x + w - 16, row_y + 5, meta, TA_RIGHT | TA_TOP);

        row_y += row_h;
    }
}

static void paint_ticker(HDC hdc, GuiApp *app, int x, int y, int w, int h,
                         const RaceSnapshot *s) {
    draw_round_rect(hdc, x, y, w, h, 14, COL_CARD, COL_BORDER, 1);
    draw_text(hdc, app->f_bold, COL_CREAM, x + 16, y + 10,
              "Event Ticker", TA_LEFT | TA_TOP);

    int ly = y + 32;
    int line_h = 17;
    int max_lines = (h - 40) / line_h;
    int start = s->recent_log_count > max_lines ? s->recent_log_count - max_lines : 0;
    for (int i = start; i < s->recent_log_count; i++) {
        COLORREF col = (i == s->recent_log_count - 1) ? COL_CREAM : COL_STEEL;
        RECT lr = {x + 14, ly, x + w - 14, ly + line_h};
        draw_text_rect(hdc, app->f_small, col, &lr, s->recent_log[i],
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        ly += line_h;
    }
}

static void paint_all(HDC hdc, GuiApp *app, int W, int H) {
    RaceSnapshot snap;
    bool has = false;
    EnterCriticalSection(&app->snap_cs);
    if (app->has_snap) {
        snap = app->latest;
        has = true;
    }
    LeaveCriticalSection(&app->snap_cs);

    RECT bg = {0, 0, W, H};
    HBRUSH hbr = CreateSolidBrush(COL_BG);
    FillRect(hdc, &bg, hbr);
    DeleteObject(hbr);

    if (!has) return;

    paint_header(hdc, app, W, &snap);

    int pad = 16;
    int top = 56 + pad;
    int body_h = H - top - pad;
    int right_w = 400;
    if (W < 980) right_w = 340;
    int left_w = W - right_w - pad * 3;
    if (left_w < 300) left_w = 300;

    paint_track(hdc, app, pad, top, left_w, body_h, &snap);

    int rx = pad * 2 + left_w;
    int dial_h = (int)(body_h * 0.36);
    int tower_h = (int)(body_h * 0.37);
    int ticker_h = body_h - dial_h - tower_h - pad * 2;
    if (ticker_h < 80) ticker_h = 80;

    paint_dial(hdc, app, rx, top, right_w, dial_h, &snap);
    paint_tower(hdc, app, rx, top + dial_h + pad, right_w, tower_h, &snap);
    paint_ticker(hdc, app, rx, top + dial_h + tower_h + pad * 2, right_w, ticker_h, &snap);
}

/* ---------- Win32 Window Procedure ---------- */

static bool pt_in_rect(RECT r, int x, int y) {
    POINT pt = {x, y};
    return !IsRectEmpty(&r) && PtInRect(&r, pt);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    GuiApp *app = g_app;
    switch (msg) {
        case WM_ERASEBKGND:
            return 1; /* double-buffered */

        case WM_TIMER:
            if (wp == ID_TIMER_ANIM && app) {
                app->anim_tick++;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_MOUSEMOVE: {
            if (!app) return 0;
            int mx = (short)LOWORD(lp);
            int my = (short)HIWORD(lp);
            int prev = app->hover_btn;
            if (pt_in_rect(app->rc_pause, mx, my)) app->hover_btn = 1;
            else if (pt_in_rect(app->rc_stop, mx, my)) app->hover_btn = 2;
            else if (pt_in_rect(app->rc_new, mx, my)) app->hover_btn = 3;
            else app->hover_btn = 0;
            if (app->hover_btn != prev) InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            if (!app) return 0;
            int mx = (short)LOWORD(lp);
            int my = (short)HIWORD(lp);
            if (pt_in_rect(app->rc_pause, mx, my)) {
                toggle_pause(app);
            } else if (pt_in_rect(app->rc_stop, mx, my)) {
                stop_race(app);
            } else if (pt_in_rect(app->rc_new, mx, my)) {
                start_race(app, true);
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (!app) return 0;
            if (wp == VK_SPACE) toggle_pause(app);
            else if (wp == VK_ESCAPE) stop_race(app);
            else if (wp == 'N' || wp == 'n') {
                EnterCriticalSection(&app->snap_cs);
                bool over = app->has_snap && app->latest.race_over;
                LeaveCriticalSection(&app->snap_cs);
                if (over) start_race(app, true);
            }
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            int W = rc.right - rc.left;
            int H = rc.bottom - rc.top;
            if (W > 0 && H > 0 && app) {
                HDC mem = CreateCompatibleDC(hdc);
                HBITMAP bmp = CreateCompatibleBitmap(hdc, W, H);
                HBITMAP old_bmp = (HBITMAP)SelectObject(mem, bmp);
                paint_all(mem, app, W, H);
                BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
                SelectObject(mem, old_bmp);
                DeleteObject(bmp);
                DeleteDC(mem);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_GETMINMAXINFO: {
            MINMAXINFO *mmi = (MINMAXINFO *)lp;
            mmi->ptMinTrackSize.x = 960;
            mmi->ptMinTrackSize.y = 620;
            return 0;
        }

        case WM_CLOSE:
            if (app) stop_race(app);
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, ID_TIMER_ANIM);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int gui_run(RaceConfig *cfg) {
    GuiApp app;
    memset(&app, 0, sizeof(app));
    app.cfg = cfg;
    InitializeCriticalSection(&app.snap_cs);
    g_app = &app;

    app.f_title = CreateFontA(20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    app.f_bold  = CreateFontA(15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    app.f_reg   = CreateFontA(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    app.f_small = CreateFontA(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
    app.f_mono  = CreateFontA(14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, FIXED_PITCH, "Consolas");

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "RoundRobinGrandPrixClass";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassA(&wc);

    int win_w = 1200, win_h = 740;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - win_w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - win_h) / 2;

    app.hwnd = CreateWindowA(
        wc.lpszClassName,
        "Round-Robin Grand Prix (C + Win32 GUI)",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        sx, sy, win_w, win_h,
        NULL, NULL, wc.hInstance, NULL
    );

    if (!app.hwnd) {
        fprintf(stderr, "Failed to create GUI window.\n");
        DeleteCriticalSection(&app.snap_cs);
        return 1;
    }

    start_race(&app, false);
    SetTimer(app.hwnd, ID_TIMER_ANIM, 16, NULL);

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (app.sched_running) {
        stop_race(&app);
        pthread_join(app.sched_thread, NULL);
        RaceSnapshot final_snap;
        race_state_snapshot(&app.state, &final_snap);
        console_print_results(&final_snap);
        printf("All %d threads joined.\n", app.sched.total_threads);
        race_state_destroy(&app.state);
        app.sched_running = false;
    }

    DeleteObject(app.f_title);
    DeleteObject(app.f_bold);
    DeleteObject(app.f_reg);
    DeleteObject(app.f_small);
    DeleteObject(app.f_mono);
    DeleteCriticalSection(&app.snap_cs);
    g_app = NULL;
    return 0;
}

#else /* Non-Windows fallback */

#include <stdio.h>

int gui_run(RaceConfig *cfg) {
    (void)cfg;
    fprintf(stderr, "GUI mode is currently implemented for Windows (Win32 GDI) only.\n");
    return 1;
}

#endif /* _WIN32 */
