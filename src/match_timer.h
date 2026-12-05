#ifndef MATCH_TIMER_H
#define MATCH_TIMER_H

#include <stdbool.h>
#include <stdint.h>

/* Pausable stopwatch on a caller-supplied monotonic clock (ms). */
struct match_timer {
    uint64_t elapsed_ms;   /* accumulated before the current run */
    uint64_t started_ms;   /* start of the current run */
    bool running;
    bool finished;         /* frozen by "winner" until reset */
};

void match_timer_init(struct match_timer *timer);
void match_timer_start(struct match_timer *timer, uint64_t now_ms);
void match_timer_pause(struct match_timer *timer, uint64_t now_ms);
void match_timer_finish(struct match_timer *timer, uint64_t now_ms);
uint64_t match_timer_elapsed_ms(const struct match_timer *timer, uint64_t now_ms);

#endif
