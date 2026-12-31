/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Host test of ATT, PRE and AGC as one setting each for every band and both VFOs, in the real settings (src/cfg), on a
 *  database made from sql/params.sql with the rows of a version that had them per band and VFO: the first start takes
 *  those of the band in use; a band key, a tune over a band's edge, the VFO key (independent VFOs too), A=B, an app's
 *  hand-back and a restart leave them as they are; a change is both VFOs', which is what the base is told; the bands'
 *  own rows stay as they were, for an older version. ATU, which was one setting already, with them.
 *    shared_rx_x6100 / shared_rx_x6200 <params.sql>
 */

#include "cfg/settings_manager.h"
#include "cfg/settings_manager_api.h"

#include <sqlite3.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

static sqlite3 *db;
static int      fails, checks;

static void check(bool ok, const char *what, long v = 0) {
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s: %ld\n", what, v);
    }
}

static void exec(const std::string &q) {
    char *err = nullptr;

    if (sqlite3_exec(db, q.c_str(), nullptr, nullptr, &err) != SQLITE_OK) {
        printf("SQL failed: %s\n", err ? err : "?");
        exit(2);
    }
}

static std::string rows() {
    std::string   s;
    sqlite3_stmt *st = nullptr;

    sqlite3_prepare_v2(db, "SELECT bands_id, name, val FROM band_params WHERE name LIKE 'vfo__att' OR name LIKE "
                           "'vfo__pre' OR name LIKE 'vfo__agc' ORDER BY 1, 2", -1, &st, nullptr);
    while (sqlite3_step(st) == SQLITE_ROW) {
        s += std::to_string(sqlite3_column_int(st, 0)) + " " + (const char *)sqlite3_column_text(st, 1) + "=" +
             std::to_string(sqlite3_column_int(st, 2)) + ";";
    }
    sqlite3_finalize(st);
    return s;
}

/* att, pre and agc as one number: of the VFO in use as everything shows and sets it, and of both as the base has them */
static long three(int32_t att, int32_t pre, int32_t agc) { return att * 100 + pre * 10 + agc; }

static void all_are(SettingsManager &sm, long want, const char *what) {
    long cur = three(sm.cp_cur_att.get(), sm.cp_cur_pre.get(), sm.cp_cur_agc.get());
    long a   = three(sm.p_band_vfoa_att.get(), sm.p_band_vfoa_pre.get(), sm.p_band_vfoa_agc.get());
    long b   = three(sm.p_band_vfob_att.get(), sm.p_band_vfob_pre.get(), sm.p_band_vfob_agc.get());

    check(cur == want, what, cur);
    check(a == want, (std::string(what) + " (the base's VFO A)").c_str(), a);
    check(b == want, (std::string(what) + " (the base's VFO B)").c_str(), b);
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: shared_rx_test <params.sql>\n");
        return 2;
    }
    std::ifstream     f(argv[1]);
    std::stringstream sql;

    sql << f.rdbuf();
    check(f.good() && sqlite3_open(":memory:", &db) == SQLITE_OK, "params.sql and the database opened");
    exec(sql.str());
    /* 30m, the band in use: PRE on, AGC slow. 20m SSB: ATT on, AGC fast, B other than A. 40m CW: nothing of its own */
    exec("INSERT INTO band_params VALUES (5, 'vfoa_att', 0), (5, 'vfoa_pre', 1), (5, 'vfoa_agc', 1), "
         "(5, 'vfob_pre', 0), (7, 'vfoa_att', 1), (7, 'vfoa_pre', 0), (7, 'vfoa_agc', 2), (7, 'vfob_agc', 0), "
         "(7, 'vfob_pre', 0)");
    exec("INSERT INTO params VALUES ('band_id', 5)");
    const std::string before = rows();

    check(cfg_db_init(db), "cfg_db_init");
    cfg_sm.init_load(nullptr);
    cfg_sm.p_atu_enabled.set(1);
    check(cfg_sm.p_band_id.get() == 5, "starts on 30m", cfg_sm.p_band_id.get());
    all_are(cfg_sm, three(0, 1, 1), "the first start: 30m's, the band in use");

    /* Bands */
    cfg_sm.p_band_id.set(7);
    all_are(cfg_sm, three(0, 1, 1), "a band key to 20m, which had its own");
    cfg_sm.p_band_id.set(3);
    all_are(cfg_sm, three(0, 1, 1), "a band key to 40m CW, which had none");
    cfg_sm.cp_fg_freq.set(7050000);
    check(cfg_sm.current_band_id() == 4, "tuned over the edge to 40m SSB", cfg_sm.current_band_id());
    all_are(cfg_sm, three(0, 1, 1), "tuned over a band's edge");

    /* Changed, on either VFO */
    cfg_sm.cp_cur_pre.set(0);
    cfg_sm.cp_cur_att.set(1);
    cfg_sm.cp_cur_agc.set(3);
    all_are(cfg_sm, three(1, 0, 3), "changed on VFO A");
    cfg_vfo_toggle();
    check(cfg_sm.p_band_current_vfo.get() == RADIO_VFO_B, "VFO B in use");
    all_are(cfg_sm, three(1, 0, 3), "the VFO key");
    cfg_sm.cp_cur_pre.set(1);
    all_are(cfg_sm, three(1, 1, 3), "changed on VFO B");
    cfg_sm.p_band_id.set(5);
    all_are(cfg_sm, three(1, 1, 3), "back on 30m with VFO B");
    cfg_vfo_toggle();
    all_are(cfg_sm, three(1, 1, 3), "and VFO A again");
    cfg_sm.cfg_band_vfo_copy();
    all_are(cfg_sm, three(1, 1, 3), "A=B");

    /* Independent VFOs: each on a band of its own */
    cfg_sm.p_indep_vfo.set(1);
    cfg_vfo_toggle();
    cfg_sm.p_band_id.set(7);
    cfg_sm.cp_cur_att.set(0);
    cfg_vfo_toggle();
    check(cfg_sm.current_band_id() == 5, "independent VFOs: A is still on 30m", cfg_sm.current_band_id());
    all_are(cfg_sm, three(0, 1, 3), "independent VFOs: changed on B's band, the same on A's");
    cfg_sm.p_indep_vfo.set(0);

    /* An app's or the MCP's hand-back: the other VFO as it was, but not these */
    cfg_vfos_t v;

    cfg_vfos_get(&v);
    cfg_sm.cp_cur_pre.set(0);
    cfg_vfos_put(&v);
    all_are(cfg_sm, three(0, 0, 3), "changed in an app, its hand-back of the other VFO");
    check(cfg_sm.p_atu_enabled.get() == 1, "ATU on all along");

    /* The next start, and the bands' own rows */
    cfg_sm.p_band_id.set(7);
    cfg_sm.flush_all();
    {
        SettingsManager sm;

        sm.init_load(nullptr);
        check(sm.current_band_id() == 7, "the next start on 20m", sm.current_band_id());
        all_are(sm, three(0, 0, 3), "the next start: as they were left, not 20m's own");
        check(sm.p_atu_enabled.get() == 1, "the next start: ATU on");
    }
    check(rows() == before, "the bands' own rows as the older version left them");
    if (rows() != before) printf("  before %s\n  now    %s\n", before.c_str(), rows().c_str());

    /* A radio new to all of it */
    exec("DELETE FROM band_params WHERE name LIKE 'vfo__att' OR name LIKE 'vfo__pre' OR name LIKE 'vfo__agc'");
    exec("DELETE FROM params WHERE name IN ('att', 'pre', 'agc')");
    {
        SettingsManager sm;

        sm.init_load(nullptr);
        all_are(sm, three(0, 0, 3), "a new radio: ATT and PRE off, AGC auto");
    }

    printf("shared_rx (%s): %d checks, %d failed\n",
#ifdef BOARD_X6200
           "X6200",
#else
           "X6100",
#endif
           checks, fails);
    return fails != 0;
}
