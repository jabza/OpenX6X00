/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  Matrix, the built-in theme after the screensaver's rain. Included in theme.c (its tables and statics), which calls
 *  theme_matrix_use(); its boxes and its rain are drawn in matrix_code.c.
 *
 *  One green in steps, the brighter the more it matters: what is off nearly black, text soft, what is on bright, what is
 *  tuned and read pale as the rain's heads. Other hues only where they tell something: red for TX and errors, amber for
 *  warnings and for what is being changed, teal and lime for the kinds of signals.
 *
 *  Text stays readable where it stands (WCAG's contrast): 4.5 and more for all but what is disabled (btn_off_text), so
 *  a row's or a key's fill under pale text is a dark one, FT8's too. Bright fills (focus, toggle_on) get focus_text.
 *  With one green for "on" and "focused" a fill can say only one of them: it says on (settings_window.cpp).
 */

static const theme_set_t matrix_colors[] = {
    {TC_bg, 0x000300},          {TC_panel, 0x000000},        {TC_panel_border, 0x0b4a1e},   {TC_bar, 0x051c0e},
    {TC_bar_grad, 0x020b05},    {TC_bar_border, 0x0d4a20},   {TC_strip, 0x051c0e},          {TC_strip_grad, 0x020b05},
    {TC_strip_border, 0x11602a}, {TC_dialog, 0x020d06},      {TC_dialog_grad, 0x010602},    {TC_dialog_border, 0x11602a},
    /* buttons */
    {TC_btn, 0x04180b},         {TC_btn_grad, 0x020c05},     {TC_btn_border, 0x0f5226},     {TC_btn_text, 0x86eaa2},
    {TC_btn_active, 0x0b4420},  {TC_btn_active_grad, 0x062a13}, {TC_btn_active_border, 0x4dff7d}, {TC_btn_active_text, 0xe4ffea},
    {TC_btn_page, 0x0a5424},    {TC_btn_page_text, 0xc8ffc8}, {TC_btn_off_text, 0x357f4c},  {TC_btn_off_border, 0x08280f},
    {TC_btn_mark, 0x1f8a40},    {TC_btn_mark_assigned, 0x00d83c}, {TC_btn_mark_active, 0xf0fff2},
    /* Settings */
    {TC_card, 0x15632e},        {TC_focus, 0x00c83a},        {TC_focus_text, 0x001a06},     {TC_edited, 0xffc832},
    {TC_control_border, 0x1f9a48}, {TC_toggle_on, 0x00c83a}, {TC_toggle_focus, 0x7dff9e},   {TC_switch_off, 0x3f9a5a},
    {TC_lock, 0xffc832},        {TC_off, 0x17552e},
    /* the apps */
    {TC_list, 0x010a04},        {TC_row, 0x05200f},          {TC_popup, 0x03140a},          {TC_popup_border, 0x1a9a46},
    {TC_side, 0x010a04},        {TC_chip, 0x072a13},         {TC_sel_bg, 0x0b4a22},         {TC_sel_text, 0xe4ffea},
    {TC_sel_border, 0x4dff7d},  {TC_focus_bg, 0x0b4a22},     {TC_near_bg, 0x07301a},        {TC_vfo, 0x7dffb0},
    {TC_vfo_bg, 0x04280f},      {TC_veil, 0x000500},         {TC_alert_box, 0x2a1804},      {TC_track, 0x0b3218},
    {TC_frame, 0x010a04},
    /* text */
    {TC_text, 0xbaf7c8},        {TC_text_value, 0xe4ffea},   {TC_text_dim, 0x64c983},       {TC_text_soft, 0x86eaa2},
    {TC_text_mute, 0x4cab6a},   {TC_text_faint, 0x3a8c55},   {TC_text_head, 0x3dff6e},      {TC_line, 0x4dff7d},
    {TC_action, 0xffc832},      {TC_accent, 0x4dff7d},       {TC_accent_soft, 0xffc832},    {TC_title_text, 0x001a06},
    /* state */
    {TC_ok, 0x3dff6e},          {TC_ok_bg, 0x063016},        {TC_ok_bar, 0x00c83a},         {TC_warn, 0xffc832},
    {TC_warn_bg, 0x2c2204},     {TC_err, 0xff3e2c},          {TC_err_strong, 0xff3322},     {TC_err_bg, 0x3a0a06},
    {TC_tx, 0xff3e2c},          {TC_tx_bg, 0xc02c1e},        {TC_tx_box, 0x3a0a06},         {TC_info, 0x5ae0c8},
    {TC_digi, 0xc8f05a},        {TC_alert, 0xffa040},        {TC_alert_text, 0xffd9a0},     {TC_alert_bg, 0x4a2a06},
    {TC_new, 0x7dffb0},
    /* the main screen */
    {TC_icon_off, 0x1f6338},    {TC_mode_dig, 0xc8f05a},     {TC_mode_text, 0x001a06},      {TC_mode_bg, 0x00c83a},
    {TC_mode_border, 0x4dff7d}, {TC_pill_off_text, 0x4cab6a}, {TC_pill_border, 0x0f5226},   {TC_meter_weak, 0x17552e},
    {TC_meter_bar, 0x00e040},   {TC_meter_over, 0xffc832},   {TC_meter_low, 0x3dff6e},      {TC_meter_high, 0xff3e2c},
    {TC_bar_high, 0xff3e2c},    {TC_bar_mid, 0xffc832},      {TC_alc, 0x5ae0c8},            {TC_vfo_line, 0xff3e2c},
    {TC_d3_grid, 0x0d4a20},     {TC_d3_wall, 0x0b3218},      {TC_d3_trace, 0xc8ffc8},       {TC_d3_ramp, 0x10e048},
    {TC_spot, 0xe4ffea},        {TC_tune_good, 0xe4ffea},    {TC_bp_cw, 0x12806e},          {TC_bp_dig, 0x66740c},
    {TC_bp_ssb, 0x0f7a32},      {TC_bp_bcn, 0x9a2a1e},       {TC_bp_out, 0x2a4a34},         {TC_bp_text, 0xe4ffea},
    {TC_finder_band, 0xff3e2c}, {TC_finder_cursor, 0x4dff7d},
    /* categories */
    {TC_pill_hp, 0x2c2204},     {TC_pill_cat, 0x04302a},     {TC_pill_cat_text, 0x7af0dc},  {TC_pill_kbd, 0x063016},
    {TC_pill_kbd_text, 0x7dff9e}, {TC_age_mid, 0xffc832},    {TC_age_old, 0xa87a20},        {TC_row_alert, 0x4a2a06},
    {TC_row_alert_text, 0xffd9a0}, {TC_row_heard, 0x1c3408}, {TC_row_tx, 0x4a0e08},         {TC_row_to_me, 0x8a1a0c},
    {TC_row_cq, 0x083818},      {TC_row_group, 0x04302a},    {TC_row_sel_bar, 0x3dff6e},    {TC_ft8_cq, 0x107030},
    {TC_ft8_cq_worked, 0x0f4a22}, {TC_ft8_cq_same, 0x0a2c15}, {TC_ft8_to_me, 0xb82a18},     {TC_ft8_tx, 0x6a4a00},
};

/* Over RF.Guru's roles (use_builtin), of which only the screensaver's stay: the rain is green in every theme */
static void theme_matrix_use(void) {
    matrix_code_init();     /* before the theme is on: the 3D waterfall's thread draws with it */
    theme_set(matrix_colors, sizeof(matrix_colors) / sizeof(matrix_colors[0]));
    theme_shape = (theme_shape_t){.border = 1, .box_gradient = true, .btn_gradient = true, .focus_solid = true,
                                  .font = FONT_CODEC, .pill_border = 1, .mode_box = true, .btn_gap = 1,
                                  .btn_text_size = 24, .codec = true, .matrix = true, .backdrop = matrix_backdrop,
                                  /* The spectrum's background is black: a shade of it did not show, and the VFO line's red
                                   * alone was redder there than the waterfall's shade, which has the noise's teal in it */
                                  .spectrum_shade = 0xff7e90,
                                  /* As RF.Guru's reads: the noise on one quiet colour (a dark blue teal, never black: on
                                   * black to green its peaks were a speckle that hid weak signals), a signal a hue
                                   * apart, green from 10 dB over the noise, lime at 20, yellow and amber for the
                                   * strong ones, white only for the very strongest. A stop each 3.2 dB (17 of 255) */
                                  .waterfall = {0x000000, 0x00121e, 0x002236, 0x003a4e, 0x005c4a, 0x009c3a, 0x28d03c, 0x78ec40,
                                                0xc0f83c, 0xf0f840, 0xffe450, 0xffc832, 0xffd880, 0xffecc0, 0xfffaf0, 0xffffff},
                                  .waterfall_n = 16};
}
