#include "match_timer.h"

void match_timer_init(struct match_timer *timer) {
    *timer = (struct match_timer){0};
}

void match_timer_start(struct match_timer *timer, uint64_t now_ms) {
    if (timer->running || timer->finished) return;
    timer->started_ms = now_ms;
    timer->running = true;
}

uint64_t match_timer_elapsed_ms(const struct match_timer *timer, uint64_t now_ms) {
    /* now can trail started_ms slightly (event time vs. clock read): never underflow */
    if (!timer->running || now_ms < timer->started_ms) return timer->elapsed_ms;
    return timer->elapsed_ms + (now_ms - timer->started_ms);
}

void match_timer_pause(struct match_timer *timer, uint64_t now_ms) {
    if (!timer->running) return;
    timer->elapsed_ms = match_timer_elapsed_ms(timer, now_ms);
    timer->running = false;
}

void match_timer_finish(struct match_timer *timer, uint64_t now_ms) {
    match_timer_pause(timer, now_ms);
    timer->finished = true;
}
