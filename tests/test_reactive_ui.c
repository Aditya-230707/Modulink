#include <assert.h>
#include <stdio.h>
#include "reactive_ui.h"

int main(void)
{
    reaction_t r = {.last_stable = MODULE_NONE, .pending = MODULE_NONE};
    reaction_observe(&r, false, MODULE_CAMERA, true, 0);
    assert(r.pending == MODULE_NONE);
    reaction_observe(&r, true, MODULE_CAMERA, true, 100);
    assert(r.pending == MODULE_CAMERA);
    assert(reaction_dispatch(&r, true, false, 849999) == MODULE_NONE);
    assert(reaction_dispatch(&r, true, true, 1000000) == MODULE_NONE);
    assert(reaction_dispatch(&r, true, false, 1000000) == MODULE_CAMERA);
    reaction_observe(&r, true, MODULE_CAMERA, true, 2000000);
    assert(reaction_dispatch(&r, true, false, 4000000) == MODULE_NONE);
    reaction_observe(&r, false, MODULE_NONE, true, 4000000);
    reaction_observe(&r, true, MODULE_CAMERA, true, 4100000);
    assert(r.pending == MODULE_NONE);
    reaction_observe(&r, true, MODULE_NONE, true, 4200000);
    reaction_observe(&r, true, MODULE_MIC, true, 4300000);
    assert(r.pending == MODULE_MIC);
    reaction_observe(&r, false, MODULE_MIC, true, 4400000);
    assert(reaction_dispatch(&r, true, false, 6000000) == MODULE_NONE);
    reaction_observe(&r, true, MODULE_AUDIO, false, 6100000);
    assert(r.pending == MODULE_NONE);
    reaction_observe(&r, true, MODULE_UNKNOWN, true, 6200000);
    assert(r.pending == MODULE_NONE);
    for (module_id_t id = MODULE_CAMERA; id <= MODULE_BUTTON; id++) {
        reaction_observe(&r, true, id, true, 7000000);
        assert(reaction_dispatch(&r, true, false, 8000000) == id);
    }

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
    puts("PASS: module dispatch, cancellation, no repeat, long press, drag, release");
    return 0;
}
