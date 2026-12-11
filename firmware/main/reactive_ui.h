#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "modules.h"

#define REACTION_US 850000LL
#define HOLD_US 3000000LL
#define HOLD_MOVE_PX 18

#define UI_EXPANDER ((module_id_t)9) /* UI target only; not an ID strap */
#define UI_MIC_SIGNAL ((module_id_t)10) /* Signal heuristic, not an ID strap */
#define MIC_PROBE_US 2200000LL
#define MIC_PROBE_MIN_DBFS (-75)
#define MIC_PROBE_MAX_DBFS (-3)
#define MIC_PROBE_WINDOWS 3

typedef struct {
    module_id_t pending;
    int64_t until;
} reaction_t;

static inline bool recognized_module(module_id_t id)
{
    return id == MODULE_CAMERA || id == MODULE_AUDIO || id == MODULE_MIC ||
           id == MODULE_LED || id == MODULE_BUTTON;
}

static inline bool recognized_target(module_id_t id)
{
    return recognized_module(id) || id == UI_EXPANDER || id == UI_MIC_SIGNAL;
}

/* Require several independent meter updates; the unconnected SD pulldown
 * should yield zero variance. This is signal evidence, not silicon identity. */
static inline bool mic_probe_sample(unsigned *hits, bool changing, int dbfs)
{
    if (!changing || dbfs < MIC_PROBE_MIN_DBFS || dbfs > MIC_PROBE_MAX_DBFS)
        *hits = 0;
    else if (*hits < MIC_PROBE_WINDOWS)
        ++*hits;
    return *hits >= MIC_PROBE_WINDOWS;
}

typedef struct {
    bool expander_seen, camera_seen;
    module_id_t last_stable;
    int64_t expander_last_ready;
} connection_events_t;

/* Consume independent connection edges, not a continually selected page.
 * Three stable MCP samples are required; short I2C errors do not rearm.
 * A new explicit ID wins over the plain expander; a genuine camera reply
 * wins over the plain expander when both appear together. */
static inline module_id_t connection_observe(connection_events_t *c,
                                              module_snapshot_t m,
                                              bool camera_online, int64_t now)
{
    bool camera_new = camera_online && !c->camera_seen;
    c->camera_seen = camera_online;
    if (m.expander_ready) c->expander_last_ready = now;
    else if (now - c->expander_last_ready >= 750000LL) c->expander_seen = false;
    bool valid = m.expander_ready && m.stable;
    bool expander_new = valid && !c->expander_seen;
    bool id_new = valid && m.id != c->last_stable;
    if (valid) {
        c->expander_seen = true;
        c->last_stable = m.id;
    }
    if ((id_new || expander_new) && recognized_module(m.id))
        return m.id;
    if (camera_new) return MODULE_CAMERA;
    if (expander_new && !camera_online) return UI_EXPANDER;
    return MODULE_NONE;
}

static inline bool connection_present(module_id_t target, module_snapshot_t m,
                                      bool camera_online)
{
    if (target == UI_EXPANDER) return m.expander_ready;
    if (target == MODULE_CAMERA && camera_online) return true;
    return recognized_module(target) && m.expander_ready && m.stable && m.id == target;
}

static inline void reaction_begin(reaction_t *r, module_id_t target, int64_t now)
{
    r->pending = target;
    r->until = now + REACTION_US;
}

static inline module_id_t reaction_dispatch(reaction_t *r, bool home,
                                            bool held, int64_t now)
{
    if (!home) r->pending = MODULE_NONE;
    if (!recognized_target(r->pending) || held || now < r->until)
        return MODULE_NONE;
    module_id_t id = r->pending;
    r->pending = MODULE_NONE;
    return id;
}

/* QMI8658C ±4g, 8192 counts/g. Two fast changes, not a steady tilt. */
#define SHAKE_DELTA_COUNTS 5000 /* ~0.61g between samples; ignore light motion */
#define MOTION_GUARD_COUNTS 1800
#define MOTION_GUARD_US 550000LL
#define SHAKE_WINDOW_US 500000LL
#define SHAKE_MIN_GAP_US 35000LL
#define SHAKE_DURATION_US 1600000LL
#define SHAKE_COOLDOWN_US 2500000LL

typedef struct {
    bool initialized;
    int16_t x, y, z;
    int64_t last_sample, first_peak, cooldown_until, motion_until;
} shake_t;

static inline bool shake_sample(shake_t *s, int16_t x, int16_t y, int16_t z,
                                int64_t now)
{
    bool valid = s->initialized && now - s->last_sample <= 250000LL;
    int64_t dx = (int32_t)x - s->x;
    int64_t dy = (int32_t)y - s->y;
    int64_t dz = (int32_t)z - s->z;
    s->x = x; s->y = y; s->z = z;
    s->initialized = true; s->last_sample = now;
    int64_t delta_sq = dx*dx + dy*dy + dz*dz;
    if (valid && delta_sq >= (int64_t)MOTION_GUARD_COUNTS * MOTION_GUARD_COUNTS)
        s->motion_until = now + MOTION_GUARD_US;
    if (!valid || now < s->cooldown_until) {
        s->first_peak = 0;
        return false;
    }
    if (s->first_peak && now - s->first_peak > SHAKE_WINDOW_US)
        s->first_peak = 0;
    if (delta_sq <
        (int64_t)SHAKE_DELTA_COUNTS * SHAKE_DELTA_COUNTS)
        return false;
    if (!s->first_peak) { s->first_peak = now; return false; }
    if (now - s->first_peak < SHAKE_MIN_GAP_US) return false;
    s->first_peak = 0;
    s->cooldown_until = now + SHAKE_COOLDOWN_US;
    return true;
}

static inline bool shake_blocks_touch(const shake_t *s, int64_t now)
{
    return now < s->motion_until;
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
