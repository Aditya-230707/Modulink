#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "modules.h"

#define REACTION_US 850000LL
#define HOLD_US 3000000LL
#define HOLD_MOVE_PX 18

typedef struct {
    module_id_t last_stable;
    module_id_t pending;
    int64_t until;
} reaction_t;

static inline bool recognized_module(module_id_t id)
{
    return id == MODULE_CAMERA || id == MODULE_AUDIO || id == MODULE_MIC ||
           id == MODULE_LED || id == MODULE_BUTTON;
}

/* A stable ID is consumed once. Loss cancels an animation, but transient bus
 * errors do not rearm it. A stable NONE or different ID does rearm it. */
static inline void reaction_observe(reaction_t *r, bool stable, module_id_t id,
                                    bool home, int64_t now)
{
    if (!stable) {
        r->pending = MODULE_NONE;
        return;
    }
    if (id == r->last_stable) return;
    r->last_stable = id;
    r->pending = home && recognized_module(id) ? id : MODULE_NONE;
    r->until = now + REACTION_US;
}

static inline module_id_t reaction_dispatch(reaction_t *r, bool home,
                                            bool held, int64_t now)
{
    if (!home) r->pending = MODULE_NONE;
    if (!recognized_module(r->pending) || held || now < r->until)
        return MODULE_NONE;
    module_id_t id = r->pending;
    r->pending = MODULE_NONE;
    return id;
}

typedef struct {
    bool down, cancelled, fired;
    int x, y;
    int64_t since;
} hold_t;

/* A new touch on the face must remain within the tolerance for three seconds.
 * Release, drag, or departure from home cannot trigger a second action. */
static inline bool hold_update(hold_t *h, bool home, bool pressed,
                               int x, int y, int64_t now)
{
    if (!pressed) { h->down = false; return false; }
    if (!h->down) {
        *h = (hold_t){ .down = true, .cancelled = !home,
                       .x = x, .y = y, .since = now };
    }
    int dx = x - h->x, dy = y - h->y;
    if (!home || dx*dx + dy*dy > HOLD_MOVE_PX*HOLD_MOVE_PX) h->cancelled = true;
    if (h->cancelled || h->fired || now - h->since < HOLD_US) return false;
    h->fired = true;
    return true;
}
