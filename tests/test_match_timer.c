#include <assert.h>
#include <stdio.h>
#include "match_timer.h"

int main(void) {
    struct match_timer t;
    match_timer_init(&t);
    assert(match_timer_elapsed_ms(&t, 1000) == 0);
    match_timer_start(&t, 1000);
    match_timer_start(&t, 2000);                      /* double start keeps first */
    assert(match_timer_elapsed_ms(&t, 3500) == 2500);
    assert(match_timer_elapsed_ms(&t, 999) == 0);     /* clock behind start: no underflow */
    match_timer_pause(&t, 4000);
    assert(match_timer_elapsed_ms(&t, 9000) == 3000); /* frozen while paused */
    match_timer_start(&t, 10000);
    assert(match_timer_elapsed_ms(&t, 10500) == 3500); /* resume accumulates */
    match_timer_finish(&t, 11000);
    match_timer_start(&t, 12000);                     /* finished can't restart */
    assert(!t.running && match_timer_elapsed_ms(&t, 20000) == 4000);
    match_timer_init(&t);
    assert(match_timer_elapsed_ms(&t, 20000) == 0 && !t.finished);
    puts("match_timer: ok");
    return 0;
}
