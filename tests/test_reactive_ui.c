#include <assert.h>
#include <stdio.h>
#include "reactive_ui.h"

int main(void)
{
    reaction_t r = {.pending = MODULE_NONE};
    connection_events_t c = {.last_stable = MODULE_NONE};
    module_snapshot_t m = {.id = MODULE_NONE};
    assert(connection_observe(&c, m, false, 0) == MODULE_NONE);
    assert(connection_observe(&c, m, true, 100) == MODULE_CAMERA);
    assert(connection_present(MODULE_CAMERA, m, true));
    reaction_begin(&r, MODULE_CAMERA, 100);
    assert(reaction_dispatch(&r, true, false, 849999) == MODULE_NONE);
    assert(reaction_dispatch(&r, true, true, 1000000) == MODULE_NONE);
    assert(reaction_dispatch(&r, true, false, 1000000) == MODULE_CAMERA);
    assert(connection_observe(&c, m, true, 2000000) == MODULE_NONE);
    assert(connection_observe(&c, m, false, 3000000) == MODULE_NONE);
    assert(!connection_present(MODULE_CAMERA, m, false));
    assert(connection_observe(&c, m, true, 3100000) == MODULE_CAMERA);
    assert(connection_observe(&c, m, false, 3200000) == MODULE_NONE);
    m.expander_ready = true;
    assert(connection_observe(&c, m, false, 4000000) == MODULE_NONE);
    m.stable = true;
    assert(connection_observe(&c, m, false, 4500000) == UI_EXPANDER);
    assert(connection_present(UI_EXPANDER, m, false));
    reaction_begin(&r, UI_EXPANDER, 4500000);
    assert(reaction_dispatch(&r, true, false, 5400000) == UI_EXPANDER);
    assert(connection_observe(&c, m, false, 6000000) == MODULE_NONE);
    assert(connection_observe(&c, m, true, 6100000) == MODULE_CAMERA);
    assert(connection_observe(&c, m, false, 6200000) == MODULE_NONE);
    assert(connection_observe(&c, m, false, 7000000) == MODULE_NONE);
    m.expander_ready = false; m.stable = false;
    assert(connection_observe(&c, m, false, 7100000) == MODULE_NONE);
    m.expander_ready = true; m.stable = true;
    assert(connection_observe(&c, m, false, 7200000) == MODULE_NONE);
    m.expander_ready = false; m.stable = false;
    assert(connection_observe(&c, m, false, 8000000) == MODULE_NONE);
    m.expander_ready = true; m.stable = true;
    assert(connection_observe(&c, m, false, 9000000) == UI_EXPANDER);
    for (module_id_t id = MODULE_CAMERA; id <= MODULE_BUTTON; id++) {
        m.id = id;
        assert(connection_observe(&c, m, false, 10000000) == id);
        assert(connection_present(id, m, false));
        reaction_begin(&r, id, 10000000);
        assert(reaction_dispatch(&r, true, false, 11000000) == id);
        assert(connection_observe(&c, m, false, 12000000) == MODULE_NONE);
    }
    reaction_begin(&r, MODULE_MIC, 12000000);
    assert(reaction_dispatch(&r, false, false, 13000000) == MODULE_NONE);
    c = (connection_events_t){.last_stable = MODULE_NONE};
    m.id = MODULE_NONE;
    assert(connection_observe(&c, m, true, 14000000) == MODULE_CAMERA);
    assert(connection_observe(&c, m, false, 15000000) == MODULE_NONE);
    assert(connection_observe(&c, m, false, 16000000) == MODULE_NONE);

    unsigned mic_hits = 0;
    for (int i = 0; i < 20; ++i)
        assert(!mic_probe_sample(&mic_hits, false, -90));
    assert(!mic_probe_sample(&mic_hits, true, -45));
    assert(!mic_probe_sample(&mic_hits, true, -80)); /* reset */
    assert(!mic_probe_sample(&mic_hits, true, -45));
    assert(!mic_probe_sample(&mic_hits, true, -12));
    assert(mic_probe_sample(&mic_hits, true, -45));
    assert(!mic_probe_sample(&mic_hits, true, 0)); /* clipping/noise */
    reaction_begin(&r, UI_MIC_SIGNAL, 17000000);
    assert(reaction_dispatch(&r, true, false, 18000000) == UI_MIC_SIGNAL);
    assert(reaction_dispatch(&r, true, false, 19000000) == MODULE_NONE);

    shake_t sh = {0};
    assert(!shake_sample(&sh, 0, 0, 8192, 100000));
    for (int i = 1; i <= 10; ++i)
        assert(!shake_sample(&sh, i*100, 0, 8192, 100000 + i*50000));
    assert(!shake_sample(&sh, 7500, 0, 8192, 650000));
    assert(!shake_sample(&sh, 7300, 0, 8192, 700000));
    assert(shake_sample(&sh, -6000, 0, 8192, 800000));
    assert(!shake_sample(&sh, 7000, 0, 8192, 900000));
    assert(!shake_sample(&sh, -6000, 0, 8192, 1000000)); /* cooldown */
    assert(!shake_sample(&sh, 0, 0, 8192, 4000000)); /* stale baseline */
    assert(!shake_sample(&sh, 6000, 0, 8192, 4050000));
    assert(!shake_sample(&sh, 6000, 0, 8192, 4250000));
    assert(!shake_sample(&sh, 6000, 0, 8192, 4450000));
    assert(!shake_sample(&sh, -6000, 0, 8192, 4650000)); /* peak expired */
    assert(shake_sample(&sh, 5000, 0, 8192, 4750000));

    /* Motion before the shake threshold already cancels an ongoing hold. */
    shake_t conflict = {0};
    hold_t moving = {0};
    assert(!shake_sample(&conflict, 0, 0, 8192, 1000000));
    assert(!hold_update(&moving, true, true, 120, 100, 1000000));
    assert(!shake_sample(&conflict, 2300, 0, 8192, 1050000));
    assert(shake_blocks_touch(&conflict, 1050000));
    assert(!hold_update(&moving, !shake_blocks_touch(&conflict, 1050000),
                        true, 120, 100, 1050000));
    assert(!shake_blocks_touch(&conflict, 4000000));
    assert(!hold_update(&moving, true, true, 120, 100, 4000000));
    assert(!hold_update(&moving, true, false, 0, 0, 4100000));
    assert(!hold_update(&moving, true, true, 120, 100, 4200000));
    assert(hold_update(&moving, true, true, 120, 100, 7200000));
    shake_t gentle = {0};
    assert(!shake_sample(&gentle, 0, 0, 8192, 100000));
    assert(!shake_sample(&gentle, 3500, 0, 8192, 135000));
    assert(!shake_sample(&gentle, -100, 0, 8192, 175000));
    assert(!shake_sample(&gentle, 3500, 0, 8192, 215000));
    assert(!shake_sample(&gentle, 0, 0, 8192, 255000));
    assert(!shake_sample(&gentle, 5500, 0, 8192, 295000));
    assert(shake_sample(&gentle, -500, 0, 8192, 335000));

    hold_t h = {0};
    assert(!hold_update(&h, true, true, 120, 100, 0));
    assert(!hold_update(&h, true, true, 125, 105, HOLD_US-1));
    assert(hold_update(&h, true, true, 125, 105, HOLD_US));
    assert(!hold_update(&h, true, true, 125, 105, HOLD_US+1));
    assert(!hold_update(&h, true, false, 0, 0, HOLD_US+2));
    assert(!hold_update(&h, true, true, 120, 100, 4000000));
    assert(!hold_update(&h, true, true, 160, 100, 7000000));
    assert(!hold_update(&h, true, true, 120, 100, 7100000));
    assert(!hold_update(&h, false, false, 0, 0, 7200000));
    assert(!hold_update(&h, false, true, 120, 100, 7300000));
    assert(!hold_update(&h, true, true, 120, 100, 11000000));
    assert(!hold_update(&h, true, false, 0, 0, 11000001));
    assert(!hold_update(&h, true, true, 120, 100, 12000000));
    assert(!hold_update(&h, true, false, 0, 0, 13000000));
    assert(!hold_update(&h, true, true, 120, 100, 14000000));
    assert(!hold_update(&h, true, true, 120, 100, 15000000));
    puts("PASS: module and microphone detection, shake filtering/cooldown, hold");
    return 0;
}
