/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - host test of the plane under the GUI, where the spectrum and the waterfall are drawn directly
 *  (drm_wf_present() in lv_drivers/display/drm.c).
 *
 *  The plane has two buffers, shown in turn. Each of the two pictures comes at its own pace, so a buffer that is shown
 *  for a new spectrum has to get the waterfall drawn meanwhile as well, and the other way round. drm.c kept the strips
 *  drawn by their place, four at most, and none was ever let go: once the waterfall had been at four places (the
 *  spectrum's height changed, the spectrum off, the waterfall full screen, another theme) the spectrum and the
 *  waterfall took each other's entry, and with every refresh of the one the last picture but one of the other came
 *  back: tuned, the waterfall jumped to and fro between the two frequencies until both buffers had it.
 *
 *  The real drm.c, its libdrm calls made here: a commit shows the buffer it names. After every commit the panel must
 *  show both strips as they were drawn last.
 */

#include "lv_drivers/display/drm.c"

uint32_t lv_tick_mono_now;      /* LVGL's clock (lv_tick_mono.h) */

static uint32_t shown_fb;       /* the primary plane's buffer on the panel */
static int      commits, refuse;
static int      cases, good;

/* ---- libdrm, as much as these paths call ---- */

drmModeAtomicReqPtr drmModeAtomicAlloc(void) { return (drmModeAtomicReqPtr)&shown_fb; }
void                drmModeAtomicFree(drmModeAtomicReqPtr req) { (void)req; }

static uint32_t asked_fb;

int drmModeAtomicAddProperty(drmModeAtomicReqPtr req, uint32_t obj, uint32_t prop, uint64_t v) {
    (void)req;
    if (obj == primary.id && prop == primary.p_fb) asked_fb = v;
    return 0;
}

int drmModeAtomicCommit(int f, const drmModeAtomicReqPtr req, uint32_t flags, void *user) {
    (void)f; (void)req; (void)flags; (void)user;
    if (refuse) {
        refuse--;
        return -1;
    }
    shown_fb = asked_fb;
    commits++;
    return 0;
}

/* Not on these paths: the first picture, and a panel with one plane */
int drmModeSetCrtc(int f, uint32_t c, uint32_t b, uint32_t x, uint32_t y, uint32_t *cn, int n, drmModeModeInfoPtr m) {
    (void)f; (void)c; (void)b; (void)x; (void)y; (void)cn; (void)n; (void)m;
    return -1;
}

int drmModePageFlip(int f, uint32_t c, uint32_t b, uint32_t flags, void *user) {
    (void)f; (void)c; (void)b; (void)flags; (void)user;
    return -1;
}

/* The flip's event: at once */
int poll(struct pollfd *p, nfds_t n, int ms) {
    (void)ms;
    for (nfds_t i = 0; i < n; i++) p[i].revents = POLLIN;
    return n;
}

int drmHandleEvent(int f, drmEventContextPtr ctx) {
    ctx->page_flip_handler(f, 0, 0, 0, NULL);
    return 0;
}

/* ---- The two pictures ---- */

typedef struct {
    int32_t  x, w;          /* the panel's columns: y and height on the screen */
    uint32_t was;           /* the picture drawn last: one number at every pixel */
} pic_t;

static pic_t    sp, wf;
static uint32_t counter;
static uint32_t px[PANEL_W * PANEL_H];

static void draw(pic_t *p) {
    p->was = ++counter;
    for (int32_t i = 0; i < p->w * PANEL_H; i++) px[i] = p->was;
    if (p == &wf) drm_wf_present_ring(px, p->x, p->w, counter % p->w);
    else drm_wf_present(px, p->x, p->w);
}

/* What the panel shows of it: the picture drawn last at every pixel? */
static bool latest(const pic_t *p, uint32_t *got) {
    const struct drm_buffer *b = &primary.bufs[primary.bufs[1].fb_id == shown_fb];

    for (int32_t y = 0; y < PANEL_H; y += 57) {
        for (int32_t x = p->x; x < p->x + p->w; x++) {
            *got = ((const uint32_t *)(b->map + y * b->pitch))[x];
            if (*got != p->was) return false;
        }
    }
    return true;
}

/* The spectrum 15 times a second and the waterfall 10, a commit after each, for n refreshes: how many of them showed
 * an older picture of either */
static int run(int n) {
    int old = 0;

    for (int i = 0; i < n; i++) {
        uint32_t got;

        draw(i % 5 == 1 || i % 5 == 3 ? &wf : &sp);
        drm_commit();
        old += !latest(&sp, &got) || !latest(&wf, &got);
    }
    return old;
}

static void at(int32_t sp_y, int32_t sp_h, int32_t wf_y) {
    sp.x = sp_y;
    sp.w = sp_h;
    wf.x = wf_y;
    wf.w = PANEL_W - wf_y;
    draw(&sp);          /* a refresh of each at its new place before the next look, in the order they come */
    draw(&wf);
    drm_commit();
}

static void check(const char *what, int old, int of) {
    cases++;
    good += old == 0;
    printf("%s %s: %d of %d refreshes with an older picture\n", old ? "  BAD" : "  ok ", what, old, of);
}

static void start(void) {
    planes = crtc_set = true;
    fd = 0;
    gui = &overlay;
    primary.id = 1;
    primary.p_fb = 11;
    overlay.id = 2;
    if (!wf_shadow) wf_shadow = calloc(PANEL_W * PANEL_H, 4);
    for (int i = 0; i < 2; i++) {
        struct drm_buffer *b = &primary.bufs[i];

        if (!b->map) b->map = calloc(PANEL_W * PANEL_H, 4);
        b->pitch = PANEL_W * 4;
        b->fb_id = 21 + i;
    }
    nstrips = 0;
    at(116, 76, 228);
}

int main(void) {
    start();
    check("as the radio starts", run(100), 100);

    at(116, 76, 228);
    at(0, 116, 152);
    check("the spectrum off and on: off", run(100), 100);
    at(116, 76, 228);
    check("on again", run(100), 100);

    /* Settings > Display > Spectrum height, live at each step */
    int old = 0;
    for (int h = 60; h <= 160; h += 4) {
        at(116, h, 116 + h + 36);
        old += run(20);
    }
    check("the spectrum's height from 60 to 160 px", old, 26 * 20);
    at(116, 76, 228);
    check("and back at 76", run(200), 200);

    /* Other themes: the spectrum elsewhere too */
    old = 0;
    for (int i = 0; i < 12; i++) {
        at(80 + 12 * i, 60 + 3 * i, 80 + 12 * i + 60 + 3 * i + (i & 1 ? 36 : 0));
        old += run(20);
    }
    check("twelve layouts, each with its own places", old, 12 * 20);

    /* The waterfall alone, over the whole screen, and back */
    wf.x = 0;
    wf.w = PANEL_W;
    old = 0;
    for (int i = 0; i < 50; i++) {
        uint32_t got;

        draw(&wf);
        drm_commit();
        old += !latest(&wf, &got);
    }
    check("the waterfall over the whole screen", old, 50);
    at(116, 76, 228);
    check("and the two again", run(100), 100);

    /* A commit the driver refuses: shown with the next */
    old = 0;
    for (int i = 0; i < 20; i++) {
        refuse = i % 3 == 0;
        run(1);
        old += run(3);
    }
    check("a commit refused now and then", old, 60);

    printf("%d of %d cases ok\n", good, cases);
    return good == cases ? 0 : 1;
}
