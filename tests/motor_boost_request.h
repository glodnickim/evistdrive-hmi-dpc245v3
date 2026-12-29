/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Test copy of the motor receiver, unchanged: motor repository src/boost_request.c at b2e9361.
 * One tick is 0.25 ms. */
#include <stdbool.h>
#include <stdint.h>
#define HALF_SECOND_TICKS 2000u
#define FRAME_GAP_TICKS 4000u
static struct {
    uint32_t last_tick, stable_since, edge_tick;
    uint8_t level;
    bool initialized, light, up, pending;
} request;

void boost_request_reset(void)
{
    request.initialized = false;
    request.pending = false;
    request.up = false;
}
bool boost_request_feed(uint8_t level, bool light, bool up, uint32_t tick)
{
    bool changed, rising;
    if (!request.initialized || (uint32_t)(tick - request.last_tick) > FRAME_GAP_TICKS || level == 6u) {
        request.initialized = level != 6u;
        request.level = level; request.light = light; request.up = up;
        request.last_tick = tick; request.stable_since = tick; request.pending = false;
        return false;
    }
    changed = level != request.level || light != request.light;
    rising = up && !request.up;
    request.last_tick = tick; request.up = up;
    if (changed) {
        request.level = level; request.light = light; request.stable_since = tick;
        request.pending = false;
        return false;
    }
    if (rising && (uint32_t)(tick - request.stable_since) >= HALF_SECOND_TICKS) {
        request.pending = true;
        request.edge_tick = tick;
    }
    if (request.pending && (uint32_t)(tick - request.edge_tick) >= HALF_SECOND_TICKS) {
        request.pending = false;
        return true;
    }
    return false;
}
