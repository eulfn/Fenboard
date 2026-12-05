#include "gamepad.h"
#include <linux/input-event-codes.h>
#include <stdlib.h>

static int pick(const bool has[PAD_ABS_COUNT], int code) { return has[code] ? code : -1; }

void pad_pick_axes(const bool has[PAD_ABS_COUNT], struct pad_axes *out) {
    out->lx = pick(has, ABS_X);
    out->ly = pick(has, ABS_Y);
    if (has[ABS_RX] && has[ABS_RY]) {
        out->rx = ABS_RX;
        out->ry = ABS_RY;
        out->lt = pick(has, ABS_Z);
        out->rt = pick(has, ABS_RZ);
    } else {
        out->rx = pick(has, ABS_Z);
        out->ry = pick(has, ABS_RZ);
        out->lt = pick(has, ABS_BRAKE);
        out->rt = pick(has, ABS_GAS);
    }
}

double pad_norm_stick(int v, int min, int max, int flat) {
    if (max <= min) return 0;
    double center = (min + (double)max) / 2.0;
    double half = (max - min) / 2.0;
    double d = v - center;
    if (abs((int)d) <= flat) return 0;
    double n = d / half;
    return n < -1 ? -1 : n > 1 ? 1 : n;
}

double pad_norm_trigger(int v, int min, int max, int flat) {
    if (max <= min || v - min <= flat) return 0;
    double n = (v - min) / (double)(max - min);
    return n > 1 ? 1 : n;
}
