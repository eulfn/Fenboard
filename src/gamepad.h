#ifndef GAMEPAD_H
#define GAMEPAD_H

#include <stdbool.h>

#define PAD_ABS_COUNT 64   /* ABS_CNT */

/* Which ABS codes carry each control on one device; -1 = not present. */
struct pad_axes { int lx, ly, rx, ry, lt, rt; };

/* has[code] = device reports ABS code. Handles both common layouts:
 *   xpad/XInput style: right stick RX/RY, triggers Z/RZ
 *   generic HID pads:  right stick Z/RZ,  triggers BRAKE/GAS */
void pad_pick_axes(const bool has[PAD_ABS_COUNT], struct pad_axes *out);

/* Stick axis -> -1..1 with the device's flat zone as deadzone. */
double pad_norm_stick(int v, int min, int max, int flat);
/* Trigger axis -> 0..1 (released .. fully pressed). */
double pad_norm_trigger(int v, int min, int max, int flat);

#endif
