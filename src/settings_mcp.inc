/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - Settings > General > MCP SERVER, a part of settings_window.cpp: the MCP server's switch, how many
 *  connections it keeps, and the switch and state of the Cloudflare Tunnel that leads to it from the internet. A
 *  connection and the tunnel's key are made on the web page (Remote > MCP).
 *
 *  The tunnel's state is the file its supervisor keeps, read with the page's timer as Tailscale's is: the helper
 *  itself takes a second of CPU to start, and runs for the switch alone.
 */

#define TUN_CTL    "/usr/sbin/x6100-tunnel"
#define TUN_STATUS "/run/x6100-tunnel/status"
#define TUN_LOCK   "/run/x6100-tunnel/lock"
#define TUN_KEY    "/etc/x6100-tunnel/key"
#define TUN_CONF   BOARD_DATA "/tunnel.conf"

struct tun_status_t {
    char state[16];
    char text[256];
    char host[128];         /* the radio's name on the internet, while it is connected */
    char pct[8];            /* of the download */
    bool enabled, key;      /* the setting; it has a key */
};

static struct {
    lv_obj_t *sw, *kept, *pill, *tun, *tun_note, *text;
    bool      busy;         /* the helper runs: its own text stays, and the switch is not set back */
} mcp;
static int mcp_gen;         /* the helper's answer for a page that is gone is dropped */

/* The page is gone: late callbacks must not touch its objects */
static void mcp_forget() {
    mcp = {};
    mcp_gen++;
}

/* A supervisor holds the lock while it runs; one that was killed leaves its last state behind */
static bool tun_watched() {
    int  fd   = open(TUN_LOCK, O_RDONLY | O_CLOEXEC);
    bool held = fd >= 0 && flock(fd, LOCK_SH | LOCK_NB) && errno == EWOULDBLOCK;

    if (fd >= 0) close(fd);
    return held;
}

/* As `x6100-tunnel status` */
static void tun_load(tun_status_t *st) {
    char        line[320];
    struct stat at;
    FILE       *f = fopen(TUN_STATUS, "r");

    *st = {};
    while (f && fgets(line, sizeof(line), f)) {
        char *v = strchr(line, '=');

        if (!v) continue;
        *v++ = '\0';
        v[strcspn(v, "\r\n")] = '\0';
        if (!strcmp(line, "state")) snprintf(st->state, sizeof(st->state), "%s", v);
        else if (!strcmp(line, "text")) snprintf(st->text, sizeof(st->text), "%s", v);
        else if (!strcmp(line, "host")) snprintf(st->host, sizeof(st->host), "%s", v);
        else if (!strcmp(line, "pct")) snprintf(st->pct, sizeof(st->pct), "%s", v);
    }
    if (f) fclose(f);
    if ((f = fopen(TUN_CONF, "r"))) {
        while (fgets(line, sizeof(line), f)) {
            if (!strncmp(line, "enabled=1", 9)) st->enabled = true;
        }
        fclose(f);
    }
    st->key = !access(TUN_KEY, F_OK);
    if (!st->state[0]) {
        strcpy(st->state, "off");
        strcpy(st->text, "Off");
    }
    if (strcmp(st->state, "off") && strcmp(st->state, "refused") && !tun_watched()) {
        if (!st->enabled) {
            strcpy(st->state, "off");
            strcpy(st->text, "Off");
        } else if (strcmp(st->state, "starting") || stat(TUN_STATUS, &at) || llabs(time(NULL) - at.st_mtime) > 15) {
            strcpy(st->state, "error");
            strcpy(st->text, "It ended unexpectedly. Turn it off and on again");
        }
    }
}

static void mcp_check(lv_obj_t *sw, bool on) {
    if (on == lv_obj_has_state(sw, LV_STATE_CHECKED)) return;
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    else lv_obj_clear_state(sw, LV_STATE_CHECKED);
}

static void mcp_label(lv_obj_t *l, const char *text) {
    if (strcmp(lv_label_get_text(l), text)) lv_label_set_text(l, text);
}

/* The web page, VOL held and the tunnel itself change these while the page is open */
static void mcp_update() {
    tun_status_t st;
    char         line[400];

    if (!mcp.sw) return;

    int kept = mcp_socket_kept();

    mcp_check(mcp.sw, mcp_socket_on());
    if (kept) snprintf(line, sizeof(line), "%d", kept);
    else snprintf(line, sizeof(line), "%s", _("none yet"));
    mcp_label(mcp.kept, line);
    lv_obj_set_style_text_color(mcp.kept, kept ? TC(text) : TC(text_faint), 0);
    wl_pill(mcp.pill, mcp_icon_lit() ? "connected" : NULL, theme_hex(TC_ok_bg), theme_hex(TC_ok));

    if (mcp.busy) return;
    tun_load(&st);
    mcp_check(mcp.tun, st.enabled);
    if (st.key || st.enabled) lv_obj_clear_state(mcp.tun, LV_STATE_DISABLED);
    else lv_obj_add_state(mcp.tun, LV_STATE_DISABLED);
    mcp_label(mcp.tun_note, st.key || st.enabled ? "reaches MCP from\nanywhere"
                                                 : "key missing: web\npage, Remote > MCP");
    if (!strcmp(st.state, "running") && st.host[0]) snprintf(line, sizeof(line), "%s: %s", _(st.text), st.host);
    else if (!strcmp(st.state, "download") && st.pct[0]) snprintf(line, sizeof(line), "%s, %s %%", _(st.text), st.pct);
    else snprintf(line, sizeof(line), "%s", _(st.text));
    mcp_label(mcp.text, line);
    lv_obj_set_style_text_color(mcp.text, !strcmp(st.state, "running") ? TC(ok) :
                                          !strcmp(st.state, "off") ? TC(text_faint) : TC(text), 0);
}

static void mcp_switch_cb(lv_event_t *e) {
    mcp_socket_set(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    mcp_update();
}

static void tun_done_cb(const char *out, int status, void *user) {
    if (status != 0) {
        const char *e = strstr(out, "error ");

        msg_update_text_fmt("Cloudflare tunnel: %s", e ? e + 6 : "the helper failed");
    }
    if ((intptr_t)user != mcp_gen || !mcp.sw) return;
    mcp.busy = false;
    mcp_update();
}

static void tun_switch_cb(lv_event_t *e) {
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);

    if (mcp.busy) return;
    mcp.busy = true;        /* one command at a time */
    lv_obj_add_state(mcp.tun, LV_STATE_DISABLED);
    lv_label_set_text(mcp.text, on ? "Starting..." : "Stopping...");
    sh_run(on ? TUN_CTL " on" : TUN_CTL " off", tun_done_cb, (void *)(intptr_t)mcp_gen);
}

static uint8_t make_mcp(uint8_t row) {
    lv_obj_t *obj;
    char      name[64], line[160];

    mcp_forget();
    wl_row_label(row, "MCP server");
    mcp.sw = bt_switch_cell(row, 1, mcp_socket_on(), mcp_switch_cb);
    lv_label_set_text(wl_note(row), "for AI assistants,\nreceive only");
    row++;

    wl_row_label(row, "Connections");
    obj = lv_obj_create(grid);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(obj, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(obj, 12, 0);
    lv_obj_set_grid_cell(obj, LV_GRID_ALIGN_START, 1, 3, LV_GRID_ALIGN_CENTER, row, 1);
    mcp.kept = wl_label(obj, SF(22), theme_hex(TC_text), 0);
    mcp.pill = wl_pill_create(obj, 0);
    nn_load(name, sizeof(name));
    snprintf(line, sizeof(line), _("add at %s.local\nRemote > MCP"), name);
    lv_label_set_text(wl_note(row), line);
    row++;

    wl_row_label(row, "Cloudflare tunnel");
    mcp.tun = bt_switch_cell(row, 1, false, tun_switch_cb);
    mcp.tun_note = wl_note(row);
    row++;

    /* Its name on the internet, or what it waits for: a sentence or two */
    wl_row_label(row, "Tunnel status");
    mcp.text = wl_label(grid, SF(22), theme_hex(TC_text), 0);
    lv_obj_set_width(mcp.text, SMALL_6);
    lv_label_set_long_mode(mcp.text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_pad_ver(mcp.text, (ROW_H - lv_font_get_line_height(SF(22))) / 2, 0);   /* one line: a row's height */
    lv_obj_set_grid_cell(mcp.text, LV_GRID_ALIGN_START, 1, 6, LV_GRID_ALIGN_CENTER, row, 1);
    row_dsc[row] = LV_GRID_CONTENT;
    row++;
    mcp_update();
    return row;
}
