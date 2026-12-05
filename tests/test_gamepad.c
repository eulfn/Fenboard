#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <linux/input-event-codes.h>
#include "gamepad.h"

int main(void) {
    struct pad_axes a;
    bool xpad[PAD_ABS_COUNT] = {0};
    xpad[ABS_X] = xpad[ABS_Y] = xpad[ABS_RX] = xpad[ABS_RY] = xpad[ABS_Z] = xpad[ABS_RZ] = true;
    pad_pick_axes(xpad, &a);
    assert(a.rx == ABS_RX && a.ry == ABS_RY && a.lt == ABS_Z && a.rt == ABS_RZ);

    bool hid[PAD_ABS_COUNT] = {0};  /* e.g. 20bc:5001 */
    hid[ABS_X] = hid[ABS_Y] = hid[ABS_Z] = hid[ABS_RZ] = hid[ABS_GAS] = hid[ABS_BRAKE] = true;
    pad_pick_axes(hid, &a);
    assert(a.lx == ABS_X && a.rx == ABS_Z && a.ry == ABS_RZ && a.lt == ABS_BRAKE && a.rt == ABS_GAS);

    bool bare[PAD_ABS_COUNT] = {0};  /* d-pad-only pad */
    pad_pick_axes(bare, &a);
    assert(a.lx == -1 && a.rx == -1 && a.lt == -1);

    assert(pad_norm_stick(128, 0, 255, 15) == 0);           /* centered */
    assert(pad_norm_stick(140, 0, 255, 15) == 0);           /* inside deadzone */
    assert(pad_norm_stick(0, 0, 255, 15) == -1);
    assert(pad_norm_stick(255, 0, 255, 15) == 1);
    assert(fabs(pad_norm_stick(-16384, -32768, 32767, 128) + 0.5) < 0.01);
    assert(pad_norm_trigger(0, 0, 255, 15) == 0);
    assert(pad_norm_trigger(255, 0, 255, 15) == 1);
    assert(fabs(pad_norm_trigger(512, 0, 1023, 0) - 0.5) < 0.01);
    assert(pad_norm_stick(5, 5, 5, 0) == 0);                /* degenerate range */
    puts("gamepad: ok");
    return 0;
}
