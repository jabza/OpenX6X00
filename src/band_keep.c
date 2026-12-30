/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  The bands an app tunes across, left as it found them (band_keep.h)
 */
#include "band_keep.h"

#include "cfg/cfg_api.h"
#include "screen_main.h"

#define KEPT_MAX 40     /* more bands than the band list has */

static cfg_band_dial_t kept[KEPT_MAX];
static int             kept_n;
static int32_t         own = -1;   /* the band in use when the app opened: the backup memory's */
static cfg_vfos_t      vfos;       /* the VFO in use then, and the other one */
static bool            on;

/* The band's dial, unless it is taken already: a later visit finds the app's in it */
static void keep(int32_t id) {
    if (!on || id == own) return;
    for (int i = 0; i < kept_n; i++)
        if (kept[i].band_id == id) return;
    if (kept_n < KEPT_MAX && cfg_band_dial_get_id(id, &kept[kept_n])) kept_n++;
}

void band_keep_begin(void) {
    if (on) return;
    kept_n = 0;
    own    = cfg_band_current();
    on     = true;
    cfg_vfos_get(&vfos);
    cfg_on_band_enter(keep);
}

void band_keep_tune(int32_t freq) {
    if (on) keep(cfg_band_of(freq));
}

bool band_keep_end(void) {
    if (!on) return false;
    on = false;
    cfg_vfos_t now;

    cfg_vfos_get(&now);
    /* A/B meanwhile, by the key, CAT or the browser: the backup memory goes into the VFO in use, so that one first */
    if (now.vfo != vfos.vfo) cfg_vfo_toggle();
    mem_load(MEM_BACKUP_ID);    /* the radio back where the app opened, also when it kept no other band */
    for (int i = 0; i < kept_n; i++) cfg_band_dial_put(&kept[i]);
    cfg_vfos_put(&vfos);
    kept_n = 0;
    return true;
}
