#include "screen.h"

#include <string.h>

#include "sensecap-watcher.h"

#include "app.h"
#include "avatars.h"
#include "people.h"

// ---- Training menu (swipe up on the idle screen) --------------------------------

static lv_obj_t *menu;
static char      menu_names[MAX_PEOPLE][NAME_LEN];

static void close_menu(void)
{
    lv_obj_add_flag(menu, LV_OBJ_FLAG_HIDDEN);
    xSemaphoreTake(app_lock, portMAX_DELAY);
    app.menu_open = false;
    xSemaphoreGive(app_lock);
}

static void on_menu_pick(lv_event_t *e)
{
    const char *who = lv_event_get_user_data(e);
    close_menu();
    if (!who) return; // Close
    xSemaphoreTake(app_lock, portMAX_DELAY);
    if (!training_start(who, now_ms())) app_note("Memory full", NOTE_MS);
    xSemaphoreGive(app_lock);
}

static lv_obj_t *menu_button(const char *text, void *user_data)
{
    lv_obj_t *b = lv_btn_create(menu);
    lv_obj_set_size(b, 240, 56);
    lv_obj_add_event_cb(b, on_menu_pick, LV_EVENT_CLICKED, user_data);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

// LVGL task.
static void on_gesture(lv_event_t *e)
{
    if (lv_indev_get_gesture_dir(lv_indev_get_act()) != LV_DIR_TOP) return;
    xSemaphoreTake(app_lock, portMAX_DELAY);
    bool busy = app.conf.state != C_IDLE || training_active();
    int  n    = 0;
    // The configured people, then anyone else enrolled, each once.
    const char *cfg = CONFIG_WFA_PEOPLE;
    for (int i = -1; !busy && n < MAX_PEOPLE;) {
        char name[NAME_LEN] = "";
        while (*cfg == ' ') cfg++;
        if (*cfg) {
            size_t len = strcspn(cfg, ",");
            snprintf(name, sizeof(name), "%.*s", (int)len, cfg);
            cfg += len + (cfg[len] == ',');
        } else if (++i < people_count()) {
            strlcpy(name, people_name(i), sizeof(name));
        } else {
            break;
        }
        int j = 0;
        while (j < n && strcmp(menu_names[j], name) != 0) j++;
        if (name[0] && j == n) strlcpy(menu_names[n++], name, NAME_LEN);
    }
    if (!busy) app.menu_open = true;
    xSemaphoreGive(app_lock);
    if (busy) return;

    lv_indev_wait_release(lv_indev_get_act()); // don't let the swipe's release tap a button
    lv_obj_clean(menu);
    lv_obj_t *t = lv_label_create(menu);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_label_set_text(t, n ? "Train who?" : "Nobody enrolled yet");
    for (int i = 0; i < n; i++) menu_button(menu_names[i], menu_names[i]);
    lv_obj_t *c = menu_button("Close", NULL);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x555555), 0);
    lv_obj_clear_flag(menu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_scroll_to_y(menu, 0, LV_ANIM_OFF);
}

// ---- Main screen ----------------------------------------------------------------

// LVGL task: a tap on the idle screen.
static void on_wake(lv_event_t *e)
{
    xSemaphoreTake(app_lock, portMAX_DELAY);
    app.awake_until = now_ms() + AWAKE_MS;
    xSemaphoreGive(app_lock);
}

static lv_obj_t *arc, *avatar_box, *avatar_img, *initial, *title, *sub, *display, *top_zone, *bot_zone, *bot_lbl;
static lv_obj_t *btn[MAX_BUTTONS], *btn_lbl[MAX_BUTTONS];

// LVGL task: user data is 1 + the action's index, or 0 for Cancel.
static void on_zone(lv_event_t *e)
{
    int choice = (int)(intptr_t)lv_event_get_user_data(e) - 1;
    xSemaphoreTake(app_lock, portMAX_DELAY);
    action_t a[MAX_BUTTONS];
    int      n = app.conf.state == C_CONFIRMED ? actions_for(people_name(app.conf.who), false, a, MAX_BUTTONS) : 0;
    if (confirm_touch(&app.conf, choice >= 0 && choice < n, now_ms())) app_run(&a[choice]);
    xSemaphoreGive(app_lock);
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_width(l, 320);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, "");
    return l;
}

static lv_obj_t *touch_area(lv_obj_t *parent, intptr_t choice)
{
    lv_obj_t *z = lv_obj_create(parent);
    lv_obj_remove_style_all(z);
    lv_obj_add_flag(z, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(z, on_zone, LV_EVENT_CLICKED, (void *)choice);
    return z;
}

void screen_init(void)
{
    bsp_lvgl_init();
    if (!lvgl_port_lock(0)) return;
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    arc = lv_arc_create(scr);
    lv_obj_set_size(arc, 400, 400);
    lv_obj_center(arc);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, 1000);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 14, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x222222), LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x2ecc71), LV_PART_INDICATOR);

    avatar_box = lv_obj_create(scr);
    lv_obj_remove_style_all(avatar_box);
    lv_obj_set_size(avatar_box, AVATAR_PX, AVATAR_PX);
    lv_obj_align(avatar_box, LV_ALIGN_CENTER, 0, -40);
    lv_obj_set_style_radius(avatar_box, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(avatar_box, true, 0);
    lv_obj_set_style_bg_opa(avatar_box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(avatar_box, lv_color_hex(0x34495e), 0);
    avatar_img = lv_img_create(avatar_box);
    lv_obj_center(avatar_img);
    initial = text(avatar_box, &lv_font_montserrat_36, lv_color_white());
    lv_obj_set_width(initial, AVATAR_PX);
    lv_obj_center(initial);

    title = text(scr, &lv_font_montserrat_36, lv_color_white());
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 55);
    sub = text(scr, &lv_font_montserrat_24, lv_color_hex(0xaaaaaa));
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 100);
    display = text(scr, &lv_font_montserrat_24, lv_color_hex(0xaaaaaa));
    lv_obj_align(display, LV_ALIGN_CENTER, 0, -40); // where the picture goes; they are never shown together

    // Top half: one row per action, stacked.
    top_zone = lv_obj_create(scr);
    lv_obj_remove_style_all(top_zone);
    lv_obj_set_size(top_zone, DRV_LCD_H_RES, DRV_LCD_V_RES / 2);
    lv_obj_align(top_zone, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_pad_top(top_zone, 25, 0); // the round screen is too narrow above this
    lv_obj_set_flex_flow(top_zone, LV_FLEX_FLOW_COLUMN);
    for (int i = 0; i < MAX_BUTTONS; i++) {
        btn[i] = touch_area(top_zone, i + 1);
        lv_obj_set_width(btn[i], LV_PCT(100));
        lv_obj_set_flex_grow(btn[i], 1);
        lv_obj_set_style_border_side(btn[i], LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_color(btn[i], lv_color_hex(0x333333), 0);
        lv_obj_set_style_border_width(btn[i], i ? 1 : 0, 0);
        btn_lbl[i] = text(btn[i], &lv_font_montserrat_24, lv_color_hex(0x2ecc71));
        lv_obj_center(btn_lbl[i]);
    }
    bot_zone = touch_area(scr, 0);
    lv_obj_set_size(bot_zone, DRV_LCD_H_RES, DRV_LCD_V_RES / 2);
    lv_obj_align(bot_zone, LV_ALIGN_BOTTOM_MID, 0, 0);
    bot_lbl = text(bot_zone, &lv_font_montserrat_24, lv_color_hex(0xe74c3c));
    lv_obj_align(bot_lbl, LV_ALIGN_BOTTOM_MID, 0, -40);

    // Last, so it sits above everything else.
    menu = lv_obj_create(scr);
    lv_obj_remove_style_all(menu);
    lv_obj_set_size(menu, DRV_LCD_H_RES, DRV_LCD_V_RES);
    lv_obj_set_style_bg_opa(menu, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(menu, lv_color_black(), 0);
    lv_obj_set_style_pad_ver(menu, 70, 0); // keep the first and last rows inside the round screen
    lv_obj_set_style_pad_row(menu, 12, 0);
    lv_obj_set_flex_flow(menu, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(menu, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(menu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(scr, on_gesture, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(scr, on_wake, LV_EVENT_CLICKED, NULL);
    lvgl_port_unlock();
}

static void set_text(lv_obj_t *l, const char *s)
{
    if (strcmp(lv_label_get_text(l), s) != 0) lv_label_set_text(l, s);
}

// Only touch the flag on a change: clearing HIDDEN on a visible object still makes LVGL redraw it.
static void visible(lv_obj_t *o, bool on)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) != on) return;
    if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

void screen_update(void)
{
    uint32_t now = now_ms();
    xSemaphoreTake(app_lock, portMAX_DELAY);
    confirm_tick(&app.conf, now);
    if (training_expire(now)) app_note("Training timed out", NOTE_MS);
    confirm_t c = app.conf;
    char      who[NAME_LEN] = "", msg[48] = "", done[32], shown[sizeof(app.display)];
    action_t  acts[MAX_BUTTONS];
    int       n_acts = 0;
    int       train_pct = -1; // >= 0 while training
    if (training_active()) {
        strlcpy(who, training_who(), sizeof(who));
        train_pct = training_pct();
    } else if (c.state != C_IDLE) {
        strlcpy(who, people_name(c.who), sizeof(who));
        if (c.state == C_CONFIRMED) n_acts = actions_for(who, false, acts, MAX_BUTTONS);
    }
    strlcpy(done, app.done, sizeof(done));
    strlcpy(shown, app.display, sizeof(shown));
    bool awake = (int32_t)(now - app.awake_until) < 0;
    if ((int32_t)(now - app.note_until) < 0) strlcpy(msg, app.note, sizeof(msg));
    bool hello = now - app.last_unknown < HELLO_MS && (int32_t)(now - c.quiet_until) >= 0;
    xSemaphoreGive(app_lock);

    const lv_img_dsc_t *pic = who[0] ? avatar_for(who) : NULL;
    char                buf[48] = "", sub_text[48] = "";
    if (!lvgl_port_lock(0)) return;

    bool training = train_pct >= 0;
    bool person   = training || c.state != C_IDLE;
    bool asking   = !training && (c.state == C_CONFIRMED || c.state == C_CANCELLING);
    visible(arc, training || c.state == C_CONFIRMING || asking);
    // Progress moves in steps as frames arrive; glide towards it so the ring fills smoothly.
    static float shown_pct;
    float        target = training                ? train_pct
                          : c.state == C_CONFIRMING ? 100.0f * c.progress_ms / CONFIRM_MS
                                                    : 100;
    shown_pct = person ? shown_pct + (target - shown_pct) * 0.2f : 0;
    lv_arc_set_value(arc, (int)(shown_pct * 10));
    visible(avatar_box, person);
    visible(display, !person);
    set_text(display, shown);
    visible(avatar_img, pic != NULL);
    if (pic && lv_img_get_src(avatar_img) != pic) lv_img_set_src(avatar_img, pic);
    snprintf(buf, sizeof(buf), "%.1s", who);
    set_text(initial, pic ? "" : buf);
    visible(top_zone, asking);
    visible(bot_zone, asking);

    if (training) {
        strlcpy(buf, who, sizeof(buf));
        if (train_pct == 0) strlcpy(sub_text, "Look at me", sizeof(sub_text));
        else snprintf(sub_text, sizeof(sub_text), "Learning %d%%", (int)shown_pct);
    } else switch (c.state) {
    case C_IDLE:
        strlcpy(buf, msg[0] ? msg : hello ? "Hello?" : "", sizeof(buf));
        if (shown[0]) strlcpy(sub_text, awake ? "Look at me" : "Tap to start", sizeof(sub_text));
        break;
    case C_CONFIRMING:
        strlcpy(buf, who, sizeof(buf));
        snprintf(sub_text, sizeof(sub_text), "Confirming %d%%", (int)shown_pct);
        break;
    case C_CONFIRMED:
    case C_CANCELLING:
        strlcpy(buf, who, sizeof(buf));
        break;
    case C_STARTED: // ran something, or there was nothing to ask
        snprintf(buf, sizeof(buf), done[0] ? "Thanks %s" : "Hi %s", who);
        strlcpy(sub_text, done, sizeof(sub_text));
        break;
    }
    set_text(title, buf);
    set_text(sub, sub_text);
    if (c.state == C_CANCELLING) {
        uint32_t left = (CANCEL_MS - (now - c.since) + 999) / 1000;
        snprintf(buf, sizeof(buf), "Cancelling %lu", (unsigned long)left);
        set_text(btn_lbl[0], "Tap to undo");
        set_text(bot_lbl, buf);
        n_acts = 1;
    } else {
        for (int i = 0; i < n_acts; i++) set_text(btn_lbl[i], acts[i].label);
        set_text(bot_lbl, "Cancel");
    }
    for (int i = 0; i < MAX_BUTTONS; i++) visible(btn[i], i < n_acts);
    lvgl_port_unlock();
}
